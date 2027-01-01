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

#include "MT24LC256.hxx"
#include "System.hxx"
#include "SaveKey.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
SaveKey::SaveKey(Jack jack, const Event& event, const System& system,
                 const FSNode& eepromfile, const onMessageCallbackForced& callback,
                 Type type)
  : Controller(jack, event, system, type),
    myEEPROM{make_unique<MT24LC256>(eepromfile, system, callback)}
{
  setPin(DigitalPin::One, true);
  setPin(DigitalPin::Two, true);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
SaveKey::SaveKey(Jack jack, const Event& event, const System& system,
                 const FSNode& eepromfile, const onMessageCallbackForced& callback)
  : SaveKey(jack, event, system, eepromfile, callback, Controller::Type::SaveKey)
{
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
SaveKey::~SaveKey()  // NOLINT (we need an empty d'tor)
{
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool SaveKey::read(DigitalPin pin)
{
  // We need to override the Controller::read() method, since the timing
  // of the actual read is important for the EEPROM (we can't just read
  // 60 times per second in the ::update() method)
  switch(pin)
  {
    // Pin 3: EEPROM SDA
    //        input data from the 24LC256 EEPROM using the I2C protocol
    case DigitalPin::Three:
      return setPin(pin, myEEPROM->readSDA());

    default:
      return Controller::read(pin);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SaveKey::write(DigitalPin pin, bool value)
{
  // Change the pin state based on value
  switch(pin)
  {
    // Pin 3: EEPROM SDA
    //        output data to the 24LC256 EEPROM using the I2C protocol
    case DigitalPin::Three:
      setPin(pin, value);
      myEEPROM->writeSDA(value);
      if(!value) myEepromInUse = true;
      break;

    // Pin 4: EEPROM SCL
    //        output clock data to the 24LC256 EEPROM using the I2C protocol
    case DigitalPin::Four:
      setPin(pin, value);
      myEEPROM->writeSCL(value);
      if(!value) myEepromInUse = true;
      break;

    default:
      break;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SaveKey::reset()
{
  myEEPROM->systemReset();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SaveKey::close()
{
  myEEPROM.reset();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SaveKey::flush()
{
  if(myEEPROM)
    myEEPROM->flush();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SaveKey::update()
{
  if(myEEPROM)
    myEEPROM->autosave();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FSNode SaveKey::eepromFile(const FSNode& nvramDir, Type type)
{
  FSNode saveKey = nvramDir, atariVox = nvramDir;
  saveKey /= "savekey_eeprom.dat";
  atariVox /= "atarivox_eeprom.dat";

#if defined(RETRON77)
  // The first versions with the emulated AtariVox could leave a second file
  // with part of the high scores.  Bring them together once: the pages that
  // are still blank in the SaveKey file are taken from the other one.
  constexpr size_t SIZE = MT24LC256::FLASH_SIZE, PAGE = MT24LC256::PAGE_SIZE;
  const auto load = [](const FSNode& file, ByteBuffer& data) {
    try { return file.exists() && file.read(data) == SIZE; }
    catch(...) { return false; }
  };
  ByteBuffer ours, theirs;

  if(load(atariVox, theirs))
  {
    if(!load(saveKey, ours))
      ours = std::move(theirs);
    else
      for(size_t page = 0; page < SIZE; page += PAGE)
        if(std::all_of(ours.get() + page, ours.get() + page + PAGE,
                       [](uInt8 b) { return b == MT24LC256::INITIAL_VALUE; }))
          std::copy_n(theirs.get() + page, PAGE, ours.get() + page);

    // Only when the result is safely in place the old file steps aside
    if(MT24LC256::store(ours, saveKey))
      atariVox.rename(atariVox.getPath() + ".old");
  }
  return saveKey;
#else
  return type == Type::AtariVox ? atariVox : saveKey;
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SaveKey::eraseAll()
{
  myEEPROM->eraseAll();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SaveKey::eraseCurrent()
{
  myEEPROM->eraseCurrent();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool SaveKey::isPageUsed(uInt32 page) const
{
  return myEEPROM->isPageUsed(page);
}
