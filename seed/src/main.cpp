#include "amp_selection.h"
#include "audio_engine.h"
#include "daisy_seed.h"
#include "diagnostics.h"
#include "link/touchscreen_link.h"
#include "usb_console.h"
#include "usb_log.h"
#include <cstdint>

static daisy::DaisySeed seed;
static bool audio_running = false;
static AmpSelection amp_selection({audio_engine::LoadAmp, audio_engine::LoadUploaded, audio_engine::EnterBypass});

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
    usb_log::Init(seed);
}

static void ApplyAmpRequest() {
    if (!amp_selection.ApplyRequest())
        return;

    const AmpSelection::State &state = amp_selection.Current();
    const char *result = state.model_ready ? "loaded" : "FAILED to load";
    if (state.bypass)
        usb_log::PrintLine(">>> bypass");
    else if (state.uploaded)
        usb_log::PrintLine(">>> SD profile %08lx %s", static_cast<unsigned long>(state.uploaded_hash), result);
    else
        usb_log::PrintLine(">>> %s %s", AmpName(state.amp), result);
}

static void ToggleCabinet() {
    const bool enabled = !audio_engine::CabinetEnabled();
    audio_engine::SetCabinet(enabled);
    usb_log::PrintLine(">>> cabinet EQ %s", enabled ? "on" : "off");
}

static void InitTouchscreenLink() {
    touchscreen_link::Handlers handlers;
    handlers.select_amp = [](uint32_t command) { amp_selection.Request(command); };
    handlers.select_upload = [](const float *weights, uint32_t hash) { amp_selection.RequestUpload(weights, hash); };
    handlers.set_master_gain = audio_engine::SetMasterGain;
    handlers.set_aux_gain = audio_engine::SetAuxGain;
    handlers.reset_speaker = audio_engine::ResetSpeaker;
    handlers.rig = &audio_engine::Effects();
    touchscreen_link::Init(handlers);
}

static void InitUsbConsole() {
    usb_console::Handlers handlers;
    handlers.select_amp = [](uint32_t command) { amp_selection.Request(command); };
    handlers.toggle_cabinet = ToggleCabinet;
    handlers.pause_processing = audio_engine::Pause;
    handlers.reset_speaker = audio_engine::ResetSpeaker;
    handlers.master_gain = audio_engine::MasterGain;
    handlers.set_master_gain = audio_engine::SetMasterGain;
    handlers.rig = &audio_engine::Effects();
    usb_console::Init(seed, handlers);
}

static void ReportStatus() {
    const AmpSelection::State &state = amp_selection.Current();
    const audio_engine::BoardState board = audio_engine::ReadBoard();
    diagnostics::StatusSnapshot snapshot;
    snapshot.bypass = state.bypass;
    snapshot.model_ready = state.model_ready;
    snapshot.selected_amp = state.amp;
    snapshot.uploaded = state.uploaded;
    snapshot.cabinet_enabled = audio_engine::CabinetEnabled();
    snapshot.supply_good = board.supply_good;
    snapshot.headphones_in = board.headphones_in;
    snapshot.supply_volts = board.supply_volts;
    snapshot.battery_volts = board.battery_volts;
    snapshot.speaker_level = board.speaker_level;
    snapshot.speaker_fault = board.speaker_fault;
    snapshot.headphone_amp_failed = board.headphone_amp_failed;
    diagnostics::ReportIfDue(seed, snapshot);
}

static void SendTelemetry() {
    const AmpSelection::State &state = amp_selection.Current();
    const diagnostics::TimingSummary timing = diagnostics::Timing();
    touchscreen_link::Status status;
    status.audio_running = audio_running;
    status.cpu_avg_x10 = timing.last_avg_us * 1000 / diagnostics::kBlockBudgetUs;
    status.cpu_peak_x10 = timing.last_max_us * 1000 / diagnostics::kBlockBudgetUs;
    status.overruns = timing.total_overruns;
    status.bypass = state.bypass;
    status.model_ready = state.model_ready;
    status.amp = state.amp;
    status.uploaded = state.uploaded;
    status.uploaded_hash = state.uploaded_hash;
    const audio_engine::BoardState board = audio_engine::ReadBoard();
    status.battery_volts = board.battery_volts;
    status.speaker_fault = board.speaker_fault;
    touchscreen_link::SendTelemetry(status);
}

int main() {
    InitHardware();
    InitUsbConsole();
    InitTouchscreenLink();

    amp_selection.LoadDefault();
    diagnostics::Init();
    audio_running = audio_engine::Start();
    if (!audio_running)
        usb_log::PrintLine("ERROR: the audio callback isn't running, so there is no sound");

    while (true) {
        usb_console::Poll();
        audio_engine::PollBoard();
        touchscreen_link::Poll();
        ApplyAmpRequest();
        ReportStatus();
        SendTelemetry();
        usb_log::Poll();
        seed.DelayMs(1);
    }
}
