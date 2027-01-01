#pragma once

#include <cstddef>
#include <cstdint>

// The part of libDaisy that the main loop and what it calls use, for control_loop_test.cpp.
namespace daisy {
struct System {
    enum class BootloaderMode { STM, DAISY_INFINITE_TIMEOUT };
    static uint32_t GetNow();
    static void Delay(uint32_t ms);
    static void ResetToBootloader(BootloaderMode) {}
};

struct Random {
    static void Init() {}
    static uint32_t GetValue();
};

struct UsbHandle {
    enum class Result { OK, ERR };
    enum UsbPeriph { FS_INTERNAL };
    using ReceiveCallback = void (*)(uint8_t *data, uint32_t *size);
    void Init(UsbPeriph) {}
    void SetReceiveCallback(ReceiveCallback callback, UsbPeriph);
    // Like CDC_Transmit_FS: keeps the pointer, and refuses while the host hasn't read the last one.
    Result TransmitInternal(uint8_t *data, size_t size);
};

struct DaisySeed {
    UsbHandle usb_handle;
    void Init(bool) {}
    void SetLed(bool) {}
    void DelayMs(uint32_t ms) { System::Delay(ms); }
};
}
