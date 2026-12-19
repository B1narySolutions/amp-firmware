#pragma once

#include "daisy_seed.h"
#include "effects.h"
#include <atomic>
#include <cstdint>

// Call everything from the main loop, where the handlers run too.
namespace usb_console {
struct Handlers {
    // Gets 0 for bypass, or an AmpId's value.
    void (*select_amp)(uint32_t command);
    void (*toggle_cabinet)();
    void (*pause_processing)();
    std::atomic<float> *master_target;
    fx::Rig *rig;
};

void Init(daisy::DaisySeed &seed, const Handlers &handlers);

void Poll();

void PrintHeader();
}
