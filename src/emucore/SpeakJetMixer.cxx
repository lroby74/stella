#include "SpeakJetMixer.hxx"
#include "speakjet/speakjet.h"

#include <cmath>

namespace {
  sj_chip* theChip = nullptr;
  uInt32 theRate = SJ_SAMPLE_RATE;
  double thePhase = 0.0;      // position in chip samples
  float thePrev = 0.0F;
  float theCurr = 0.0F;
  bool thePrimed = false;
  bool theAudible = false;    // last sj_render reported sound
  float theEnvelope = 0.0F;   // smoothed |speech|, drives TIA ducking

  // Speech gain: active RMS of the library is ~0.04 (peak ~0.24), far
  // below TIA levels. x7 over the original 16384 scale (+17 dB) puts
  // speech RMS in the same league as the TIA; peaks above the knee are
  // compressed instead of clipping.
  constexpr float SPEECH_SCALE = 114688.0F;  // 7 * 16384
  constexpr float SPEECH_KNEE = 15000.0F;
  constexpr float SPEECH_KNEE_SLOPE = 0.22F;
  constexpr float DUCK_MAX = 0.30F;          // TIA ducked up to -30%
  constexpr float TOTAL_KNEE = 30000.0F;
  constexpr float TOTAL_KNEE_SLOPE = 0.12F;

  float softKnee(float v, float knee, float slope)
  {
    if(v > knee) return knee + (v - knee) * slope;
    if(v < -knee) return -knee + (v + knee) * slope;
    return v;
  }

  float pullChipSample()
  {
    float s = 0.0F;
    if(theChip)
    {
      theAudible = sj_render(theChip, &s, 1);
      // Speech shares one sample stream with the TIA: a value that is not
      // a number would silence the game until the next ROM. Whatever the
      // reason, restart the chip instead.
      if(!std::isfinite(s))
      {
        sj_power_on(theChip);
        theAudible = false;
        s = 0.0F;
      }
    }
    return s;
  }

  void decayEnvelope()
  {
    if(theEnvelope == 0.0F) return;
    const float release = 48.0F / static_cast<float>(theRate);
    theEnvelope += (0.0F - theEnvelope) * release;
    if(theEnvelope < 1e-5F) theEnvelope = 0.0F;
  }
} // namespace

void SpeakJetMixer::attach(sj_chip* chip)
{
  theChip = chip;
  restart();
}

void SpeakJetMixer::detach(sj_chip* chip)
{
  if(theChip == chip)
  {
    theChip = nullptr;
    restart();
  }
}

void SpeakJetMixer::restart()
{
  thePhase = 0.0;
  thePrev = theCurr = 0.0F;
  thePrimed = false;
  theAudible = false;
  theEnvelope = 0.0F;
}

void SpeakJetMixer::setSampleRate(uInt32 rate)
{
  if(rate > 0) theRate = rate;
}

float SpeakJetMixer::nextSample()
{
  if(!theChip) return 0.0F;

  // Skip the render while the chip is mute, or every game with an AtariVox
  // would pay for it all the time. Mute means: nothing buffered, nothing
  // sounding (control mode sounds included), last render produced no sound,
  // and no interpolation tail left. READY/half-full depend only on the
  // input buffer, so detection is untouched; the first written byte makes
  // the chip busy and rendering resumes, tail included. The ducking
  // envelope still decays so the TIA level recovers.
  if(sj_idle(theChip) && !theAudible &&
     (!thePrimed || (thePrev == 0.0F && theCurr == 0.0F)))
  {
    decayEnvelope();
    return 0.0F;
  }

  if(!thePrimed)
  {
    thePrev = pullChipSample();
    theCurr = pullChipSample();
    thePhase = 0.0;
    thePrimed = true;
  }

  const float out = thePrev +
    static_cast<float>(thePhase) * (theCurr - thePrev);

  // Envelope for ducking: the time constants are 1/480 s (attack) and
  // 1/48 s (release)
  const float mag = std::fabs(out);
  const float attack = 480.0F / static_cast<float>(theRate);
  const float release = 48.0F / static_cast<float>(theRate);
  theEnvelope += (mag - theEnvelope) *
                 (mag > theEnvelope ? attack : release);
  if(theEnvelope < 1e-5F) theEnvelope = 0.0F;

  // Advance by chip-rate / TIA-rate chip samples per TIA sample: exactly 1
  // for NTSC, 31440 / 31200 for PAL.
  thePhase += static_cast<double>(SJ_SAMPLE_RATE) /
              static_cast<double>(theRate);
  while(thePhase >= 1.0)
  {
    thePhase -= 1.0;
    thePrev = theCurr;
    theCurr = pullChipSample();
  }
  return out;
}

Int16 SpeakJetMixer::mix(Int16 tia, float speech)
{
  // No speech and envelope fully decayed: bit-identical TIA.
  if(speech == 0.0F && theEnvelope == 0.0F) return tia;

  // Turn the TIA down while speech is active, so the voice sits on top
  // instead of fighting the game audio for the same headroom. The TIA
  // tables are unipolar and silence is 0, so this is a plain scaling:
  // turning it down towards the middle of the range would add a DC step
  // to every phrase, heard as a thump.
  float duck = theEnvelope * 6.0F;
  if(duck > 1.0F) duck = 1.0F;
  duck *= DUCK_MAX;
  const float tiaDucked = static_cast<float>(tia) * (1.0F - duck);

  const float voice = softKnee(speech * SPEECH_SCALE,
                               SPEECH_KNEE, SPEECH_KNEE_SLOPE);

  // Soft-clamp the sum: loud TIA peaks coinciding with speech peaks
  // saturate gently instead of hard-clipping.
  float v = softKnee(tiaDucked + voice, TOTAL_KNEE, TOTAL_KNEE_SLOPE);
  if(v > 32767.0F) v = 32767.0F;
  if(v < -32768.0F) v = -32768.0F;
  return static_cast<Int16>(std::lround(v));
}
