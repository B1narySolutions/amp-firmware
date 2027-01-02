#include "usb_console.h"
#include "audio/audio_format.h"
#include "board/board_io.h"
#include "seed_link_proto.h"
#include "usb_log.h"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <iterator>

namespace usb_console {
static Handlers handlers{};

static std::atomic<int32_t> amp_command{-1};
static std::atomic<bool> cabinet_toggle_requested{false};
static std::atomic<bool> bootloader_requested{false};
static std::atomic<bool> speaker_reset_requested{false};
static std::atomic<bool> stm_dfu_requested{false};
// A signed count of 3 dB steps.
static std::atomic<int32_t> volume_steps{0};
static std::atomic<char> fx_key{0};
static_assert(ATOMIC_INT_LOCK_FREE == 2, "USB command atomics must be lock-free");

// 3 dB, 10^(3/20).
static constexpr float kVolumeStep = 1.412538f;

struct FxKey {
    char key;
    uint8_t fx, model;
    int16_t knobs[fx::kMaxKnobs];
    const char *name;
};
// The settings are the touchscreen's defaults (tests/test_shared_lists.py).
// clang-format off
static constexpr FxKey kFxKeys[] = {
    {'G', SLP_FX_GATE, 0, {35, 20, 40, 70}, "gate"},
    {'K', SLP_FX_COMP, 0, {45, 55, 25, 50, 50}, "compressor"},
    {'O', SLP_FX_DRIVE, 0, {45, 60, 60}, "drive (Tube Screamer)"},
    {'M', SLP_FX_DRIVE, 1, {75, 45, 50}, "drive (Big Muff)"},
    {'H', SLP_FX_CHORUS, 2, {55, 70, 50}, "chorus (Ensemble)"},
    {'D', SLP_FX_DELAY, 0, {45, 38, 60, 35}, "delay (Digital)"},
    {'R', SLP_FX_REVERB, 0, {65, 25, 55, 35}, "reverb (Hall)"},
    {'S', SLP_FX_REVERB, 3, {35, 5, 45, 30}, "reverb (Spring)"},
};
// clang-format on

static const FxKey *FindFxKey(char key) {
    const auto *found = std::find_if(std::begin(kFxKeys), std::end(kFxKeys), [key](const FxKey &k) { return k.key == key; });
    return found != std::end(kFxKeys) ? found : nullptr;
}

// USB interrupt: record a command only. Never allocate or construct a model here.
static void OnKey(uint8_t key) {
    switch (key) {
    case '0':
    case '1':
    case '2':
    case '3':
    case '4':
    case '5':
        amp_command.store(key - '0', std::memory_order_relaxed);
        break;
    case 'C':
    case 'c':
        cabinet_toggle_requested.store(true, std::memory_order_relaxed);
        break;
    case 'F':
    case 'f':
        speaker_reset_requested.store(true, std::memory_order_relaxed);
        break;
    case 'U':
        stm_dfu_requested.store(true, std::memory_order_relaxed);
        [[fallthrough]];
    case 'B':
        bootloader_requested.store(true, std::memory_order_relaxed);
        break;
    case '+':
    case '=':
        volume_steps.fetch_add(1, std::memory_order_relaxed);
        break;
    case '-':
        volume_steps.fetch_sub(1, std::memory_order_relaxed);
        break;
    default:
        if (const char upper = static_cast<char>(key & ~0x20); FindFxKey(upper))
            fx_key.store(upper, std::memory_order_relaxed);
    }
}

static void OnUsbReceive(uint8_t *data, uint32_t *byte_count) { std::for_each(data, data + *byte_count, OnKey); }

// scripts/flash_boot.sh sends 'B' and 'U', so make upload works without the BOOT and RESET buttons.
static void EnterBootloaderIfRequested() {
    if (!bootloader_requested.load(std::memory_order_relaxed))
        return;

    // The callback must go on feeding the watchdog, or it would reset back into
    // this firmware first.
    handlers.pause_processing();
    const bool stm_dfu = stm_dfu_requested.load(std::memory_order_relaxed);
    usb_log::PrintLine(">>> rebooting into the %s", stm_dfu ? "STM32 DFU" : "Daisy bootloader");
    daisy::System::Delay(50); // Let the USB transfer finish before the reset.
    daisy::System::ResetToBootloader(stm_dfu ? daisy::System::BootloaderMode::STM : daisy::System::BootloaderMode::DAISY_INFINITE_TIMEOUT);
}

// A connected touchscreen sets the volume again every 5 s.
static void ApplyVolumeKeys() {
    const int32_t steps = volume_steps.exchange(0, std::memory_order_relaxed);
    if (steps == 0)
        return;

    float gain = handlers.master_gain();
    for (int32_t i = 0; i < std::abs(steps); ++i)
        gain = steps > 0 ? gain * kVolumeStep : gain / kVolumeStep;
    // A muted touchscreen stays muted.
    if (gain > 0.0f)
        gain = std::clamp(gain, 0.001f, 1.0f);
    handlers.set_master_gain(gain);
    usb_log::PrintLine(">>> volume %lu%%", static_cast<unsigned long>(gain * 100.0f + 0.5f));
}

static void ApplyFxKey() {
    const FxKey *key = FindFxKey(fx_key.exchange(0, std::memory_order_relaxed));
    if (!key)
        return;

    fx::Rig &rig = *handlers.rig;
    const bool running = rig.On(key->fx) && rig.Model(key->fx) == key->model;
    rig.SetFx(key->fx, !running, key->model);
    for (int i = 0; i < fx::kMaxKnobs; ++i)
        rig.SetParam(static_cast<uint16_t>(key->fx << 8 | i), key->knobs[i]);
    usb_log::PrintLine(">>> effect: %s %s", key->name, running ? "off" : "on");
}

void Init(daisy::DaisySeed &seed, const Handlers &h) {
    handlers = h;
    seed.usb_handle.SetReceiveCallback(OnUsbReceive, daisy::UsbHandle::FS_INTERNAL);
}

void Poll() {
    EnterBootloaderIfRequested();

    const int32_t amp = amp_command.exchange(-1, std::memory_order_relaxed);
    if (amp >= 0)
        handlers.select_amp(static_cast<uint32_t>(amp));

    // A toggle rather than a target state, because each amp load resets the
    // cabinet to that amp's default.
    if (cabinet_toggle_requested.exchange(false, std::memory_order_relaxed))
        handlers.toggle_cabinet();

    if (speaker_reset_requested.exchange(false, std::memory_order_relaxed))
        handlers.reset_speaker();

    ApplyVolumeKeys();
    ApplyFxKey();
}

void PrintHeader() {
    usb_log::PrintLine("--- NAM A2-Lite | %s board | %lu-sample blocks @ 48 kHz | budget %lu us/block", board_io::kBoardName, static_cast<unsigned long>(audio_format::kBlockSize), static_cast<unsigned long>(audio_format::kBlockBudgetUs));
    usb_log::PrintLine("--- amps: 0=bypass 1=Twin65 2=AC30 3=JCM800 4=Princeton 5=Randall | C=cabinet EQ | + and - = volume");
    usb_log::PrintLine("--- effects: G=gate K=compressor O=Tube Screamer M=Big Muff H=chorus D=delay R=hall reverb S=spring reverb");
    usb_log::PrintLine("--- F=turn the speaker back on after a fault | update: B=Daisy bootloader U=STM32 DFU");
}
}
