// SpeakJet (AtariVox speech) mixing glue, added for RetroN 77 firmware.
// Additive only: when no AtariVox is plugged in, nextSample() returns 0
// and the TIA audio path is bit-identical to before.
#ifndef SPEAKJET_MIXER_HXX
#define SPEAKJET_MIXER_HXX

#include "bspf.hxx"

struct sj_chip;

class SpeakJetMixer
{
  public:
    // Register/unregister the chip owned by an AtariVox controller.
    // Only one AtariVox can be audible at a time; the last registered wins,
    // unregistering a non-current chip is a no-op.
    static void attach(sj_chip* chip);
    static void detach(sj_chip* chip);

    // Forget the interpolation tail and the ducking, after the chip itself
    // has been restarted (power-on, state loading).
    static void restart();

    // The rate at which nextSample() is called: TIA samples per second of
    // EMULATED time, two per scanline (31440 for NTSC, 31200 for PAL). It is
    // NOT the rate of the sound card: the whole mix is resampled to that
    // later on, and a chip clocked with it would speak too slow and too low.
    static void setSampleRate(uInt32 rate);

    // Next SpeakJet sample in [-1,1], brought from SJ_SAMPLE_RATE to the TIA
    // rate by linear interpolation. Returns 0 when no AtariVox is attached.
    // Must be called once per TIA output sample so the chip advances in step
    // with emulated time (READY timing).
    static float nextSample();

    // Mix one TIA sample (unipolar, 0..32767 from the resistor tables)
    // with the speech sample returned by nextSample(). Speech is gained
    // up (its active RMS is only ~0.04, peak ~0.24) with a soft knee on
    // peaks, the TIA is turned down gently while speech is active, and the
    // sum is soft-clamped instead of hard-clipped. With no speech (sample 0,
    // envelope decayed) the TIA sample is returned bit-identical.
    static Int16 mix(Int16 tia, float speech);

  private:
    SpeakJetMixer() = delete;
};

#endif
