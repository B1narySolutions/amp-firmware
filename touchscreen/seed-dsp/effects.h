#pragma once
// The caller owns the delay memory, so on the Seed it can sit in the 64 MB SDRAM instead of the
// internal RAM the amp model needs.
//
// Turning delay or reverb off lets the echoes or the tail ring out; the others crossfade to the dry
// signal in 5 ms. Once off and silent, an effect costs nothing.
//
// Threading: Set() from the control thread; Process() from the audio thread, which picks up new
// settings at the start of the next block. Chorus, Delay and Reverb need Init() before Process().
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace fx {

constexpr float kSampleRate = 48000.0f;

constexpr int kMaxKnobs = 5;

class Settings {
  public:
    void Set(bool on, uint8_t model, const int16_t *knobs, int count);
    // Audio thread. True (and the values) when Set() was called since the last call.
    bool Take(bool &on, uint8_t &model, int16_t knobs[kMaxKnobs]);

  private:
    std::atomic<uint32_t> gen_{0};
    uint32_t seen_ = 0;
    std::atomic<bool> on_{false};
    std::atomic<uint8_t> model_{0};
    std::atomic<int16_t> knobs_[kMaxKnobs] = {};
};

// Knobs: THRESHOLD (-80 .. -20 dBFS), ATTACK (0.1 ..
// 20 ms), RELEASE (10 ms .. 1 s), RANGE (0 .. 90 dB).
class Gate {
  public:
    void Set(bool on, uint8_t, const int16_t knobs[4]) { settings_.Set(on, 0, knobs, 4); }
    void Process(float *x, std::size_t n);
    static float ThresholdDb(int16_t knob);
    static float RangeDb(int16_t knob);

  private:
    void Apply(bool on, const int16_t k[kMaxKnobs]);
    Settings settings_;
    bool on_ = false;
    float fade_ = 0;                // 0 = bypassed .. 1 = on
    float open_ = 0, close_ = 0;    // linear
    float att_ = 0, rel_ = 0, floor_ = 0;
    float env_ = 0, gain_ = 0;
    uint32_t hold_ = 0;
    bool is_open_ = false, started_ = false;
};

// Knobs: THRESHOLD (-60 .. 0 dBFS), RATIO (1:1 .. 20:1), ATTACK (0.1 .. 100 ms), RELEASE (20 ms ..
// 1 s), GAIN (-12 .. +24 dB). Feed-forward, peak detector, 6 dB soft knee.
class Compressor {
  public:
    void Set(bool on, uint8_t, const int16_t knobs[5]) { settings_.Set(on, 0, knobs, 5); }
    void Process(float *x, std::size_t n);
    static float ThresholdDb(int16_t knob);
    static float Ratio(int16_t knob);
    static float MakeupDb(int16_t knob);
    static float CurveDb(float in_db, float threshold_db, float ratio);
    float ReductionDb() const { return reduction_db_; }

  private:
    void Apply(bool on, const int16_t k[kMaxKnobs]);
    Settings settings_;
    bool on_ = false;
    float fade_ = 0;
    float thr_ = 0, ratio_ = 1, att_ = 0, rel_ = 0, makeup_db_ = 0;
    float level_ = 0;
    float reduction_db_ = 0;
};

// Half-band filter of `Pairs` coefficient pairs. Delay: 2 * Pairs - 1 input samples.
template <int Pairs> class HalfBand2x {
  public:
    static constexpr int kLatency = 2 * Pairs - 1;
    void Up(float x, float &first, float &second);
    float Down(float first, float second);

  private:
    static const float kCoefs[Pairs];
    float up_[4 * Pairs] = {}; // histories, stored twice (mirrored) so reads never wrap
    float down_odd_[4 * Pairs] = {}, down_even_[4 * Pairs] = {};
    int up_pos_ = 0, down_pos_ = 0;
};

// Knobs: GAIN, TONE, LEVEL (-30 .. +10 dB). Models: 0 Tube Screamer, 1 Big Muff, 2 Klon-style, 3
// Rat.
//
// Against aliasing, the clipping runs at 96 kHz (Tube Screamer, Klon: 23 samples, 0.48 ms, of delay
// while on) or 192 kHz (Big Muff, Rat: 27.5 samples, 0.57 ms).
class Drive {
  public:
    enum Model : uint8_t { kScreamer = 0, kMuff = 1, kKlon = 2, kRat = 3 };
    void Set(bool on, uint8_t model, const int16_t knobs[3]) { settings_.Set(on, model, knobs, 3); }
    void Process(float *x, std::size_t n);
    static float GainDb(uint8_t model, int16_t knob);

  private:
    void Apply(bool on, uint8_t model, const int16_t k[kMaxKnobs]);
    float Stage(float r); // 96 kHz: the gain stage (clipped at 192 kHz if x4_) plus the clean signal
    float Shape(float s); // 192 kHz if x4_, else 96: gain and clipping
    // Cubic soft clipper with first-order antiderivative anti-aliasing: the mean of the curve
    // between the previous input and this one.
    static float Clip(float x, float &prev);
    Settings settings_;
    HalfBand2x<12> outer_; // 48 <-> 96 kHz
    HalfBand2x<5> inner_;  // 96 <-> 192 kHz
    bool on_ = false, x4_ = false;
    uint8_t model_ = 0;
    float fade_ = 0;
    float gain_ = 0, gain2_ = 0, clean_ = 0, clip_ = 0, level_ = 0;
    float in_hp_a_ = 0, in_hp_z_ = 0;        // 96 kHz
    float bw_a_ = 0, bw_z_ = 0;              // Rat: the op-amp's bandwidth (192 kHz)
    float clip_prev_[2] = {};
    float mid_hp_a_ = 0, mid_hp_z_ = 0;      // Muff: coupling between the stages (192 kHz)
    float tone_lp_a_ = 0, tone_lp_z_ = 0, tone_hp_a_ = 0, tone_hp_z_ = 0, tone_ = 0;
    float clean_hist_[16] = {};              // at 96 kHz, delayed to line up
    int clean_pos_ = 0;
};

// Knobs: RATE, DEPTH, MIX (an equal-power crossfade: 0 = dry, 100 = only the modulated voices).
// Models: 0 Classic (one voice), 1 Dimension (two voices on opposite LFOs), 2 Ensemble (three
// voices 120 degrees apart, plus a 6.5 Hz shimmer).
class Chorus {
  public:
    static constexpr std::size_t kMemFloats = 2048; // 43 ms
    enum Model : uint8_t { kClassic = 0, kDimension = 1, kEnsemble = 2 };
    void Init(float *mem);
    void Set(bool on, uint8_t model, const int16_t knobs[3]) { settings_.Set(on, model, knobs, 3); }
    void Process(float *x, std::size_t n);
    static float RateHz(uint8_t model, int16_t knob);
    static float DepthMs(uint8_t model, int16_t knob);

  private:
    void Apply(bool on, uint8_t model, const int16_t k[kMaxKnobs]);
    float Read(float delay) const;
    Settings settings_;
    float *buf_ = nullptr;
    std::size_t w_ = 0;
    bool on_ = false;
    uint8_t model_ = 0;
    float fade_ = 0;
    float base_ = 0, depth_ = 0, rate_ = 0, depth_now_ = 0;
    float dry_ = 0, wet_ = 0, dry_now_ = 0, wet_now_ = 0;
    float phase_ = 0, phase2_ = 0;
};

// Knobs: TIME (40 ms .. 1 s), FEEDBACK, TONE, MIX. Models: 0 Digital, 1 Tape.
class Delay {
  public:
    static constexpr std::size_t kMemFloats = static_cast<std::size_t>(kSampleRate) + 1024; // 1 s plus the tape wow
    enum Model : uint8_t { kDigital = 0, kTape = 1 };

    // `mem` must hold kMemFloats floats and outlive the effect.
    void Init(float *mem);
    void Set(bool on, uint8_t model, const int16_t knobs[4]) { settings_.Set(on, model, knobs, 4); }
    void Process(float *x, std::size_t n);
    bool Active() const { return on_ || ringing_; }

    static float TimeMs(int16_t knob);
    static float Feedback(int16_t knob);

  private:
    void Apply(bool on, uint8_t model, const int16_t k[kMaxKnobs]);

    Settings settings_;
    float *buf_ = nullptr;
    std::size_t w_ = 0;
    bool on_ = false, ringing_ = false;
    uint8_t model_ = kDigital;
    float Read(float delay) const;
    float delay_target_ = 0, delay_now_ = 0, delay_next_ = 0, xfade_ = 0; // samples
    float fb_ = 0, wet_ = 0, in_gain_ = 0;
    float fb_now_ = 0, wet_now_ = 0, in_now_ = 0;
    float lp_a_ = 0, lp_z_ = 0;
    float hp_a_ = 0, hp_z_ = 0;   // tape: low cut in the loop
    float wow_phase_ = 0, flutter_phase_ = 0;
    uint32_t quiet_ = 0;          // samples in a row the loop has been silent
};

// Knobs: DECAY (range depends on the model), PRE-DELAY (0 .. 100
// ms), TONE, MIX. Models: 0 Hall, 1 Room, 2 Plate, 3 Spring.
class Reverb {
  public:
    static constexpr int kCombs = 8, kAllpasses = 4, kSprings = 2, kSpringStages = 24, kSpringStretch = 6;
    static constexpr std::size_t kMemFloats = 25000; // see effects.cpp for the layout
    enum Model : uint8_t { kHall = 0, kRoom = 1, kPlate = 2, kSpring = 3, kNoModel = 0xFF };

    void Init(float *mem);
    void Set(bool on, uint8_t model, const int16_t knobs[4]) { settings_.Set(on, model, knobs, 4); }
    void Process(float *x, std::size_t n);
    bool Active() const { return on_ || ringing_; }

    static float DecaySeconds(uint8_t model, int16_t knob);
    static float PredelayMs(int16_t knob);

  private:
    struct Line {
        float *buf = nullptr;
        uint32_t len = 0, max = 0, pos = 0;
    };
    void Apply(bool on, uint8_t model, const int16_t k[kMaxKnobs]);
    void Clear();

    Settings settings_;
    float *mem_ = nullptr;
    bool on_ = false, ringing_ = false;
    uint8_t model_ = 0;     // Init() sets kNoModel: the first Apply() lays out the memory
    Line pre_, comb_[kCombs], ap_[kAllpasses], spring_[kSprings];
    float comb_g_[kCombs] = {}, comb_in_[kCombs] = {}, comb_lp_[kCombs] = {};
    float ap_g_ = 0, damp_a_ = 0;
    float sp_x_[kSprings][kSpringStages][kSpringStretch] = {}, sp_y_[kSprings][kSpringStages][kSpringStretch] = {};
    float sp_g_[kSprings] = {}, sp_in_[kSprings] = {}, sp_lp_[kSprings] = {};
    uint32_t sp_phase_ = 0;
    float in_hp_z_ = 0, in_hp_a_ = 0;
    float wet_ = 0, wet_now_ = 0, in_gain_ = 0, in_now_ = 0;
    uint32_t pre_len_ = 0, quiet_ = 0;
};

// Effects before AMP in the chain run in ProcessPre (before the amp
// model), the rest in ProcessPost (after the amp and cabinet). Effects
// the Seed doesn't run (EQ, octave, phaser, tremolo) are ignored.
class Rig {
  public:
    // The link's effect ids (tools/param_ids.json). A parameter id is (effect << 8) | knob.
    enum : uint8_t { kGate = 1, kComp = 2, kDrive = 4, kAmp = 5, kChorus = 7, kDelay = 10, kReverb = 11 };
    static bool Runs(uint8_t fx);
    static constexpr int kChainMax = 11; // every effect but the cabinet, which is always last

    // Each buffer holds its effect's kMemFloats.
    void Init(float *delay_mem, float *reverb_mem, float *chorus_mem);
    // Control thread.
    void SetFx(uint8_t fx, bool on, uint8_t model);
    void SetParam(uint16_t id, int16_t value);
    void SetChain(const uint8_t *fx, uint8_t len);
    // Audio thread, in place.
    void ProcessPre(float *x, std::size_t n) { Run(x, n, true); }
    void ProcessPost(float *x, std::size_t n) { Run(x, n, false); }

    // Control thread.
    bool On(uint8_t fx) const { return Slot(fx) >= 0 && state_[Slot(fx)].on; }
    uint8_t Model(uint8_t fx) const { return Slot(fx) >= 0 ? state_[Slot(fx)].model : 0; }
    bool BeforeAmp(uint8_t fx) const;

  private:
    struct State {
        bool on;
        uint8_t model;
        int16_t knobs[kMaxKnobs];
    };
    static int Slot(uint8_t fx);
    void Push(uint8_t fx);
    void Run(float *x, std::size_t n, bool pre);
    // SetChain fills the spare copy and bumps the generation (32-bit: lock-free on the Seed, where
    // 64-bit atomics aren't); the audio thread keeps its last good copy if one changes under it.
    void LoadOrder();

    Gate gate_;
    Compressor comp_;
    Drive drive_;
    Chorus chorus_;
    Delay delay_;
    Reverb reverb_;
    State state_[6] = {};
    uint8_t chain_[2][kChainMax] = {};
    std::atomic<uint32_t> chain_gen_{0};
    uint32_t chain_seen_ = 0;          // audio thread
    uint8_t order_[kChainMax] = {};    // audio thread
};

}
