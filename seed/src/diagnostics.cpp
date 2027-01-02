#include "diagnostics.h"
#include "audio/audio_format.h"
#include "interval.h"
#include "models/a2_lite.h"
#include "usb_console.h"
#include "usb_log.h"
#include <atomic>
#include <cstdlib>
#include <new>
#include <optional>

namespace {
std::atomic<uint32_t> audio_callbacks{0};
std::atomic<uint32_t> max_callback_us{0};
std::atomic<uint32_t> total_callback_us{0};
std::atomic<uint32_t> overruns{0};
static_assert(ATOMIC_INT_LOCK_FREE == 2, "Audio counters must be lock-free");

std::atomic<bool> in_audio_callback{false};
std::atomic<uint32_t> callback_allocations{0};

Interval report_interval(1000);
constexpr uint32_t kReportsPerHeader = 20;
uint32_t report_count = 0;
TimingStatus timing{};

unsigned long Rounded(float value) { return static_cast<unsigned long>(value + 0.5f); }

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

void ReportHeader(const BoardStatus &board) {
    usb_console::PrintHeader();
    usb_log::PrintLine("--- battery: %lu mV | speaker level: at most %lu%% of full scale", Rounded(board.battery_volts * 1000.0f), Rounded(board.speaker_level * 100.0f));
}

const char *ModeName(const AmpSelection::State &selection) {
    if (selection.bypass)
        return "bypass";
    return selection.model_ready ? "active" : "failed";
}

// hwtest/firmware_check.py and the touchscreen's tools/lab_day.py match the status line.
void ReportTiming(const Status &status) {
    const uint32_t callbacks = audio_callbacks.exchange(0);
    const uint32_t max_us = max_callback_us.exchange(0);
    const uint32_t total_us = total_callback_us.exchange(0);
    const uint32_t overrun_count = overruns.exchange(0);
    const uint32_t avg_us = callbacks ? total_us / callbacks : 0;

    timing.avg_us = avg_us;
    timing.max_us = max_us;
    timing.total_overruns += overrun_count;

    const AmpSelection::State &selection = status.selection;
    const bool active = !selection.bypass && selection.model_ready;
    const char *amp = "-";
    const char *cabinet = "-";
    if (active) {
        amp = selection.uploaded ? "SD profile" : AmpName(selection.amp);
        cabinet = status.cabinet_enabled ? "on" : "off";
    }
    const auto percent = [](uint32_t us) { return static_cast<unsigned long>(us * 100 / audio_format::kBlockBudgetUs); };
    const int32_t headroom_us = static_cast<int32_t>(audio_format::kBlockBudgetUs) - static_cast<int32_t>(max_us);
    usb_log::PrintLine("[%-6s %-18s]  cab %-3s  avg %3lu%% (%4lu us)  peak %3lu%% (%4lu us)  headroom %5ld us  blocks %4lu  overruns %lu", ModeName(selection), amp, cabinet, percent(avg_us), static_cast<unsigned long>(avg_us), percent(max_us), static_cast<unsigned long>(max_us), static_cast<long>(headroom_us), static_cast<unsigned long>(callbacks), static_cast<unsigned long>(overrun_count));
    if (overrun_count)
        usb_log::PrintLine(">>> OVERRUN: %lu audio blocks took longer than %lu us", static_cast<unsigned long>(overrun_count), static_cast<unsigned long>(audio_format::kBlockBudgetUs));
#ifdef A2_LITE_PROFILE
    profile_blocks += callbacks;
#endif
}

void ReportSupplyAndHeadphones(const BoardStatus &board, const std::optional<BoardStatus> &previous) {
    const unsigned long millivolts = Rounded(board.supply_volts * 1000.0f);
    if (!board.supply_good) {
        usb_log::PrintLine(">>> +5V LOW (%lu mV): headphone and speaker outputs muted", millivolts);
        return;
    }

    const bool supply_changed = !previous || !previous->supply_good;
    if (supply_changed)
        usb_log::PrintLine(">>> +5V good (%lu mV)", millivolts);
    if (supply_changed || board.headphones_in != previous->headphones_in)
        usb_log::PrintLine(board.headphones_in ? ">>> headphones plugged in: speaker output muted" : ">>> no headphones plugged in: speaker output on");
}

void ReportFaults(const BoardStatus &board, const std::optional<BoardStatus> &previous) {
    if (board.speaker_fault != (previous && previous->speaker_fault))
        usb_log::PrintLine(board.speaker_fault ? ">>> SPEAKER FAULT: the speaker amp shut itself off. Check the speaker wires, then F turns it back on" : ">>> speaker fault cleared");
    if (board.headphone_amp_failed != (previous && previous->headphone_amp_failed))
        usb_log::PrintLine(board.headphone_amp_failed ? "ERROR: the headphone amp doesn't answer on I2C, so the headphones are silent" : ">>> headphone amp answers again");
}

void ReportBoard(const BoardStatus &board) {
    static std::optional<BoardStatus> previous;
    ReportSupplyAndHeadphones(board, previous);
    ReportFaults(board, previous);
    previous = board;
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
    report_interval.Restart(daisy::System::GetNow());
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
    if (!report_interval.Due(daisy::System::GetNow()))
        return;

    const bool header_due = report_count % kReportsPerHeader == 0;
    ++report_count;
    seed.SetLed(report_count % 2 != 0);
    if (header_due)
        ReportHeader(status.board);

    ReportTiming(status);
    if (!status.audio_running)
        usb_log::PrintLine("ERROR: the audio callback isn't running, so there is no sound");
    ReportBoard(status.board);

    // hwtest/firmware_check.py matches this message.
    if (const uint32_t allocations = callback_allocations.exchange(0))
        usb_log::PrintLine("ERROR: %lu allocations in the audio callback", static_cast<unsigned long>(allocations));
#ifdef A2_LITE_PROFILE
    if (report_count % 5 == 0)
        ReportProfile();
#endif
}
}
