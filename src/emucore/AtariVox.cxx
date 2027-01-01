//============================================================================
//
//   SSSS    tt          lll  lll
//  SS  SS   tt           ll   ll
//  SS     tttttt  eeee   ll   ll   aaaa
//   SSSS    tt   ee  ee  ll   ll      aa
//      SS   tt   eeeeee  ll   ll   aaaaa  --  "An Atari 2600 VCS Emulator"
//  SS  SS   tt   ee      ll   ll  aa  aa
//   SSSS     ttt  eeeee llll llll  aaaaa
//
// Copyright (c) 1995-2024 by Bradford W. Mott, Stephen Anthony
// and the Stella Team
//
// See the file "License.txt" for information on usage and redistribution of
// this file, and for a DISCLAIMER OF ALL WARRANTIES.
//============================================================================

#include "MediaFactory.hxx"
#include "System.hxx"
#include "AtariVox.hxx"
#include "SpeakJetMixer.hxx"
#include "Joystick.hxx"
#include "speakjet/speakjet.h"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
AtariVox::AtariVox(Jack jack, const Event& event, const System& system,
                   const string& portname, const FSNode& eepromfile,
                   const onMessageCallbackForced& callback, bool joystick)
  : SaveKey(jack, event, system, eepromfile, callback, Controller::Type::AtariVox),
    mySerialPort{MediaFactory::createSerialPort()}
{
  if(joystick)
    myJoystick = make_unique<Joystick>(jack, event, system);

  if(mySerialPort->openPort(portname))
  {
    mySerialOpen = true;
    myCTSFlip = !mySerialPort->isCTS();
    if(myCTSFlip)
      myAboutString = " (serial port \'" + portname + "\', inverted CTS)";
    else
      myAboutString = " (serial port \'" + portname + "\')";
  }
  else
    myAboutString = " (emulated SpeakJet)";

  mySpeakJet = sj_new();
  SpeakJetMixer::attach(mySpeakJet);

  setPin(DigitalPin::Three, true);
  setPin(DigitalPin::Four, true);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
AtariVox::~AtariVox()
{
  SpeakJetMixer::detach(mySpeakJet);
  sj_free(mySpeakJet);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool AtariVox::read(DigitalPin pin)
{
  // We need to override the Controller::read() method, since the timing
  // of the actual read is important for the EEPROM (we can't just read
  // 60 times per second in the ::update() method)
  switch(pin)
  {
    // Pin 2: SpeakJet READY
    //        READY signal is sent directly to pin 2
    case DigitalPin::Two:
    {
      // Some USB-serial adaptors support only CTS, others support only
      // software flow control
      // So we check the state of both then AND the results, on the
      // assumption that if a mode isn't supported, then it reads as TRUE
      // and doesn't change the boolean result
      // Thus the logic is:
      //   READY_SIGNAL = READY_STATE_CTS && READY_STATE_FLOW
      // Note that we also have to take inverted CTS into account

      // When using software flow control, only update on a state change
      uInt8 flowCtrl = 0;
      if(mySerialOpen && mySerialPort->readByte(flowCtrl))
        myReadyStateSoftFlow = flowCtrl == 0x11;  // XON

      // READY pin is driven as !sj_buffer_half_full(), per SpeakJet docs.
      // With a real serial AtariVox, keep the original CTS/flow logic
      // AND'ed with the emulated chip. Without a serial port (RetroN 77)
      // isCTS() is false forever, so the serial terms must not gate
      // READY: the emulated chip alone drives it, otherwise games
      // detect no AtariVox and never send speech bytes.
      const bool chipReady =
          !(mySpeakJet && sj_buffer_half_full(mySpeakJet));
      // The joystick on the same jack has its "down" on this pin: at rest it
      // is as high as READY, so a game that waits for READY does not notice
      // it, and a game for two joysticks does not notice the chip.
      if(!mySerialOpen)
        return setPin(pin, chipReady && (!myJoystick || myJoystick->read(pin)));
      return setPin(pin,
          (mySerialPort->isCTS() ^ myCTSFlip) && myReadyStateSoftFlow &&
          chipReady);
    }

    case DigitalPin::Three:
      if(mySerialOpen || !myJoystick || SaveKey::eepromInUse())
        return SaveKey::read(pin);
      return myJoystick->read(pin);

    default:
      return myJoystick ? myJoystick->read(pin) : SaveKey::read(pin);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void AtariVox::update()
{
  if(myJoystick)
    myJoystick->update();
  SaveKey::update();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void AtariVox::write(DigitalPin pin, bool value)
{
  // Change the pin state based on value
  switch(pin)
  {
    // Pin 1: SpeakJet DATA
    //        output serial data to the speakjet
    case DigitalPin::One:
      setPin(pin, value);
      clockDataIn(value);
      break;

    default:
      SaveKey::write(pin, value);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void AtariVox::clockDataIn(bool value)
{
  if(value && (myShiftCount == 0))
    return;

  // If this is the first write this frame, or if it's been a long time
  // since the last write, start a new data byte.
  const uInt64 cycle = mySystem.cycles();
  if((cycle < myLastDataWriteCycle) || (cycle > myLastDataWriteCycle + 1000))
  {
    myShiftRegister = 0;
    myShiftCount = 0;
  }

  // If this is the first write this frame, or if it's been 62 cycles
  // since the last write, shift this bit into the current byte.
  if((cycle < myLastDataWriteCycle) || (cycle >= myLastDataWriteCycle + 62))
  {
    myShiftRegister >>= 1;
    myShiftRegister |= (value << 15);
    if(++myShiftCount == 10)
    {
      myShiftCount = 0;
      myShiftRegister >>= 6;
      if(!(myShiftRegister & (1<<9)))
        cerr << "AtariVox: bad start bit\n";
      else if((myShiftRegister & 1))
        cerr << "AtariVox: bad stop bit\n";
      else
      {
        const uInt8 data = ((myShiftRegister >> 1) & 0xff);
        if(mySerialOpen) mySerialPort->writeByte(data);
        if(mySpeakJet) sj_write_byte(mySpeakJet, data);
      }
      myShiftRegister = 0;
    }
  }

  myLastDataWriteCycle = cycle;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void AtariVox::reset()
{
  myLastDataWriteCycle = 0;
  myShiftCount = 0;
  myShiftRegister = 0;

  // A system reset is a power-on, and the AtariVox is powered by the jack:
  // whatever the game wrote while its TV format was being detected is gone
  if(mySpeakJet)
  {
    sj_power_on(mySpeakJet);
    SpeakJetMixer::restart();
  }
  SaveKey::reset();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool AtariVox::load(Serializer& in)
{
  if(!SaveKey::load(in))
    return false;

  dropSpeech();
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void AtariVox::dropSpeech()
{
  myLastDataWriteCycle = 0;
  myShiftCount = 0;
  myShiftRegister = 0;

  // Also when it is silent: it may be waiting for the rest of a command
  if(mySpeakJet)
  {
    sj_controls before{}, after{};
    sj_get_controls(mySpeakJet, &before);
    sj_power_on(mySpeakJet);
    sj_get_controls(mySpeakJet, &after);
    after.volume = before.volume;
    after.speed = before.speed;
    after.pitch = before.pitch;
    after.bend = before.bend;
    sj_set_controls(mySpeakJet, &after);
    SpeakJetMixer::restart();
  }
}
