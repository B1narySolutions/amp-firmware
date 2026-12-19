#include "usb_console.h"
#include "audio/nam_audio.h"
#include "diagnostics.h"
#include "seed_link_proto.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace usb_console {
static Handlers handlers{};

static std::atomic<int32_t> amp_command{-1};
static std::atomic<bool> cabinet_toggle_requested{false};
static std::atomic<bool> bootloader_requested{false};
static std::atomic<bool> stm_dfu_requested{false}; // 'U': reboot into the STM32's DFU
// '+' and '-' presses waiting, as a signed count of 3 dB steps.
static std::atomic<int32_t> volume_steps{0};
static std::atomic<char> fx_key{0}; // console key for the effects, from the USB interrupt
static_assert(ATOMIC_INT_LOCK_FREE == 2, "USB command atomics must be lock-free");

// USB interrupt: record a command only. Never allocate or construct a model here.
static void OnUsbReceive(uint8_t *data, uint32_t *byte_count) {
    for (uint32_t i = 0; i < *byte_count; ++i) {
        if (data[i] >= '0' && data[i] <= '5')
            amp_command.store(data[i] - '0', std::memory_order_relaxed);
        else if (data[i] == 'C' || data[i] == 'c')
            cabinet_toggle_requested.store(true, std::memory_order_relaxed);
        else if (data[i] == 'B')
            bootloader_requested.store(true, std::memory_order_relaxed);
        else if (data[i] == 'U') {
            stm_dfu_requested.store(true, std::memory_order_relaxed);
            bootloader_requested.store(true, std::memory_order_relaxed);
        } else if (data[i] == '+' || data[i] == '=')
            volume_steps.fetch_add(1, std::memory_order_relaxed);
        else if (data[i] == '-')
            volume_steps.fetch_sub(1, std::memory_order_relaxed);
        else if (data[i] && strchr("DRSGKOMHdrsgkomh", data[i]))
            fx_key.store(static_cast<char>(data[i] & ~0x20), std::memory_order_relaxed);
    }
}

// Sent by scripts/flash_boot.sh so make upload works without the BOOT and
// RESET buttons. Resets into the Daisy bootloader, which waits for a new app,
// or with 'U' into the STM32 ROM DFU bootloader, which can replace the Daisy
// one; does not return.
static void EnterBootloaderIfRequested() {
    if (!bootloader_requested.load(std::memory_order_relaxed))
        return;

    // The callback must go on feeding the watchdog, or it would reset back into
    // this firmware first.
    handlers.pause_processing();
    const bool stm_dfu = stm_dfu_requested.load(std::memory_order_relaxed);
    daisy::DaisySeed::PrintLine(">>> rebooting into the %s", stm_dfu ? "STM32 DFU" : "Daisy bootloader");
    daisy::System::Delay(50); // Let the USB transfer finish before the reset.
    daisy::System::ResetToBootloader(stm_dfu ? daisy::System::BootloaderMode::STM : daisy::System::BootloaderMode::DAISY_INFINITE_TIMEOUT);
}

// Turns the volume for the '+' and '-' keys, 3 dB a press and never above full.
// A connected touchscreen sets it again every 5 s.
static void ApplyVolumeKeys() {
    const int32_t steps = volume_steps.exchange(0, std::memory_order_relaxed);
    if (steps == 0)
        return;

    // 10^(3/20), once per press. A muted touchscreen stays muted.
    float gain = handlers.master_target->load(std::memory_order_relaxed);
    for (int32_t i = 0; i < std::abs(steps); ++i)
        gain = steps > 0 ? gain * 1.412538f : gain / 1.412538f;
    if (gain > 0.0f)
        gain = std::clamp(gain, 0.001f, 1.0f);
    handlers.master_target->store(gain, std::memory_order_relaxed);
    daisy::DaisySeed::PrintLine(">>> volume %lu%%", static_cast<unsigned long>(gain * 100.0f + 0.5f));
}

// Console keys, for bench tests without the touchscreen: each toggles one effect at the
// touchscreen's default settings for that model (tests/test_shared_lists.py).
static void ApplyFxKey() {
    const char key = fx_key.exchange(0, std::memory_order_relaxed);
    if (key == 0)
        return;

    struct Key {
        char key;
        uint8_t fx, model;
        int16_t knobs[fx::kMaxKnobs];
        const char *name;
    };
    static const Key kKeys[] = {
        {'G', SLP_FX_GATE, 0, {35, 20, 40, 70}, "gate"}, {'K', SLP_FX_COMP, 0, {45, 55, 25, 50, 50}, "compressor"}, {'O', SLP_FX_DRIVE, 0, {45, 60, 60}, "drive (Tube Screamer)"}, {'M', SLP_FX_DRIVE, 1, {75, 45, 50}, "drive (Big Muff)"}, {'H', SLP_FX_CHORUS, 2, {55, 70, 50}, "chorus (Ensemble)"}, {'D', SLP_FX_DELAY, 0, {45, 38, 60, 35}, "delay (Digital)"}, {'R', SLP_FX_REVERB, 0, {65, 25, 55, 35}, "reverb (Hall)"}, {'S', SLP_FX_REVERB, 3, {35, 5, 45, 30}, "reverb (Spring)"},
    };
    for (const Key &k : kKeys) {
        if (k.key != key)
            continue;
        const bool on = !(handlers.rig->On(k.fx) && handlers.rig->Model(k.fx) == k.model);
        handlers.rig->SetFx(k.fx, on, k.model);
        for (int i = 0; i < fx::kMaxKnobs; ++i)
            handlers.rig->SetParam(static_cast<uint16_t>(k.fx << 8 | i), k.knobs[i]);
        daisy::DaisySeed::PrintLine(">>> effect: %s %s", k.name, on ? "on" : "off");
    }
}

void Init(daisy::DaisySeed &seed, const Handlers &h) {
    handlers = h;
    seed.usb_handle.SetReceiveCallback(OnUsbReceive, daisy::UsbHandle::FS_INTERNAL);
}

void Poll() {
    EnterBootloaderIfRequested();

    const int32_t cmd = amp_command.exchange(-1, std::memory_order_relaxed);
    if (cmd >= 0)
        handlers.select_amp(static_cast<uint32_t>(cmd));

    // A toggle rather than a target state, because each amp load resets the
    // cabinet to that amp's default.
    if (cabinet_toggle_requested.exchange(false, std::memory_order_relaxed))
        handlers.toggle_cabinet();

    ApplyVolumeKeys();
    ApplyFxKey();
}

// Several lines, because libDaisy cuts a print off at 128 bytes.
void PrintHeader() {
    daisy::DaisySeed::PrintLine("--- NAM A2-Lite | %lu-sample blocks @ 48 kHz | budget %lu us/block", static_cast<unsigned long>(NamAudio::kBlockSize), static_cast<unsigned long>(diagnostics::kBlockBudgetUs));
    daisy::DaisySeed::PrintLine("--- amps: 0=bypass 1=Twin65 2=AC30 3=JCM800 4=Princeton 5=Randall | C=cabinet EQ | + and - = volume");
    daisy::DaisySeed::PrintLine("--- effects: G=gate K=compressor O=Tube Screamer M=Big Muff H=chorus D=delay R=hall reverb S=spring reverb");
    daisy::DaisySeed::PrintLine("--- update: B=Daisy bootloader U=STM32 DFU");
}
} // namespace usb_console
