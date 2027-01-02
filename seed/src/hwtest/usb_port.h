#pragma once

#include "daisy_seed.h"
#include <cstddef>
#include <span>

// The USB serial port, without libDaisy's logger, whose buffering could reorder text and binary
// data. Call everything from the main loop. Sending waits for the host, and gives up once it
// has read nothing for 1 s.
namespace usb_port {
void Init(daisy::UsbHandle &usb, daisy::UsbHandle::ReceiveCallback on_receive);

bool Send(std::span<const std::byte> data);

// Adds the line ending. Integers only: nano.specs has no float printf.
__attribute__((format(printf, 1, 2))) void PrintLine(const char *format, ...);
}
