#pragma once

#include <cstddef>

// The amps are 48 kHz captures and the tuner's filters were
// designed offline for this rate, so it can't simply be changed.
namespace audio_format {
constexpr double kSampleRate = 48000.0;
constexpr std::size_t kBlockSize = 48;
}
