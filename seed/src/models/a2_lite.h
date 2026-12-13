#pragma once

#include "models/amp_model.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

// Shape of the A2-Lite WaveNet. convert_a2.py validates that every embedded
// model matches it, so the engine never parses configuration at runtime.
namespace a2_lite {
constexpr int kChannels = 3;
constexpr int kLayers = 23;
constexpr int kHeadTaps = 16;

// Per layer: taps in the convolution, and frames between neighbouring taps.
constexpr std::array<int, kLayers> kKernelSizes = {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 15, 15, 6, 6, 6, 6, 6, 6, 6};
constexpr std::array<int, kLayers> kDilations = {1, 3, 7, 17, 41, 101, 239, 1, 3, 7, 17, 41, 101, 239, 1, 13, 1, 3, 7, 17, 41, 101, 239};

// Weight stream produced by convert_a2.py:
//   input projection[kChannels]
//   per layer: taps[kernel_size][in][out], bias[kChannels], conditioning[kChannels],
//              residual[out][in], residual bias[kChannels]
//   head taps[kHeadTaps][kChannels], head bias, output scale
constexpr int kWeightsPerTap = kChannels * kChannels; // One 3x3 matrix per tap.

// Weights after a layer's taps: three per-channel vectors plus the 3x3 residual.
constexpr int kLayerTailWeights = 3 * kChannels + kChannels * kChannels;

constexpr int LayerWeightCount(int kernel_size) { return kernel_size * kWeightsPerTap + kLayerTailWeights; }

constexpr std::size_t WeightCount() {
    std::size_t count = kChannels;
    for (int kernel_size : kKernelSizes)
        count += LayerWeightCount(kernel_size);
    return count + kHeadTaps * kChannels + 2;
}
} // namespace a2_lite

#ifdef A2_LITE_PROFILE
// Cumulative DWT cycle counts per stage, added to by the audio callback.
// Readers diff successive snapshots; uint32_t subtraction handles wrap.
namespace a2_lite::profile {
extern volatile uint32_t input_cycles;
extern volatile uint32_t layer_cycles[kLayers];
extern volatile uint32_t head_cycles;
void EnableCycleCounter();
} // namespace a2_lite::profile
#endif

// Fixed-shape A2-Lite inference. Weights must outlive this object. Buffers are allocated in Reset; process never allocates.
//
// Each layer's delay line only holds that layer's own input (less a constant;
// see FoldResidualBiases), so a block is processed layer by layer rather than
// sample by sample. Delay lines are
// ring buffers whose first frames are mirrored past the end, so the windows
// each tap pass reads are contiguous and taps are plain offsets. Each layer
// writes its output straight into the next layer's delay line, and the skip
// sums build up in the head's, so the only copies are between a ring and its
// mirror.
class A2Lite final : public AmpModel {
  public:
    static constexpr std::size_t kWeights = a2_lite::WeightCount();
    explicit A2Lite(const float *weights);
    double SampleRate() const override { return 48000.0; }
    void Reset(int max_block_size) override;
    void Process(const float *input, float *output, int frame_count) noexcept override;

  private:
    // Ring of `period` interleaved [frame][kChannels] frames. Frames
    // [0, mirror) are also stored at [period, period + mirror), so a read
    // that starts inside the ring and spans up to `mirror` frames is
    // contiguous.
    struct DelayLine {
        std::vector<float> samples;
        int period = 0; // context frames plus one block
        int mirror = 0; // longest span read from one window start, at least one block
        int write = 0;  // next frame to write, in [0, period)

        void Resize(int context_frames, int max_block_size, int read_span);
        // Sets every stored frame to `frame`.
        void Fill(const float *frame);
        // Where to write the next block: room for one whole block of
        // contiguous frames, running into the mirror if it passes the ring's
        // end. Call Commit once they are written, before reading any window.
        float *NextBlock() { return &samples[static_cast<std::size_t>(write) * a2_lite::kChannels]; }
        // Adds the frames written at NextBlock to the ring, updating the
        // second copy of any that have one, and returns their start position.
        int Commit(int frame_count);
        // Address of the frame `frames_back` before `start` (a Commit result).
        // If start - frames_back is negative, the window begins near the
        // ring's end; the mirror keeps reads from it contiguous.
        const float *Window(int start, int frames_back) const {
            int index = start - frames_back;
            if (index < 0)
                index += period;
            return &samples[static_cast<std::size_t>(index) * a2_lite::kChannels];
        }
    };

    struct Layer {
        // Views into the weight stream; see the layout above.
        // taps is [tap][in][out]; residual is [out][in].
        const float *taps = nullptr;
        const float *conditioning = nullptr;
        const float *residual = nullptr;
        // The convolution's bias, plus what the residual biases of the layers
        // before add to this layer's sums; see FoldResidualBiases.
        float bias[a2_lite::kChannels] = {};
        int kernel_size = 0;
        int dilation = 0;
        DelayLine history;
    };

    // Sets each layer's bias. A layer's residual bias adds a constant to every
    // later layer's input, so instead of adding it every frame, delay lines
    // leave it out and each bias makes up for what its taps then miss.
    void FoldResidualBiases();
    // Sets all history to its state after endless silence.
    void Prewarm();
    // Dilated convolution, activation, skip sum and residual for one layer,
    // whose input is already written at its history's NextBlock. The layer's
    // output goes to `next_input`, which is null for the last layer.
    void ProcessLayer(Layer &layer, const float *conditioning, float *skip, float *next_input, int frame_count);
    // ProcessLayer's last stage, from the convolution sums on. A separate
    // function so that ProcessLayer, which holds the inlined tap loops, isn't
    // compiled twice: GCC then stops inlining them.
    template <bool kIsLast> static void FinishLayer(const Layer &layer, const float *activation, const float *conditioning, const float *layer_input, float *skip, float *next_input, int frame_count);
    // Turns the skip sums at the head history's NextBlock into the mono output.
    void ProcessHead(float *output, int frame_count);

    const float *input_projection_;
    std::array<Layer, a2_lite::kLayers> layers_;
    const float *head_taps_;
    float head_bias_;
    float head_scale_;
    DelayLine head_history_;
    // One block of [frame][kChannels] convolution sums for the current layer.
    std::vector<float> activation_;
};
