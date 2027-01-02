#include "hwtest/usb_port.h"
#include "usbd_cdc.h"
#include <algorithm>
#include <array>
#include <cstdarg>
#include <cstdint>
#include <cstdio>

extern "C" USBD_HandleTypeDef hUsbDeviceFS;

namespace usb_port {
static constexpr uint32_t kTimeoutMs = 1000;
// Not a multiple of the 64-byte packet size, so every
// full chunk ends in a short packet the host sees.
static constexpr size_t kChunkBytes = 4000;
static_assert(kChunkBytes % 64 != 0);

static daisy::UsbHandle *usb = nullptr;

static bool WaitUntilSent() {
    const uint32_t start_ms = daisy::System::GetNow();
    while (true) {
        const auto *cdc = static_cast<const USBD_CDC_HandleTypeDef *>(hUsbDeviceFS.pClassData);
        if (cdc == nullptr)
            return false;
        if (cdc->TxState == 0)
            return true;
        if (daisy::System::GetNow() - start_ms > kTimeoutMs)
            return false;
    }
}

void Init(daisy::UsbHandle &handle, daisy::UsbHandle::ReceiveCallback on_receive) {
    usb = &handle;
    usb->Init(daisy::UsbHandle::FS_INTERNAL);
    usb->SetReceiveCallback(on_receive, daisy::UsbHandle::FS_INTERNAL);
}

bool Send(std::span<const std::byte> data) {
    while (!data.empty()) {
        const auto chunk = data.first(std::min(data.size(), kChunkBytes));
        if (!WaitUntilSent())
            return false;
        // libDaisy takes a mutable pointer but only reads from it.
        auto *bytes = const_cast<uint8_t *>(reinterpret_cast<const uint8_t *>(chunk.data()));
        if (usb->TransmitInternal(bytes, chunk.size()) != daisy::UsbHandle::Result::OK)
            return false;
        data = data.subspan(chunk.size());
    }
    return WaitUntilSent();
}

void PrintLine(const char *format, ...) {
    static std::array<char, 192> line;
    va_list arguments;
    va_start(arguments, format);
    const int length = vsnprintf(line.data(), line.size(), format, arguments);
    va_end(arguments);
    if (length < 0)
        return;
    // The line ending takes the terminator's place.
    const size_t end = std::min(static_cast<size_t>(length), line.size() - 1);
    line[end] = '\n';
    Send(std::as_bytes(std::span(line).first(end + 1)));
}
}
