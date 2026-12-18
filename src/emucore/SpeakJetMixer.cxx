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
    if(theChip) theAudible = sj_render(theChip, &s, 1);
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
  thePhase = 0.0;
  thePrimed = false;
  theAudible = false;
  theEnvelope = 0.0F;
}

void SpeakJetMixer::detach(sj_chip* chip)
{
  if(theChip == chip) {
    theChip = nullptr;
    thePrimed = false;
    theAudible = false;
    theEnvelope = 0.0F;
  }
}

void SpeakJetMixer::setSampleRate(uInt32 rate)
{
  if(rate > 0) theRate = rate;
}

float SpeakJetMixer::nextSample()
{
  if(!theChip) return 0.0F;

  // Build 8: skip the render while the chip is mute. Rendering every
  // sample at 48 kHz (48-tap sinc, double precision) cost real CPU
  // even between phrases -- and, before this build, in every game
  // whose right joystick had been converted to an AtariVox
  // (Draconian on hardware, 18/12/2026: clearly worse than the
  // pre-AtariVox build). Mute means: nothing buffered, not speaking,
  // last render produced no sound, and no interpolation tail left.
  // READY/half-full depend only on the input buffer, so detection is
  // untouched; the first written byte makes sj_buffered() non-zero
  // and rendering resumes, tail included (we keep rendering until
  // sj_render reports silence and prev/curr are both zero). The
  // ducking envelope still decays so the TIA level recovers.
  if(sj_buffered(theChip) == 0 && !sj_speaking(theChip) &&
     !theAudible &&
     (!thePrimed || (thePrev == 0.0F && theCurr == 0.0F)))
  {
    decayEnvelope();
    return 0.0F;
  }

  if(!thePrimed) {
    thePrev = pullChipSample();
    theCurr = pullChipSample();
    thePhase = 0.0;
    thePrimed = true;
  }

  const float out = thePrev +
    static_cast<float>(thePhase) * (theCurr - thePrev);

  // Envelope for ducking: ~10 ms attack, ~100 ms release at 48 kHz,
  // scaled by the actual playback rate.
  const float mag = std::fabs(out);
  const float attack = 480.0F / static_cast<float>(theRate);
  const float release = 48.0F / static_cast<float>(theRate);
  theEnvelope += (mag - theEnvelope) *
                 (mag > theEnvelope ? attack : release);
  if(theEnvelope < 1e-5F) theEnvelope = 0.0F;

  // Advance by chip-rate / playback-rate chip samples per output sample.
  // At 48000 Hz (RetroN 77) this is exactly 1.0: no resampling artefacts.
  thePhase += static_cast<double>(SJ_SAMPLE_RATE) /
              static_cast<double>(theRate);
  while(thePhase >= 1.0) {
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

  // Duck the TIA towards its centre (the resistor tables are unipolar,
  // 0..32767) while speech is active, so the voice sits on top instead
  // of fighting the game audio for the same headroom.
  float duck = theEnvelope * 6.0F;
  if(duck > 1.0F) duck = 1.0F;
  duck *= DUCK_MAX;
  const float tiaDucked = 16384.0F +
    (static_cast<float>(tia) - 16384.0F) * (1.0F - duck);

  const float voice = softKnee(speech * SPEECH_SCALE,
                               SPEECH_KNEE, SPEECH_KNEE_SLOPE);

  // Soft-clamp the sum: loud TIA peaks coinciding with speech peaks
  // saturate gently instead of hard-clipping (the disturbance heard
  // in build 3).
  float v = softKnee(tiaDucked + voice, TOTAL_KNEE, TOTAL_KNEE_SLOPE);
  if(v > 32767.0F) v = 32767.0F;
  if(v < -32768.0F) v = -32768.0F;
  return static_cast<Int16>(std::lround(v));
}
