#pragma once
// A NAM capture is the amp at one fixed setting, so these knobs move the sound relative to it:
// every knob at 50 (Fender Bright off) is exactly the capture. The slots match the touchscreen's
// AMP knobs (wire ids amp.gain .. amp.level):
//
//              slot 0      1      2         3        4
//   Fender     VOLUME      BASS   MIDDLE    TREBLE   BRIGHT (switch: on at 50 and up)
//   Vox        VOLUME      BASS   CUT       TREBLE   MASTER
//   Marshall   PREAMP      BASS   MIDDLE    TREBLE   PRESENCE
//   Generic    GAIN        BASS   MIDDLE    TREBLE   LEVEL     (SD profiles: amp unknown)
//
// Bass/Middle/Treble run each amp's tone-stack circuit and divide out the capture's own stack at
// noon with a fixed fitted correction (within about 2 dB of the circuit at any setting).
//
// Only the Mac simulator (tools/amp_sim) runs this. Its cost on the Seed is unmeasured.
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace ampctl {

enum class Voicing : uint8_t { Fender, Vox, Marshall, Generic };
constexpr int kSlots = 5;

const char *SlotLabel(Voicing v, int slot);
bool SlotIsSwitch(Voicing v, int slot);
// 1 Fender, 2 Vox, 3 Marshall; anything else is Generic.
Voicing VoicingForAmpId(int amp_id);

class AmpControls {
  public:
    explicit AmpControls(double sample_rate = 48000.0);

    // Control thread. Knobs are 0..100. Takes effect at the start of the next block.
    void Configure(Voicing v, const int16_t knobs[kSlots]);

    // Audio thread, in place. Pre goes before the capture, Post after it.
    void ProcessPre(float *x, std::size_t n);
    void ProcessPost(float *x, std::size_t n);

    // Control thread. Relative to the capture, for the last Configure().
    double PostResponseDb(double hz) const;
    double DriveDb() const;

    void Reset();

  private:
    struct Biquad {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        double Response(double hz, double fs) const;
    };
    struct Coeffs {
        float drive = 1.0f;
        Biquad bright;
        double ts_b[4] = {1, 0, 0, 0}, ts_a[4] = {1, 0, 0, 0};
        double ts_gain = 1.0;
        Biquad corr[5];
        Biquad extra;
        float level = 1.0f;
    };
    void Build(Voicing v, const int16_t knobs[kSlots], Coeffs &c) const;
    void FitCorrection(Voicing v, Biquad corr[5], double &gain) const;
    double StackDb(Voicing v, double t, double m, double l, double hz) const;
    void PickUp();

    double fs_;
    // Configure() fills buffers_[write_] and swaps it into middle_ flagged kNew; the audio thread
    // swaps middle_ into read_ when flagged.
    static constexpr int kNew = 4;
    Coeffs buffers_[3];
    int write_ = 0, read_ = 2;
    std::atomic<int> middle_{1};

    // Control thread.
    Voicing voicing_ = Voicing::Generic;
    int16_t knobs_[kSlots] = {50, 50, 50, 50, 0};
    bool have_correction_ = false;
    Voicing correction_for_ = Voicing::Generic;
    Biquad correction_[5];
    double correction_gain_ = 1.0;

    // Audio thread.
    float drive_now_ = 1.0f, level_now_ = 1.0f;
    double bright_z_[2] = {}, ts_z_[3] = {}, corr_z_[5][2] = {}, extra_z_[2] = {};
};

}
