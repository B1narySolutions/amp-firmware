#pragma once

#include "daisy_seed.h"

// The USB serial port's output. libDaisy's own logger waits with no time limit once a PC has read
// from the port and then stops, which would stop the main loop. This one drops what isn't being
// read. Call everything from the main loop.
namespace usb_log {
void Init(daisy::DaisySeed &seed);

// Adds the line ending.
__attribute__((format(printf, 1, 2))) void PrintLine(const char *format, ...);

// Sends what the port couldn't take before. Call on every pass.
void Poll();
}
