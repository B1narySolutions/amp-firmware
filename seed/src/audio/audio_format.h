#pragma once

#include <cstddef>

// The firmware's one audio format. Everything under src/ that depends on the
// sample rate or block size takes it from here. The touchscreen's effects and
// tuner, which also build on their own, keep their own rate; main.cpp and
// link/touchscreen_link.cpp check that they agree.
//
// The rate can't simply be changed: the amps are 48 kHz captures
// (models/amp_models.cpp), and the tuner's filters were designed offline.
namespace audio_format {
constexpr double kSampleRate = 48000.0;
constexpr std::size_t kBlockSize = 48;
} // namespace audio_format
