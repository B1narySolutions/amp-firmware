#pragma once

#include "models/amp_model.h"
#include <memory>

// Values match the USB amp-selection commands. models/amps.json lists the
// models in this order; the build fails if they disagree.
enum class AmpId { Fender = 1, Vox = 2, Marshall = 3, Princeton = 4, Randall = 5 };
inline constexpr int kAmpCount = 5;

const char *AmpName(AmpId id);
// The capture already includes a mic'd speaker, so the cabinet EQ must not be applied on top.
bool AmpIncludesCabinet(AmpId id);
// Linear gains from the trims in models/amps.json.
float AmpInputGain(AmpId id);
float AmpOutputGain(AmpId id);
// Returns nullptr for an unknown amp. Call only while NamAudio::Process isn't running.
std::unique_ptr<AmpModel> CreateAmpModel(AmpId id);
