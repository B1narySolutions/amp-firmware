#pragma once
// Two passes over the newest 40 ms of input:
// 1. YIN (de Cheveigne & Kawahara 2002) at 24 kHz. Starting from the shortest lag picks the period
// rather than a multiple of it, even when the fundamental is weak.
// 2. At 48 kHz, the raw difference at the lags around pass 1's, refined by a parabola.
//
// Both read the whole band-limited waveform, as clip-on, pedal and phone tuners do. A real string's
// upper partials run a little sharp, so this reads a few cents above the fundamental alone on the
// low E and G strings. Low-passing pass 2 down to the fundamental read those strings 7 to 8 cents
// flat against a reference tuner (2026-11-17).
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace tuner {

class Detector {
  public:
    // The filters and lags are designed for this rate; SetSampleRate() corrects the readings for a
    // clock that runs a little off it (the Seed's runs at 48014.3 Hz).
    static constexpr float kRate = 48000.0f;
    static constexpr float kMinHz = 55.0f;
    static constexpr float kMaxHz = 1400.0f;

    // Pass 1, at 24 kHz.
    static constexpr float kCoarseRate = kRate / 2;
    static constexpr int kMinLag = static_cast<int>(kCoarseRate / kMaxHz);
    static constexpr int kMaxLag = static_cast<int>(kCoarseRate / kMinHz) + 2;
    static constexpr int kWindow = 512;                                       // samples summed per lag
    // YIN's threshold on the normalised difference: a dip under it is a period. Lower rejects more
    // noisy notes; higher risks an octave error on a weak fundamental.
    static constexpr float kThreshold = 0.15f;
    static constexpr int kCoarse = kWindow + kMaxLag + 2; // at 24 kHz, about 40 ms

    // Pass 2, at 48 kHz.
    static constexpr int kFineWindow = 2 * kWindow;
    static constexpr int kFineReach = 3;
    static constexpr int kFine = kFineWindow + 2 * kMaxLag + 2 * kFineReach + 2;
    static constexpr int kNeeded = 2 * kCoarse > kFine ? 2 * kCoarse : kFine;
    // A power of two. Estimate() copies the newest kNeeded samples while Push() goes on writing:
    // the rest (about 2190 samples, 45 ms) is the margin before Push() could reach them.
    static constexpr int kRing = 4096;

    // Quieter than this (RMS of the analysed window) counts as no note. A guitar arrived at -50 to
    // -58 dBFS on the amp board, silence at -102: -75 keeps a ringing string well into its decay.
    static constexpr float kMinLevelDb = -75.0f;

    struct Result {
        float hz;       // 0 when there is no clear pitch
        float level_db; // dBFS (-120 for silence)
        float clarity;  // near 1 for a clean note, 0 for none
    };

    Detector() { Reset(); }

    // Main loop, before or between Estimate() calls.
    void SetSampleRate(float hz) { rate_scale_ = hz / kRate; }
    // Audio thread. Never waits for Estimate().
    void Push(const float *x, std::size_t n);
    // Main loop, some 20 times a second (about 230k multiply-adds).
    // No pitch until kNeeded samples have arrived since Reset().
    Result Estimate();
    // Only while Push() isn't running.
    void Reset();

  private:
    struct Biquad {
        float b0, b1, b2, a1, a2;
        float z1 = 0, z2 = 0;
        float Process(float x) {
            const float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };
    float Difference(const float *x, int window, int lag) const;

    // Audio thread.
    Biquad lowpass_[2];         // 4th-order Butterworth at 5 kHz, against aliasing at 24 kHz
    float hp_x_ = 0, hp_y_ = 0; // 1st-order high-pass at 30 Hz
    float ring_[kRing];
    std::atomic<uint32_t> written_{0}; // samples since Reset

    // Main loop.
    float rate_scale_ = 1.0f;
    float frame_[kFine];    // 48 kHz
    float coarse_[kCoarse]; // 24 kHz
    float diff_[kMaxLag + 2];
    float cmnd_[kMaxLag + 2];
};

}
