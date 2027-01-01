#include "usb_log.h"
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace usb_log {
static daisy::UsbHandle *usb = nullptr;

// Fits the longest burst, the PROFILE=1 table with a status report.
static constexpr size_t kBufferSize = 2560;
// The port reads a buffer in place until it has sent it, and refuses another until then. So the one
// it last accepted stays untouched, and the other collects lines.
static char buffers[2][kBufferSize];
static int filling = 0;
static size_t filled = 0;

static bool Append(const char *format, va_list arguments) {
    const size_t room = kBufferSize - filled;
    const int length = vsnprintf(buffers[filling] + filled, room, format, arguments);
    if (length < 0 || static_cast<size_t>(length) + 2 > room)
        return false;
    filled += static_cast<size_t>(length);
    buffers[filling][filled++] = '\r';
    buffers[filling][filled++] = '\n';
    return true;
}

void Init(daisy::DaisySeed &seed) {
    usb = &seed.usb_handle;
    usb->Init(daisy::UsbHandle::FS_INTERNAL);
}

void PrintLine(const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    va_list retry;
    va_copy(retry, arguments);
    // When nothing is being read, the newest lines are the ones to keep.
    if (!Append(format, arguments)) {
        filled = 0;
        Append(format, retry);
    }
    va_end(retry);
    va_end(arguments);
    Poll();
}

void Poll() {
    if (filled == 0)
        return;
    if (usb->TransmitInternal(reinterpret_cast<uint8_t *>(buffers[filling]), filled) != daisy::UsbHandle::Result::OK)
        return;
    filling = 1 - filling;
    filled = 0;
}
}
