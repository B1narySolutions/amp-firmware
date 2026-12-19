#pragma once

#include "daisy_seed.h"
#include "effects.h"
#include <atomic>
#include <cstdint>

// USB serial bench console: single-key commands for amp selection, cabinet EQ,
// volume, bench-test effects, and rebooting into the Daisy or STM32 bootloader.
namespace usb_console {
// What the console's keys act on. All callbacks are invoked from Poll (main loop).
struct Handlers {
    // Gets 0 for bypass, or an AmpId's value.
    void (*select_amp)(uint32_t command);
    void (*toggle_cabinet)();
    // Called before rebooting into a bootloader so audio fades out safely.
    void (*pause_processing)();
    std::atomic<float> *master_target;
    fx::Rig *rig;
};

// Main loop. Registers the USB receive interrupt callback.
void Init(daisy::DaisySeed &seed, const Handlers &handlers);
// Main loop. Applies any pending USB key commands.
void Poll();
// Main loop. Prints the key-bindings banner.
void PrintHeader();
} // namespace usb_console
