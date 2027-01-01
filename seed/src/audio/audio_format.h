#pragma once

#include <cstddef>
#include <cstdint>

// The amps are 48 kHz captures and the tuner's filters were
// designed offline for this rate, so it can't simply be changed.
namespace audio_format {
constexpr double kSampleRate = 48000.0;
constexpr std::size_t kBlockSize = 48;
constexpr uint32_t kBlockBudgetUs = static_cast<uint32_t>(kBlockSize * 1000000.0 / kSampleRate);
}
