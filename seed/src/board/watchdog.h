#pragma once

#include "stm32h7xx_hal.h"
#include <cstdint>

// The STM32's independent watchdog, the rev 2 board's output mute: a hung
// Daisy can loop its last audio buffer at full level, so the watchdog resets
// it, which stops the codec's clocks and lets R17 mute the speaker. Feed it
// only from the audio callback. Once started, only a reset stops it.
namespace watchdog {
// The LSI clock is about 32 kHz; divided by 4, 80 counts are 10 ms.
constexpr uint32_t kReload = 80 - 1;

// Key register values (STM32H750 reference manual, IWDG_KR).
constexpr uint32_t kKeyStart = 0xCCCC;
constexpr uint32_t kKeyUnlock = 0x5555;
constexpr uint32_t kKeyFeed = 0xAAAA;

inline void Feed() { IWDG1->KR = kKeyFeed; }

// Starts it with a 10 ms timeout. Nothing may call Feed until this returns:
// a feed relocks the registers between the unlock and the writes.
inline void Start() {
    // Starting it also starts the LSI clock; the reset timeout is 512 ms.
    IWDG1->KR = kKeyStart;

    // Set divide by 4 and the 10 ms reload, and wait for both to arrive in
    // the watchdog's clock domain (about 0.2 ms).
    IWDG1->KR = kKeyUnlock;
    IWDG1->PR = 0;
    IWDG1->RLR = kReload;
    const uint32_t start_ms = HAL_GetTick();
    while ((IWDG1->SR & (IWDG_SR_PVU | IWDG_SR_RVU)) && HAL_GetTick() - start_ms < 20) {
    }
    Feed();
}
} // namespace watchdog
