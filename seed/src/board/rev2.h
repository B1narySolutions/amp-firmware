#pragma once

#include "daisy_seed.h"

// The rev 2 audio board (amp-hardware's legacy/audio-board/rev2).
// Pin numbers are the module's, as on the schematic.
namespace rev2 {
// Pins 14 and 15: USART1 to the display's terminals on J3. R24 pulls RX low
// while no display drives it, so RX must not have a pull-up.
constexpr daisy::Pin kDisplayTx = daisy::seed::D13;
constexpr daisy::Pin kDisplayRx = daisy::seed::D14;

// Pin 22: 5V_SENSE, +5V halved by R18/R19 (a 50k source).
constexpr daisy::Pin kSupplySense = daisy::seed::A0;
constexpr float kSupplyPerSense = 2.0f;

// Pin 23: HP_DETECT. Needs the pin's pull-up; low means headphones are in.
constexpr daisy::Pin kHeadphoneDetect = daisy::seed::D16;

// Pin 25: BATT_SENSE. The power board's R2/R3 and then R13/R22 leave VBAT / 11 (a 5k source with
// C17's 100 nF).
constexpr daisy::Pin kBatterySense = daisy::seed::A3;
constexpr float kBatteryPerSense = 11.0f;

// Pin 28: SPK_EN. High unmutes the speaker amp; R17 holds it low through reset.
constexpr daisy::Pin kSpeakerEnable = daisy::seed::D21;

// The ADC's reference, 3V3_A.
constexpr float kAdcReferenceVolts = 3.3f;
}
