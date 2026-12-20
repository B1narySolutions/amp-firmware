#include "audio_engine.h"
#include "daisy_seed.h"
#include "diagnostics.h"
#include "link/touchscreen_link.h"
#include "usb_console.h"
#include <cstdint>

static daisy::DaisySeed seed;
static uint32_t requested_amp = 1;
static constexpr uint32_t kUploadedCommand = 255;

struct AppState {
    AmpId selected_amp = AmpId::Fender;
    uint32_t current_command = 1;
    bool bypass = false;
    bool model_ready = false;
    bool uploaded = false;
    uint32_t uploaded_hash = 0;
};

extern "C" uint32_t _ssram1_bss[];
extern "C" uint32_t _esram1_bss[];

// Startup doesn't clear libDaisy's DMA audio buffers, and the codec plays them until the first
// callbacks fill them: noise at power-up, or the last sound again after a watchdog reset.
static void ClearDmaBuffers() {
    for (volatile uint32_t *word = _ssram1_bss; word < _esram1_bss; ++word)
        *word = 0;
}

static void InitHardware() {
    seed.Init(true); // 480 MHz boost
    ClearDmaBuffers();
    audio_engine::Init(seed);
    seed.StartLog(false); // true would block startup until a USB host opens the port
}

static void ApplyPendingAmpCommand(AppState &state) {
    if (requested_amp == state.current_command)
        return;

    state.current_command = requested_amp;
    state.bypass = requested_amp == 0;
    if (state.bypass) {
        audio_engine::EnterBypass();
        seed.PrintLine(">>> bypass");
        return;
    }
    state.selected_amp = static_cast<AmpId>(requested_amp);
    state.model_ready = audio_engine::LoadAmp(state.selected_amp);
    state.uploaded = false;
    seed.PrintLine(">>> %s %s", AmpName(state.selected_amp), state.model_ready ? "loaded" : "FAILED to load");
}

static void ToggleCabinet() {
    const bool enabled = !audio_engine::CabinetEnabled();
    audio_engine::SetCabinet(enabled);
    seed.PrintLine(">>> cabinet EQ %s", enabled ? "on" : "off");
}

static void ApplyPendingUpload(AppState &state) {
    touchscreen_link::Profile profile;
    if (!touchscreen_link::TakeSelectedProfile(profile))
        return;

    // The touchscreen resends its whole state every 5 s: don't reload a model that's running.
    if (state.uploaded && state.uploaded_hash == profile.hash && !state.bypass && state.model_ready)
        return;

    state.bypass = false;
    state.model_ready = audio_engine::LoadUploaded(profile.weights);
    state.uploaded = true;
    state.uploaded_hash = profile.hash;
    state.current_command = kUploadedCommand;
    requested_amp = kUploadedCommand;
    seed.PrintLine(">>> SD profile %08lx %s", static_cast<unsigned long>(state.uploaded_hash), state.model_ready ? "loaded" : "FAILED to load");
}

static void InitTouchscreenLink() {
    touchscreen_link::Handlers handlers;
    handlers.select_amp = [](uint32_t command) { requested_amp = command; };
    handlers.set_master_gain = audio_engine::SetMasterGain;
    handlers.rig = &audio_engine::Effects();
    touchscreen_link::Init(handlers);
}

static void InitUsbConsole() {
    usb_console::Handlers handlers;
    handlers.select_amp = [](uint32_t command) { requested_amp = command; };
    handlers.toggle_cabinet = ToggleCabinet;
    handlers.pause_processing = audio_engine::Pause;
    handlers.master_gain = audio_engine::MasterGain;
    handlers.set_master_gain = audio_engine::SetMasterGain;
    handlers.rig = &audio_engine::Effects();
    usb_console::Init(seed, handlers);
}

static void ReportStatus(const AppState &state) {
    const audio_engine::BoardState board = audio_engine::ReadBoard();
    diagnostics::StatusSnapshot snapshot;
    snapshot.bypass = state.bypass;
    snapshot.model_ready = state.model_ready;
    snapshot.selected_amp = state.selected_amp;
    snapshot.uploaded = state.uploaded;
    snapshot.cabinet_enabled = audio_engine::CabinetEnabled();
    snapshot.supply_good = board.supply_good;
    snapshot.headphones_in = board.headphones_in;
    snapshot.supply_volts = board.supply_volts;
    diagnostics::ReportIfDue(seed, snapshot);
}

static void SendTelemetry(const AppState &state) {
    const diagnostics::TimingSummary timing = diagnostics::Timing();
    touchscreen_link::Status status;
    status.cpu_avg_x10 = timing.last_avg_us * 1000 / diagnostics::kBlockBudgetUs;
    status.cpu_peak_x10 = timing.last_max_us * 1000 / diagnostics::kBlockBudgetUs;
    status.overruns = timing.total_overruns;
    status.bypass = state.bypass;
    status.model_ready = state.model_ready;
    status.amp = state.selected_amp;
    status.uploaded = state.uploaded;
    status.uploaded_hash = state.uploaded_hash;
    touchscreen_link::SendTelemetry(status);
}

int main() {
    InitHardware();
    InitUsbConsole();
    InitTouchscreenLink();

    AppState state;
    state.model_ready = audio_engine::LoadAmp(state.selected_amp);
    diagnostics::Init();
    if (!audio_engine::Start())
        seed.PrintLine("ERROR: the audio callback isn't running, so there is no sound");

    while (true) {
        usb_console::Poll();
        ApplyPendingAmpCommand(state);
        touchscreen_link::Poll();
        ApplyPendingUpload(state);
        ReportStatus(state);
        SendTelemetry(state);
        seed.DelayMs(1);
    }
}
