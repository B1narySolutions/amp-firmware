// A2-Lite equations and weight ordering follow NeuralAmpModelerCore's WaveNet.
// See NAM-LICENSE for the upstream MIT notice.
#include "models/a2_lite.h"
#include <algorithm>
#include <cmath>

using namespace a2_lite;

constexpr int kHeadTapsPerPass = 4;
static_assert(kHeadTaps % kHeadTapsPerPass == 0, "ProcessHead runs whole passes only");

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
}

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

    for (int i = 0; i < (end - period) * kChannels; ++i)
        ring[i] = mirrored[i];

    for (int i = start * kChannels; i < std::min(end, mirror) * kChannels; ++i)
        mirrored[i] = ring[i];

    write = end >= period ? end - period : end;
    return start;
}

// max(x, 0.01x) equals x for x >= 0 and 0.01x otherwise, including signed
// zeros, infinities, and NaN, and compiles to a single vmaxnm instead of a
// compare, an FPSCR transfer, and a conditional select.
static float LeakyRelu(float x) { return std::fmax(x, 0.01f * x); }

A2Lite::A2Lite(const float *weights) : input_projection_(weights) {
    const float *next = weights + kChannels;
    for (std::size_t i = 0; i < layers_.size(); ++i) {
        auto &layer = layers_[i];
        layer.kernel_size = kKernelSizes[i];
        layer.dilation = kDilations[i];

        layer.taps = next;
        layer.conditioning = layer.taps + layer.kernel_size * kWeightsPerTap + kChannels;
        layer.residual = layer.conditioning + kChannels;
        next += LayerWeightCount(layer.kernel_size);
    }
    FoldResidualBiases();

    head_taps_ = next;
    head_bias_ = next[kHeadTaps * kChannels];
    head_scale_ = next[kHeadTaps * kChannels + 1];
}

void A2Lite::FoldResidualBiases() {
    // Double, so that each bias is rounded only once.
    double left_out[kChannels] = {};
    for (auto &layer : layers_) {
        const float *bias = layer.taps + layer.kernel_size * kWeightsPerTap;
        const float *residual_bias = layer.residual + kChannels * kChannels;

        for (int out = 0; out < kChannels; ++out) {
            double folded = static_cast<double>(bias[out]);
            for (int tap = 0; tap < layer.kernel_size; ++tap)
                for (int in = 0; in < kChannels; ++in)
                    folded += static_cast<double>(layer.taps[tap * kWeightsPerTap + in * kChannels + out]) * left_out[in];
            layer.bias[out] = static_cast<float>(folded);
        }

        for (int out = 0; out < kChannels; ++out)
            left_out[out] += static_cast<double>(residual_bias[out]);
    }
}

void A2Lite::Reset(int max_block_size) {
    const int block = std::max(max_block_size, 1);

    for (auto &layer : layers_)
        // A two-tap pass reads its second tap one dilation past its window.
        layer.history.Resize((layer.kernel_size - 1) * layer.dilation, block, block + layer.dilation);
    // The head fetches a window per pass, whose later taps read up to three frames past a block.
    head_history_.Resize(kHeadTaps - 1, block, block + kHeadTapsPerPass - 1);

    activation_.assign(static_cast<std::size_t>(block) * kChannels, 0.0f);
    Prewarm();
}

// In silence every delay line settles to a constant frame, so compute those frames directly instead
// of processing a receptive field of zeros as upstream does. Sums follow ProcessLayer's order.
void A2Lite::Prewarm() {
    float residual[kChannels] = {};
    float skip[kChannels] = {};
    for (auto &layer : layers_) {
        layer.history.Fill(residual);

        float a[kChannels];
        for (int out = 0; out < kChannels; ++out) {
            a[out] = layer.bias[out];
            for (int tap = 0; tap < layer.kernel_size; ++tap)
                for (int in = 0; in < kChannels; ++in)
                    a[out] += layer.taps[tap * kWeightsPerTap + in * kChannels + out] * residual[in];
            a[out] = LeakyRelu(a[out]);
            skip[out] += a[out];
        }

        for (int out = 0; out < kChannels; ++out)
            for (int in = 0; in < kChannels; ++in)
                residual[out] += layer.residual[out * kChannels + in] * a[in];
    }

    head_history_.Fill(skip);
}

// Here and below, everything hot is held in local scalars, so stores never force weight
// or history reloads. Each output channel sums taps and inputs in upstream order.
// Processing two frames per iteration for more independent FMA chains was measured ~13%
// slower per tap on the Seed. Fusing ProcessLayer's output stage into the last call was
// also measured slower (~1.8% per block): kernel-6 layers end on a two-tap pass, whose
// 18 tap weights plus the output stage's constants and running sums exceed the 32 FPU
// registers, and the per-frame spills cost more than the saved reload.
template <int kTaps, bool kFromBias> static void AccumulateTaps(float *activation, const float *bias, const float *weights, const float *history, int history_stride, int frame_count) {
    float w[kTaps * kWeightsPerTap];
    for (int i = 0; i < kTaps * kWeightsPerTap; ++i)
        w[i] = weights[i];
    const float b0 = bias[0], b1 = bias[1], b2 = bias[2];

    for (int t = 0; t < frame_count; ++t, activation += kChannels, history += kChannels) {
        float a0 = kFromBias ? b0 : activation[0];
        float a1 = kFromBias ? b1 : activation[1];
        float a2 = kFromBias ? b2 : activation[2];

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
    const float c0 = layer.conditioning[0], c1 = layer.conditioning[1], c2 = layer.conditioning[2];
    float r[kWeightsPerTap];
    for (int i = 0; i < kWeightsPerTap; ++i)
        r[i] = layer.residual[i];

    for (int t = 0; t < frame_count; ++t, activation += kChannels, skip += kChannels) {
        const float x = conditioning[t];
        float a0 = activation[0] + c0 * x;
        float a1 = activation[1] + c1 * x;
        float a2 = activation[2] + c2 * x;

        a0 = LeakyRelu(a0);
        a1 = LeakyRelu(a1);
        a2 = LeakyRelu(a2);

        // All three sums come before the stores, which the compiler must assume
        // could change what they read, so it can interleave the sums. With the
        // skip sum first instead, GCC adds three register moves per frame.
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

        skip[0] += a0;
        skip[1] += a1;
        skip[2] += a2;
    }
}

void A2Lite::ProcessLayer(Layer &layer, const float *conditioning, float *skip, float *next_input, int frame_count) {
    const int start = layer.history.Commit(frame_count);

    float *activation = activation_.data();
    const int history_stride = layer.dilation * kChannels;
    const auto window = [&](int tap) { return layer.history.Window(start, (layer.kernel_size - 1 - tap) * layer.dilation); };
    AccumulateTaps<2, true>(activation, layer.bias, layer.taps, window(0), history_stride, frame_count);

    int tap = 2;
    for (; tap + 2 <= layer.kernel_size; tap += 2)
        AccumulateTaps<2, false>(activation, layer.bias, layer.taps + tap * kWeightsPerTap, window(tap), history_stride, frame_count);
    if (tap < layer.kernel_size)
        AccumulateTaps<1, false>(activation, layer.bias, layer.taps + tap * kWeightsPerTap, window(tap), history_stride, frame_count);

    const float *layer_input = layer.history.Window(start, 0);
    if (next_input)
        FinishLayer<false>(layer, activation, conditioning, layer_input, skip, next_input, frame_count);
    else
        FinishLayer<true>(layer, activation, conditioning, layer_input, skip, next_input, frame_count);
}

// Upstream's summing order makes each output one long chain of dependent multiply-adds, so running
// several side by side gives the FPU independent work while it waits on each chain.
template <int kFrames> static inline void AccumulateHeadFrames(float *output, const float *w, const float *history) {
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
    const int start = head_history_.Commit(frame_count);

    const float bias = head_bias_;
    for (int t = 0; t < frame_count; ++t)
        output[t] = bias;

    for (int tap = 0; tap < kHeadTaps; tap += kHeadTapsPerPass) {
        float w[kHeadTapsPerPass * kChannels];
        for (int i = 0; i < kHeadTapsPerPass * kChannels; ++i)
            w[i] = head_taps_[tap * kChannels + i];
        const float *history = head_history_.Window(start, kHeadTaps - 1 - tap);

        int t = 0;
        for (; t + kHeadFramesPerStep <= frame_count; t += kHeadFramesPerStep)
            AccumulateHeadFrames<kHeadFramesPerStep>(output + t, w, history + t * kChannels);
        for (; t < frame_count; ++t)
            AccumulateHeadFrames<1>(output + t, w, history + t * kChannels);
    }

    const float scale = head_scale_;
    for (int t = 0; t < frame_count; ++t)
        output[t] *= scale;
}

void A2Lite::Process(const float *input, float *output, int frame_count) noexcept {
    A2_PROFILE_START;
    const float *x = input;

    float *first_input = layers_[0].history.NextBlock();
    for (int t = 0; t < frame_count; ++t)
        for (int channel = 0; channel < kChannels; ++channel)
            first_input[t * kChannels + channel] = input_projection_[channel] * x[t];

    float *skip = head_history_.NextBlock();
    for (int i = 0; i < frame_count * kChannels; ++i)
        skip[i] = 0.0f;
    A2_PROFILE_LAP(profile::input_cycles);

    constexpr std::size_t kLast = kLayers - 1;
    for (std::size_t i = 0; i < kLast; ++i) {
        ProcessLayer(layers_[i], x, skip, layers_[i + 1].history.NextBlock(), frame_count);
        A2_PROFILE_LAP(profile::layer_cycles[i]);
    }
    ProcessLayer(layers_[kLast], x, skip, nullptr, frame_count);
    A2_PROFILE_LAP(profile::layer_cycles[kLast]);

    ProcessHead(output, frame_count);
    A2_PROFILE_LAP(profile::head_cycles);
}
