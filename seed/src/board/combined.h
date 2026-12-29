#pragma once

#include "daisy_seed.h"

// The combined audio and power board (amp-hardware's combined-board). It keeps the rev 2 audio
// board's pins and scaling (rev2.h) and adds these.
namespace combined {
// Pins 12 and 13: the headphone amp's I2C bus, pulled up by R310 and R311.
constexpr daisy::Pin kHeadphoneScl = daisy::seed::D11;
constexpr daisy::Pin kHeadphoneSda = daisy::seed::D12;

// Pin 26: SPK_OFF. High shuts the speaker amp down; R215 holds it low through reset.
constexpr daisy::Pin kSpeakerOff = daisy::seed::D19;

// Pin 27: HP_SD. High wakes the headphone amp; R319 holds it low through reset.
constexpr daisy::Pin kHeadphoneEnable = daisy::seed::D20;

// Pin 32: AMP_FAULT_N. Low is a speaker amp fault. Only ever an input, with no pull: R206 and R207
// set its high level.
constexpr daisy::Pin kSpeakerFault = daisy::seed::D25;
}
