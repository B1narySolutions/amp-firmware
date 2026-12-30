#pragma once

#include "daisy_seed.h"
#include "effects.h"
#include <cstdint>

// Call everything from the main loop, where the handlers run too.
namespace usb_console {
struct Handlers {
    // Gets 0 for bypass, or an AmpId's value.
    void (*select_amp)(uint32_t command);
    void (*toggle_cabinet)();
    void (*pause_processing)();
    void (*reset_speaker)();
    // A linear gain in [0, 1].
    float (*master_gain)();
    void (*set_master_gain)(float gain);
    fx::Rig *rig;
};

void Init(daisy::DaisySeed &seed, const Handlers &handlers);

void Poll();

void PrintHeader();
}
