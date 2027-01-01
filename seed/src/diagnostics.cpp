#include "diagnostics.h"
#include "audio/audio_format.h"
#include "models/a2_lite.h"
#include "usb_console.h"
#include "usb_log.h"
#include <atomic>
#include <cstdlib>
#include <new>

namespace {
std::atomic<uint32_t> audio_callbacks{0};
std::atomic<uint32_t> max_callback_us{0};
std::atomic<uint32_t> total_callback_us{0};
std::atomic<uint32_t> overruns{0};
static_assert(ATOMIC_INT_LOCK_FREE == 2, "Audio counters must be lock-free");

std::atomic<bool> in_audio_callback{false};
std::atomic<uint32_t> callback_allocations{0};

uint32_t last_report_ms = 0;
bool led_on = false;
uint32_t report_count = 0;
bool board_reported = false;
bool reported_supply = false;
bool reported_headphones = false;
bool reported_speaker_fault = false;
bool reported_headphone_failure = false;
TimingStatus timing{};

#ifdef A2_LITE_PROFILE
uint32_t profile_blocks = 0;
uint32_t input_mark = 0;
uint32_t layer_marks[a2_lite::kLayers] = {};
uint32_t head_mark = 0;

// cyc/MAC divides a layer's cycles by its dilated-tap multiply-adds (kernel * 9 per frame), so it
// is comparable across kernel sizes.
void ReportProfile() {
    const uint32_t blocks = profile_blocks;
    profile_blocks = 0;
    if (blocks == 0)
        return;

    const auto take = [blocks](volatile uint32_t &counter, uint32_t &mark) {
        const uint32_t now = counter;
        const uint32_t delta = now - mark;
        mark = now;
        return delta / blocks;
    };

    const uint32_t input = take(a2_lite::profile::input_cycles, input_mark);
    uint32_t total = input;
    usb_log::PrintLine("=== A2-Lite cycles/block over %lu blocks (budget %lu cycles) ===", static_cast<unsigned long>(blocks), static_cast<unsigned long>(daisy::System::GetSysClkFreq() / 1000000 * audio_format::kBlockBudgetUs));
    usb_log::PrintLine("  input     %6lu", static_cast<unsigned long>(input));

    for (int i = 0; i < a2_lite::kLayers; ++i) {
        const uint32_t cycles = take(a2_lite::profile::layer_cycles[i], layer_marks[i]);
        total += cycles;
        const uint32_t macs = static_cast<uint32_t>(a2_lite::kKernelSizes[i]) * a2_lite::kWeightsPerTap * audio_format::kBlockSize;
        const uint32_t cyc_per_mac_x100 = cycles * 100 / macs;
        usb_log::PrintLine("  L%02d k%2d d%3d %6lu  %lu.%02lu cyc/MAC", i, a2_lite::kKernelSizes[i], a2_lite::kDilations[i], static_cast<unsigned long>(cycles), static_cast<unsigned long>(cyc_per_mac_x100 / 100), static_cast<unsigned long>(cyc_per_mac_x100 % 100));
    }

    const uint32_t head = take(a2_lite::profile::head_cycles, head_mark);
    total += head;
    usb_log::PrintLine("  head      %6lu", static_cast<unsigned long>(head));
    usb_log::PrintLine("  total     %6lu", static_cast<unsigned long>(total));
}
#endif

void ReportAmps(const Status &status) {
    if (status.board.speaker_fault != reported_speaker_fault)
        usb_log::PrintLine(status.board.speaker_fault ? ">>> SPEAKER FAULT: the speaker amp shut itself off. Check the speaker wires, then F turns it back on" : ">>> speaker fault cleared");
    reported_speaker_fault = status.board.speaker_fault;

    if (status.board.headphone_amp_failed != reported_headphone_failure)
        usb_log::PrintLine(status.board.headphone_amp_failed ? "ERROR: the headphone amp doesn't answer on I2C, so the headphones are silent" : ">>> headphone amp answers again");
    reported_headphone_failure = status.board.headphone_amp_failed;
}

void ReportBoard(const Status &status) {
    const bool supply_changed = !board_reported || status.board.supply_good != reported_supply;
    const bool headphones_changed = status.board.headphones_in != reported_headphones;

    board_reported = true;
    reported_supply = status.board.supply_good;
    reported_headphones = status.board.headphones_in;

    const auto millivolts = static_cast<unsigned long>(status.board.supply_volts * 1000.0f + 0.5f);
    if (!status.board.supply_good) {
        usb_log::PrintLine(">>> +5V LOW (%lu mV): headphone and speaker outputs muted", millivolts);
        return;
    }

    if (supply_changed)
        usb_log::PrintLine(">>> +5V good (%lu mV)", millivolts);
    if (supply_changed || headphones_changed)
        usb_log::PrintLine(status.board.headphones_in ? ">>> headphones plugged in: speaker output muted" : ">>> no headphones plugged in: speaker output on");
}
}

// newlib-nano's libstdc++ is built without exceptions,
// so this aborts instead of throwing bad_alloc.
void *operator new(std::size_t size) {
    if (in_audio_callback.load(std::memory_order_relaxed))
        callback_allocations.fetch_add(1, std::memory_order_relaxed);
    void *p = std::malloc(size ? size : 1);
    if (!p)
        std::abort();
    return p;
}
void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }

namespace diagnostics {
void Init() {
#ifdef A2_LITE_PROFILE
    a2_lite::profile::EnableCycleCounter();
#endif
    last_report_ms = daisy::System::GetNow();
}

void EnterAudioCallback() noexcept { in_audio_callback.store(true, std::memory_order_relaxed); }

void LeaveAudioCallback(uint32_t elapsed_us) noexcept {
    in_audio_callback.store(false, std::memory_order_relaxed);

    uint32_t previous = max_callback_us.load(std::memory_order_relaxed);
    while (elapsed_us > previous && !max_callback_us.compare_exchange_weak(previous, elapsed_us, std::memory_order_relaxed)) {
    }

    total_callback_us.fetch_add(elapsed_us, std::memory_order_relaxed);
    if (elapsed_us >= audio_format::kBlockBudgetUs)
        overruns.fetch_add(1, std::memory_order_relaxed);
    audio_callbacks.fetch_add(1, std::memory_order_relaxed);
}

bool AudioCallbackRunning() { return audio_callbacks.load(std::memory_order_relaxed) != 0; }

TimingStatus Timing() { return timing; }

void ReportIfDue(daisy::DaisySeed &seed, const Status &status) {
    const uint32_t now_ms = daisy::System::GetNow();
    if (now_ms - last_report_ms < 1000)
        return;

    last_report_ms = now_ms;
    led_on = !led_on;
    seed.SetLed(led_on);
    if (report_count++ % 20 == 0) {
        usb_console::PrintHeader();
        usb_log::PrintLine("--- battery: %lu mV | speaker level: at most %lu%% of full scale", static_cast<unsigned long>(status.board.battery_volts * 1000.0f + 0.5f), static_cast<unsigned long>(status.board.speaker_level * 100.0f + 0.5f));
    }

    const uint32_t callbacks = audio_callbacks.exchange(0);
    const uint32_t max_us = max_callback_us.exchange(0);
    const uint32_t total_us = total_callback_us.exchange(0);
    const uint32_t overrun_count = overruns.exchange(0);

    const uint32_t avg_us = callbacks ? total_us / callbacks : 0;
    const uint32_t avg_pct = avg_us * 100 / audio_format::kBlockBudgetUs;
    const uint32_t peak_pct = max_us * 100 / audio_format::kBlockBudgetUs;
    const int32_t headroom_us = static_cast<int32_t>(audio_format::kBlockBudgetUs) - static_cast<int32_t>(max_us);
    const bool active = !status.selection.bypass && status.selection.model_ready;
    timing.avg_us = avg_us;
    timing.max_us = max_us;
    timing.total_overruns += overrun_count;

    const char *mode = status.selection.bypass ? "bypass" : (status.selection.model_ready ? "active" : "failed");
    const char *cabinet = !active ? "-" : status.cabinet_enabled ? "on" : "off";
    usb_log::PrintLine("[%-6s %-18s]  cab %-3s  avg %3lu%% (%4lu us)  peak %3lu%% (%4lu us)  headroom %5ld us  blocks %4lu  overruns %lu", mode, active ? (status.selection.uploaded ? "SD profile" : AmpName(status.selection.amp)) : "-", cabinet, static_cast<unsigned long>(avg_pct), static_cast<unsigned long>(avg_us), static_cast<unsigned long>(peak_pct), static_cast<unsigned long>(max_us), static_cast<long>(headroom_us), static_cast<unsigned long>(callbacks), static_cast<unsigned long>(overrun_count));
    if (overrun_count)
        usb_log::PrintLine(">>> OVERRUN: %lu audio blocks took longer than %lu us", static_cast<unsigned long>(overrun_count), static_cast<unsigned long>(audio_format::kBlockBudgetUs));
    if (!status.audio_running)
        usb_log::PrintLine("ERROR: the audio callback isn't running, so there is no sound");
    ReportBoard(status);
    ReportAmps(status);

    // hwtest/firmware_check.py matches this message.
    if (const uint32_t allocations = callback_allocations.exchange(0))
        usb_log::PrintLine("ERROR: %lu allocations in the audio callback", static_cast<unsigned long>(allocations));
#ifdef A2_LITE_PROFILE
    profile_blocks += callbacks;
    if (report_count % 5 == 0)
        ReportProfile();
#endif
}
}
