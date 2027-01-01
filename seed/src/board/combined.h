#pragma once

#include "daisy_seed.h"

// The combined audio and power board (amp-hardware's combined-board). It keeps the rev 2 audio
// board's display, 5V_SENSE and BATT_SENSE pins and scaling (rev2.h). These are its own.
namespace combined {
// Pins 12 and 13: the headphone amp's I2C bus, pulled up by R310 and R311.
constexpr daisy::Pin kHeadphoneScl = daisy::seed::D11;
constexpr daisy::Pin kHeadphoneSda = daisy::seed::D12;

// Pin 23: HP_DETECT. High means headphones are in. R316 and R317 set its levels, so no pull.
constexpr daisy::Pin kHeadphoneDetect = daisy::seed::D16;

// Pin 26: AMP_READY. Low shuts the speaker amp down. The 5 V converter pulls it low too, so only
// ever an open drain; R204 pulls it up.
constexpr daisy::Pin kAmpReady = daisy::seed::D19;

// Pin 27: HP_SD. High wakes the headphone amp; R319 holds it low through reset.
constexpr daisy::Pin kHeadphoneEnable = daisy::seed::D20;

// Pin 28: SPK_MUTE. High mutes the speaker amp; R208 holds it high through reset.
constexpr daisy::Pin kSpeakerMute = daisy::seed::D21;

// Pin 32: AMP_FAULT_N. Low is a speaker amp fault. An open drain that needs the pin's pull-up.
constexpr daisy::Pin kSpeakerFault = daisy::seed::D25;
}
