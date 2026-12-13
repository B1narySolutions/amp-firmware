// A2-Lite equations and weight ordering follow NeuralAmpModelerCore's WaveNet.
// See NAM-LICENSE for the upstream MIT notice.
#include "models/a2_lite.h"
#include <algorithm>
#include <cmath>

using namespace a2_lite;

// The head's taps are one frame apart, so a pass of four reads each history
// frame for up to four outputs.
constexpr int kHeadTapsPerPass = 4;
static_assert(kHeadTaps % kHeadTapsPerPass == 0, "ProcessHead runs whole passes only");

// Outputs each pass works on side by side. Independent of the taps per pass.
constexpr int kHeadFramesPerStep = 4;

#ifdef A2_LITE_PROFILE
#include "stm32h7xx.h"

namespace a2_lite::profile {
volatile uint32_t input_cycles = 0;
volatile uint32_t layer_cycles[kLayers] = {};
volatile uint32_t head_cycles = 0;

void EnableCycleCounter() {
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->LAR = 0xC5ACCE55; // Unlock DWT writes on the Cortex-M7.
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}
} // namespace a2_lite::profile

// Adds the cycles since the previous lap to `total`.
#define A2_PROFILE_START uint32_t profile_mark = DWT->CYCCNT
#define A2_PROFILE_LAP(total)                     \
    do {                                          \
        const uint32_t now = DWT->CYCCNT;         \
        (total) = (total) + (now - profile_mark); \
        profile_mark = now;                       \
    } while (0)
#else
#define A2_PROFILE_START
#define A2_PROFILE_LAP(total)
#endif

void A2Lite::DelayLine::Resize(int context_frames, int max_block_size, int read_span) {
    // History plus one block; the mirror region lies past the ring's end.
    period = context_frames + max_block_size;
    mirror = read_span; // At most period: a pass never spans more than its layer's context plus a block.
    samples.assign(static_cast<std::size_t>(period + mirror) * kChannels, 0.0f);
    write = 0;
}

void A2Lite::DelayLine::Fill(const float *frame) {
    for (std::size_t i = 0; i < samples.size(); i += kChannels)
        std::copy(frame, frame + kChannels, &samples[i]); // check-patterns: allow mem-copy: a memmove call, but Fill runs only from Prewarm in Reset, never per block.
}

int A2Lite::DelayLine::Commit(int frame_count) {
    // frame_count never exceeds one block, which is at most `period` and `mirror`.
    const int start = write;
    const int end = start + frame_count;
    float *ring = samples.data();
    float *mirrored = ring + static_cast<std::size_t>(period) * kChannels;

    // Frames written past the ring's end are in the mirror; copy them to the ring's start.
    for (int i = 0; i < (end - period) * kChannels; ++i)
        ring[i] = mirrored[i];

    // Frames written in [0, mirror) also need their copy past the ring's end.
    for (int i = start * kChannels; i < std::min(end, mirror) * kChannels; ++i)
        mirrored[i] = ring[i];

    // Advance the write position, wrapping at the end.
    write = end >= period ? end - period : end;
    return start;
}

// max(x, 0.01x) equals x for x >= 0 and 0.01x otherwise, including signed
// zeros, infinities, and NaN, and compiles to a single vmaxnm instead of a
// compare, an FPSCR transfer, and a conditional select.
static float LeakyRelu(float x) { return std::fmax(x, 0.01f * x); }

A2Lite::A2Lite(const float *weights) : input_projection_(weights) {
    // Skip the input projection; layer weights follow it.
    const float *next = weights + kChannels;
    for (std::size_t i = 0; i < layers_.size(); ++i) {
        auto &layer = layers_[i];
        layer.kernel_size = kKernelSizes[i];
        layer.dilation = kDilations[i];

        // Point at each piece of this layer's weights, in stream order. The
        // two biases, after the taps and the residual, are folded in below.
        layer.taps = next;
        layer.conditioning = layer.taps + layer.kernel_size * kWeightsPerTap + kChannels;
        layer.residual = layer.conditioning + kChannels;
        next += LayerWeightCount(layer.kernel_size);
    }
    FoldResidualBiases();

    // The head's weights come last.
    head_taps_ = next;
    head_bias_ = next[kHeadTaps * kChannels];
    head_scale_ = next[kHeadTaps * kChannels + 1];
}

void A2Lite::FoldResidualBiases() {
    // Sum of the residual biases so far: what this layer's history leaves out.
    // Double, so that each bias is rounded only once.
    double left_out[kChannels] = {};
    for (auto &layer : layers_) {
        const float *bias = layer.taps + layer.kernel_size * kWeightsPerTap;
        const float *residual_bias = layer.residual + kChannels * kChannels;

        // Add the convolution of that constant to the layer's own bias.
        for (int out = 0; out < kChannels; ++out) {
            double folded = static_cast<double>(bias[out]);
            for (int tap = 0; tap < layer.kernel_size; ++tap)
                for (int in = 0; in < kChannels; ++in)
                    folded += static_cast<double>(layer.taps[tap * kWeightsPerTap + in * kChannels + out]) * left_out[in];
            layer.bias[out] = static_cast<float>(folded);
        }

        // The next layer's history also leaves out this layer's residual bias.
        for (int out = 0; out < kChannels; ++out)
            left_out[out] += static_cast<double>(residual_bias[out]);
    }
}

void A2Lite::Reset(int max_block_size) {
    const int block = std::max(max_block_size, 1);

    // Size each layer's history for its kernel's context plus one block.
    for (auto &layer : layers_)
        // A two-tap pass reads its second tap one dilation past its window.
        layer.history.Resize((layer.kernel_size - 1) * layer.dilation, block, block + layer.dilation);
    // The head fetches a window per pass, whose later taps read up to three frames past a block.
    head_history_.Resize(kHeadTaps - 1, block, block + kHeadTapsPerPass - 1);

    // Allocate the per-block working buffer, then prewarm the delay lines to their silent steady state.
    activation_.assign(static_cast<std::size_t>(block) * kChannels, 0.0f);
    Prewarm();
}

// In silence every delay line settles to a constant frame, so compute those
// frames directly instead of processing a receptive field of zeros as
// upstream does. With zero input, each layer sees a constant residual, the
// dilated convolution reduces to the sum of its taps, and conditioning drops
// out. Sums follow ProcessLayer's order.
void A2Lite::Prewarm() {
    float residual[kChannels] = {}; // input projection of silence
    float skip[kChannels] = {};
    for (auto &layer : layers_) {
        // Every past frame the layer sees is the same constant.
        layer.history.Fill(residual);

        // Convolution of that constant, then the activation and skip sum.
        float a[kChannels];
        for (int out = 0; out < kChannels; ++out) {
            a[out] = layer.bias[out];
            for (int tap = 0; tap < layer.kernel_size; ++tap)
                for (int in = 0; in < kChannels; ++in)
                    a[out] += layer.taps[tap * kWeightsPerTap + in * kChannels + out] * residual[in];
            a[out] = LeakyRelu(a[out]);
            skip[out] += a[out];
        }

        // Residual projection gives the next layer's constant input.
        for (int out = 0; out < kChannels; ++out)
            for (int in = 0; in < kChannels; ++in)
                residual[out] += layer.residual[out * kChannels + in] * a[in];
    }

    // The head sees the final skip sum as a constant.
    head_history_.Fill(skip);
}

// Accumulates one or two taps across a block. Everything hot is held in
// local scalars, so stores to the accumulator never force weight or history
// reloads. Each output channel sums taps and inputs in upstream order.
// Processing two frames per iteration for more independent FMA chains was
// measured ~13% slower per tap on the Seed. The first call of a layer starts
// each sum from `bias` instead of reading back a bias-filled activation.
// Fusing ProcessLayer's output stage into the last call was also measured
// slower (~1.8% per block): kernel-6 layers end on a two-tap pass, whose 18
// tap weights plus the output stage's constants and running sums exceed the 32
// FPU registers, and the per-frame spills cost more than the saved reload.
template <int kTaps, bool kFromBias> static void AccumulateTaps(float *activation, const float *bias, const float *weights, const float *history, int history_stride, int frame_count) {
    // Copy the weights and bias to locals so they stay in registers.
    float w[kTaps * kWeightsPerTap];
    for (int i = 0; i < kTaps * kWeightsPerTap; ++i)
        w[i] = weights[i];
    const float b0 = bias[0], b1 = bias[1], b2 = bias[2];

    for (int t = 0; t < frame_count; ++t, activation += kChannels, history += kChannels) {
        // Start from the bias on a layer's first pass, else the running sums.
        float a0 = kFromBias ? b0 : activation[0];
        float a1 = kFromBias ? b1 : activation[1];
        float a2 = kFromBias ? b2 : activation[2];

        // Multiply each tap's 3x3 weights by the history frame it reads.
        for (int tap = 0; tap < kTaps; ++tap) {
            const float *h = history + tap * history_stride;
            const float h0 = h[0], h1 = h[1], h2 = h[2];
            const float *tw = w + tap * kWeightsPerTap;
            a0 += tw[0] * h0;
            a0 += tw[3] * h1;
            a0 += tw[6] * h2;
            a1 += tw[1] * h0;
            a1 += tw[4] * h1;
            a1 += tw[7] * h2;
            a2 += tw[2] * h0;
            a2 += tw[5] * h1;
            a2 += tw[8] * h2;
        }

        // Store the sums for the next pass or the output stage.
        activation[0] = a0;
        activation[1] = a1;
        activation[2] = a2;
    }
}

constexpr bool EveryKernelHasTwoTaps() {
    for (int kernel_size : kKernelSizes)
        if (kernel_size < 2)
            return false;
    return true;
}
static_assert(EveryKernelHasTwoTaps(), "ProcessLayer starts each layer with a two-tap pass");

template <bool kIsLast> void A2Lite::FinishLayer(const Layer &layer, const float *activation, const float *conditioning, const float *layer_input, float *skip, float *next_input, int frame_count) {
    // Input conditioning, leaky ReLU, the 1x1 residual projection back onto
    // the layer input, which gives the next layer's input, and the skip
    // connection. The last layer has no next layer, so it skips the projection.

    // Copy the per-layer constants to locals so they stay in registers.
    const float c0 = layer.conditioning[0], c1 = layer.conditioning[1], c2 = layer.conditioning[2];
    float r[kWeightsPerTap];
    for (int i = 0; i < kWeightsPerTap; ++i)
        r[i] = layer.residual[i];

    for (int t = 0; t < frame_count; ++t, activation += kChannels, skip += kChannels) {
        // Add the conditioning input to the convolution sums.
        const float x = conditioning[t];
        float a0 = activation[0] + c0 * x;
        float a1 = activation[1] + c1 * x;
        float a2 = activation[2] + c2 * x;

        // Nonlinearity.
        a0 = LeakyRelu(a0);
        a1 = LeakyRelu(a1);
        a2 = LeakyRelu(a2);

        // Residual: add the projected activation to the layer input, writing
        // the sum into the next layer's history. The residual bias is already
        // in the later layers' biases. All three sums come before the stores,
        // which the compiler must assume could change what they read, so it
        // can interleave the sums. With the skip sum first instead, GCC adds
        // three register moves per frame.
        if constexpr (!kIsLast) {
            const float n0 = layer_input[0] + r[0] * a0 + r[1] * a1 + r[2] * a2;
            const float n1 = layer_input[1] + r[3] * a0 + r[4] * a1 + r[5] * a2;
            const float n2 = layer_input[2] + r[6] * a0 + r[7] * a1 + r[8] * a2;
            next_input[0] = n0;
            next_input[1] = n1;
            next_input[2] = n2;
            layer_input += kChannels;
            next_input += kChannels;
        }

        // Add to the skip sum.
        skip[0] += a0;
        skip[1] += a1;
        skip[2] += a2;
    }
}

void A2Lite::ProcessLayer(Layer &layer, const float *conditioning, float *skip, float *next_input, int frame_count) {
    // Add this block of layer input, already written in place, to the history.
    const int start = layer.history.Commit(frame_count);

    // Dilated convolution. Tap i reads (kernel_size - 1 - i) * dilation
    // frames back; consecutive taps are one dilation apart. Every kernel
    // size is at least 2, so the first pair always exists.
    float *activation = activation_.data();
    const int history_stride = layer.dilation * kChannels;
    const auto window = [&](int tap) { return layer.history.Window(start, (layer.kernel_size - 1 - tap) * layer.dilation); };
    // First tap pair starts the sums from the bias.
    AccumulateTaps<2, true>(activation, layer.bias, layer.taps, window(0), history_stride, frame_count);

    // Remaining taps, two at a time, plus a last single tap if odd.
    int tap = 2;
    for (; tap + 2 <= layer.kernel_size; tap += 2)
        AccumulateTaps<2, false>(activation, layer.bias, layer.taps + tap * kWeightsPerTap, window(tap), history_stride, frame_count);
    if (tap < layer.kernel_size)
        AccumulateTaps<1, false>(activation, layer.bias, layer.taps + tap * kWeightsPerTap, window(tap), history_stride, frame_count);

    // The last layer's output would go nowhere, so it only adds to the skip sums.
    const float *layer_input = layer.history.Window(start, 0);
    if (next_input)
        FinishLayer<false>(layer, activation, conditioning, layer_input, skip, next_input, frame_count);
    else
        FinishLayer<true>(layer, activation, conditioning, layer_input, skip, next_input, frame_count);
}

// Adds one pass of head taps to kFrames neighbouring outputs. Each output sums
// its taps and channels in upstream order, which makes one long chain of
// dependent multiply-adds, so running several outputs side by side gives the
// FPU independent work while it waits on each chain.
template <int kFrames> static inline void AccumulateHeadFrames(float *output, const float *w, const float *history) {
    // Hold the running sums in locals so they stay in registers.
    float o[kFrames];
    for (int frame = 0; frame < kFrames; ++frame)
        o[frame] = output[frame];

    for (int tap = 0; tap < kHeadTapsPerPass; ++tap)
        for (int channel = 0; channel < kChannels; ++channel)
            for (int frame = 0; frame < kFrames; ++frame)
                o[frame] += w[tap * kChannels + channel] * history[(frame + tap) * kChannels + channel];

    for (int frame = 0; frame < kFrames; ++frame)
        output[frame] = o[frame];
}

void A2Lite::ProcessHead(float *output, int frame_count) {
    // Add this block of skip sums, already written in place, to the head's history.
    const int start = head_history_.Commit(frame_count);

    // Start each output sample from the head bias.
    const float bias = head_bias_;
    for (int t = 0; t < frame_count; ++t)
        output[t] = bias;

    // Four taps per pass, oldest history frame first.
    for (int tap = 0; tap < kHeadTaps; tap += kHeadTapsPerPass) {
        // Copy this pass's weights to locals so they stay in registers.
        float w[kHeadTapsPerPass * kChannels];
        for (int i = 0; i < kHeadTapsPerPass * kChannels; ++i)
            w[i] = head_taps_[tap * kChannels + i];
        const float *history = head_history_.Window(start, kHeadTaps - 1 - tap);

        // Several outputs at a time, then any left over one by one.
        int t = 0;
        for (; t + kHeadFramesPerStep <= frame_count; t += kHeadFramesPerStep)
            AccumulateHeadFrames<kHeadFramesPerStep>(output + t, w, history + t * kChannels);
        for (; t < frame_count; ++t)
            AccumulateHeadFrames<1>(output + t, w, history + t * kChannels);
    }

    // Apply the output scale.
    const float scale = head_scale_;
    for (int t = 0; t < frame_count; ++t)
        output[t] *= scale;
}

void A2Lite::Process(const float *input, float *output, int frame_count) noexcept {
    A2_PROFILE_START;
    const float *x = input;

    // Input projection: expand each mono sample into kChannels values, the
    // first layer's input.
    float *first_input = layers_[0].history.NextBlock();
    for (int t = 0; t < frame_count; ++t)
        for (int channel = 0; channel < kChannels; ++channel)
            first_input[t * kChannels + channel] = input_projection_[channel] * x[t];

    // Clear the skip sums, which sit in the head's history; every layer adds into them.
    float *skip = head_history_.NextBlock();
    for (int i = 0; i < frame_count * kChannels; ++i)
        skip[i] = 0.0f;
    A2_PROFILE_LAP(profile::input_cycles);

    // Run the whole block through each layer in turn, each writing the next one's input.
    constexpr std::size_t kLast = kLayers - 1;
    for (std::size_t i = 0; i < kLast; ++i) {
        ProcessLayer(layers_[i], x, skip, layers_[i + 1].history.NextBlock(), frame_count);
        A2_PROFILE_LAP(profile::layer_cycles[i]);
    }
    ProcessLayer(layers_[kLast], x, skip, nullptr, frame_count);
    A2_PROFILE_LAP(profile::layer_cycles[kLast]);

    // Head: 16-tap convolution of the skip sums down to the mono output.
    ProcessHead(output, frame_count);
    A2_PROFILE_LAP(profile::head_cycles);
}
