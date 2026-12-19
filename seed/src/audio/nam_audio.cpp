#include "audio/nam_audio.h"
#include "models/a2_lite.h"
#include <algorithm>
#include <cmath>

namespace {
float ApplyOutputGainAndClamp(float sample) {
    if (!std::isfinite(sample))
        return 0.0f;
    return std::max(-1.0f, std::min(1.0f, sample * NamAudio::kOutputGain));
}
}

bool NamAudio::LoadAmpModel(AmpId amp) {
    ready_ = false;

    cabinet_.Reset();
    cabinet_enabled_ = !AmpIncludesCabinet(amp);

    input_gain_ = AmpInputGain(amp);
    output_gain_ = AmpOutputGain(amp);

    // Free the old model first; the heap can't hold two.
    processor_.ClearModel();

    try {
        ready_ = processor_.SetModel(CreateAmpModel(amp), kSampleRate, kBlockSize);
    } catch (...) {
        // On the board, running out of heap aborts in operator new instead (diagnostics.cpp).
    }
    return ready_;
}

bool NamAudio::LoadUploadedModel(const float *weights) {
    ready_ = false;

    cabinet_.Reset();
    cabinet_enabled_ = true;
    input_gain_ = 1.0f;
    output_gain_ = 1.0f;
    processor_.ClearModel();
    try {
        // check-patterns: allow heap: models are built on the load path, while Process isn't running.
        ready_ = processor_.SetModel(std::make_unique<A2Lite>(weights), kSampleRate, kBlockSize);
    } catch (...) {
    }
    return ready_;
}

void NamAudio::SetCabinet(bool enabled) {
    cabinet_enabled_ = enabled;
    cabinet_.Reset();
}

void NamAudio::Process(const float *input_left, float *output_left, float *output_right, std::size_t frame_count, bool bypass_model) noexcept {
    const bool processed = !bypass_model && ProcessModel(input_left, frame_count);
    const float *source = processed ? output_.data() : input_left;

    if (processed && cabinet_enabled_)
        cabinet_.Process(output_.data(), frame_count);

    // NaN or infinity would stick in the tone filter's memory.
    for (std::size_t i = 0; i < frame_count; ++i)
        output_left[i] = std::isfinite(source[i]) ? source[i] : 0.0f;

    controls_.Process(output_left, frame_count);

    for (std::size_t i = 0; i < frame_count; ++i) {
        const float sample = ApplyOutputGainAndClamp(output_left[i]);
        output_left[i] = sample;
        output_right[i] = sample;
    }
}

bool NamAudio::ProcessModel(const float *input, std::size_t frame_count) noexcept {
    if (!ready_ || frame_count > kBlockSize)
        return false;

    for (std::size_t i = 0; i < frame_count; ++i)
        input_[i] = std::isfinite(input[i]) ? input[i] * input_gain_ : 0.0f;

    if (!processor_.Process(input_.data(), output_.data(), frame_count))
        return false;

    for (std::size_t i = 0; i < frame_count; ++i)
        output_[i] *= output_gain_;
    return true;
}
