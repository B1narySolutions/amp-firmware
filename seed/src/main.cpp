#include "audio/nam_audio.h"
#include "board/debounce.h"
#include "board/output_stage.h"
#include "board/rev2.h"
#include "board/supply_gate.h"
#include "board/watchdog.h"
#include "daisy_seed.h"
#include "diagnostics.h"
#include "effects.h"
#include "link/touchscreen_link.h"
#include "models/a2_lite.h"
#include "usb_console.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

daisy::DaisySeed seed;
static NamAudio audio;
static_assert(static_cast<double>(fx::kSampleRate) == NamAudio::kSampleRate, "The effects are built for another sample rate");
static std::atomic<uint32_t> requested_amp{1};
static_assert(ATOMIC_INT_LOCK_FREE == 2, "Audio counters must be lock-free");
// Only changed while processing is paused.
static bool bypass = false;

// Set by the touchscreen and by the '+' and '-' keys. Starts at exactly 1, so
// without either the samples are unchanged.
static std::atomic<float> master_target{1.0f};
static float master_gain = 1.0f; // Audio callback only.
static_assert(std::atomic<float>::is_always_lock_free, "Audio atomics must be lock-free");

// The weights of the running SD profile. A2Lite keeps pointers into them, so they
// change only while processing is paused.
static float upload_running[A2Lite::kWeights];
// requested_amp / current_command value while an uploaded model runs.
static constexpr uint32_t kUploadedCommand = 255;

// The delay reads one line, so the slow SDRAM will do. The reverb reads 12 every
// sample, which took 76 us a block from the SDRAM and 36 us from the DTCM, so it
// shares the DTCM with the stack.
static float DSY_SDRAM_BSS delay_mem[fx::Delay::kMemFloats];
static float DTCM_MEM_SECTION reverb_mem[fx::Reverb::kMemFloats];
static float chorus_mem[fx::Chorus::kMemFloats];
static fx::Rig rig;

// The rev 2 audio board's controls, all run from the audio callback: the
// 5V_SENSE gate, headphone detect, and the two outputs with their fades.
// Headphones count as in until HP_DETECT has read high for 20 blocks (20 ms),
// so the speaker never blips at power-up with headphones plugged in.
static daisy::GPIO headphone_pin;
static daisy::GPIO speaker_pin;
static SupplyGate supply_gate;
static Debounce headphone_detect(20, true);
// It and the supply gate count blocks as milliseconds.
static_assert(NamAudio::kBlockSize * 1000 == NamAudio::kSampleRate, "Blocks must last 1 ms");
static OutputStage output_stage;
static std::atomic<bool> supply_good{false};
static std::atomic<bool> headphones_in{true};
// Set once the watchdog is configured; the callback feeds it from then on.
static std::atomic<bool> watchdog_running{false};

// Model and cabinet changes run while the callback skips the audio chain. The
// callback keeps running, because only it feeds the watchdog: the main loop
// asks, the callback fades out and then says it has stopped processing.
static std::atomic<bool> pause_requested{false};
static std::atomic<bool> processing_paused{false};

// AUX arrives about 22 dB down. With 18 dB back, the loudest source planned
// for (2 Vrms) just reaches full scale. 10^(18/20).
static constexpr float kAuxGain = 7.943282f;
static uint32_t ticks_per_us = 1; // Set in InitHardware after clocks are configured.

// Ramp to the master gain across the block (no clicks; mute reaches silence
// within one block) and record peaks for the meters. At gain 1 the samples are unchanged.
static void ApplyMasterAndMeasure(const float *in, float *out, size_t frame_count) {
    const float target = touchscreen_link::TunerMuted() ? 0.0f : master_target.load(std::memory_order_relaxed);
    const float step = (target - master_gain) / static_cast<float>(frame_count);
    float in_max = 0.0f;
    float out_max = 0.0f;
    for (size_t i = 0; i < frame_count; ++i) {
        master_gain += step;
        out[i] *= master_gain;
        in_max = std::max(in_max, std::fabs(in[i]));
        out_max = std::max(out_max, std::fabs(out[i]));
    }
    master_gain = target;
    touchscreen_link::RecordPeaks(in_max, out_max);
}

// The guitar through the pedals, the amp and the effects after it, with AUX
// mixed in last so backing tracks stay out of the amp and the effects.
static void ProcessChain(const float *guitar, const float *aux, float *mix, float *scratch, size_t n) {
    // The amp reads a copy, so the input stays as it came for the IN meter.
    float pre[NamAudio::kBlockSize];
    std::copy(guitar, guitar + n, pre);
    rig.ProcessPre(pre, n);
    audio.Process(pre, mix, scratch, n, bypass);
    rig.ProcessPost(mix, n);
    for (size_t i = 0; i < n; ++i)
        mix[i] += aux[i] * kAuxGain;
}

void AudioCallback(daisy::AudioHandle::InputBuffer input_channels, daisy::AudioHandle::OutputBuffer output_channels, size_t frame_count) {
    // Measure in raw timer ticks: GetUs() wraps every ~17.9 s (2^32 ticks at
    // 240 MHz), so subtracting two GetUs() values across the wrap yields
    // garbage. Tick subtraction is exact modulo 2^32.
    const uint32_t start_tick = daisy::System::GetTick();
    diagnostics::EnterAudioCallback();

    // Only here: if this callback stops, the watchdog resets the board, which
    // silences both outputs.
    if (watchdog_running.load(std::memory_order_acquire))
        watchdog::Feed();

    const bool powered = supply_gate.Update(seed.adc.GetFloat(0) * rev2::kAdcReferenceVolts);
    const bool headphones = headphone_detect.Update(!headphone_pin.Read());
    supply_good.store(powered, std::memory_order_relaxed);
    headphones_in.store(headphones, std::memory_order_relaxed);

    // Once a requested pause has faded out, leave the model and effects alone.
    const bool pause = pause_requested.load(std::memory_order_acquire);
    const bool paused = pause && output_stage.Silent();
    processing_paused.store(paused, std::memory_order_release);

    // Input 1 is the guitar and input 2 AUX. The chain runs into output 1's
    // buffer, and output 2's is its scratch.
    const size_t n = frame_count < NamAudio::kBlockSize ? frame_count : NamAudio::kBlockSize;
    touchscreen_link::FeedTuner(input_channels[0], n); // the guitar as it comes in, before any effect
    if (paused)
        std::fill(output_channels[0], output_channels[0] + frame_count, 0.0f);
    else
        ProcessChain(input_channels[0], input_channels[1], output_channels[0], output_channels[1], n);
    ApplyMasterAndMeasure(input_channels[0], output_channels[0], frame_count);

    output_stage.Process(output_channels[0], output_channels[0], output_channels[1], frame_count, powered, headphones, !pause);
    speaker_pin.Write(output_stage.SpeakerEnabled());

    const uint32_t elapsed_ticks = daisy::System::GetTick() - start_tick;
    diagnostics::LeaveAudioCallback(elapsed_ticks / ticks_per_us);
}

// Fades out and waits until the callback leaves the model and effects alone.
// Audio itself keeps running, because stopping it would let the watchdog reset
// the board during the change. Without a running callback the wait gives up,
// and there is nothing to race with.
static void PauseProcessing() {
    pause_requested.store(true, std::memory_order_release);
    const uint32_t start_ms = daisy::System::GetNow();
    while (!processing_paused.load(std::memory_order_acquire) && daisy::System::GetNow() - start_ms < 200) {
    }
}

static void ResumeProcessing() { pause_requested.store(false, std::memory_order_release); }

struct AppState {
    AmpId selected_amp = AmpId::Fender;
    uint32_t current_command = 1;
    bool model_ready = false;
    // An SD profile uploaded by the touchscreen is running (its CRC32), rather than a built-in.
    bool uploaded = false;
    uint32_t uploaded_hash = 0;
};

// libDaisy's audio buffers are in RAM that startup doesn't clear, and the codec
// plays them until the first callbacks fill them: noise at power-up, or the
// last sound again after a watchdog reset. Start from silence instead.
extern "C" uint32_t _ssram1_bss[];
extern "C" uint32_t _esram1_bss[];
static void ClearDmaBuffers() {
    for (volatile uint32_t *word = _ssram1_bss; word < _esram1_bss; ++word)
        *word = 0;
}

static void InitHardware() {
    seed.Init(true); // 480 MHz boost; the model needs the headroom.
    ticks_per_us = daisy::System::GetTickFreq() / 1000000;
    ClearDmaBuffers();

    // The speaker stays muted until the callback enables it. HP_DETECT's switch
    // only pulls low, so it needs the pull-up.
    speaker_pin.Init(rev2::kSpeakerEnable, daisy::GPIO::Mode::OUTPUT);
    speaker_pin.Write(false);
    headphone_pin.Init(rev2::kHeadphoneDetect, daisy::GPIO::Mode::INPUT, daisy::GPIO::Pull::PULLUP);

    static_assert(NamAudio::kSampleRate == 48000.0, "The codec is set to 48 kHz below");
    seed.SetAudioSampleRate(daisy::SaiHandle::Config::SampleRate::SAI_48KHZ);
    seed.SetAudioBlockSize(NamAudio::kBlockSize);

    // Read 5V_SENSE continuously in the background: the slowest sampling, for
    // its 50k source, and little enough oversampling that the reading is new
    // every audio block (libDaisy's default would take 2 ms or more).
    daisy::AdcChannelConfig supply;
    supply.InitSingle(rev2::kSupplySense, daisy::AdcChannelConfig::SPEED_810CYCLES_5);
    seed.adc.Init(&supply, 1, daisy::AdcHandle::OVS_4);
    seed.adc.Start();

    // Serial logging without waiting for a host to connect.
    seed.StartLog(false);
}

static void ApplyPendingAmpCommand(AppState &state) {
    const uint32_t command = requested_amp.load(std::memory_order_relaxed);
    if (command == state.current_command)
        return;

    // Construction and prewarming allocate and can outlast an audio block.
    PauseProcessing();

    bypass = command == 0;
    if (!bypass) {
        state.selected_amp = static_cast<AmpId>(command);
        state.model_ready = audio.LoadAmpModel(state.selected_amp);
        state.uploaded = false;
    }
    state.current_command = command;

    ResumeProcessing();
    if (bypass)
        seed.PrintLine(">>> bypass");
    else
        seed.PrintLine(">>> %s %s", AmpName(state.selected_amp), state.model_ready ? "loaded" : "FAILED to load");
}

static void ToggleCabinet() {
    // Pause processing so the callback never sees the filter mid-reset.
    const bool enabled = !audio.CabinetEnabled();
    PauseProcessing();
    audio.SetCabinet(enabled);
    ResumeProcessing();
    seed.PrintLine(">>> cabinet EQ %s", enabled ? "on" : "off");
}

static void ApplyPendingUpload(AppState &state) {
    touchscreen_link::Profile profile;
    if (!touchscreen_link::TakeSelectedProfile(profile))
        return;

    // The touchscreen resends its whole state every 5 s: don't reload a model that's running.
    if (state.uploaded && state.uploaded_hash == profile.hash && !bypass && state.model_ready)
        return;

    PauseProcessing();
    memcpy(upload_running, profile.weights, sizeof(upload_running));
    bypass = false;
    state.model_ready = audio.LoadUploadedModel(upload_running);
    state.uploaded = true;
    state.uploaded_hash = profile.hash;
    state.current_command = kUploadedCommand;
    requested_amp.store(kUploadedCommand, std::memory_order_relaxed);

    ResumeProcessing();
    seed.PrintLine(">>> SD profile %08lx %s", static_cast<unsigned long>(state.uploaded_hash), state.model_ready ? "loaded" : "FAILED to load");
}

// Gives the touchscreen link what its messages act on. An amp goes the same way
// as the USB keys: record the request, and ApplyPendingAmpCommand switches.
static void InitTouchscreenLink() {
    touchscreen_link::Handlers handlers;
    handlers.select_amp = [](uint32_t command) { requested_amp.store(command, std::memory_order_relaxed); };
    handlers.set_master_gain = [](float gain) { master_target.store(gain, std::memory_order_relaxed); };
    handlers.rig = &rig;
    touchscreen_link::Init(handlers);
}

static void InitUsbConsole() {
    usb_console::Handlers handlers;
    handlers.select_amp = [](uint32_t command) { requested_amp.store(command, std::memory_order_relaxed); };
    handlers.toggle_cabinet = ToggleCabinet;
    handlers.pause_processing = PauseProcessing;
    handlers.master_target = &master_target;
    handlers.rig = &rig;
    usb_console::Init(seed, handlers);
}

static void ReportStatus(const AppState &state) {
    diagnostics::StatusSnapshot snapshot;
    snapshot.bypass = bypass;
    snapshot.model_ready = state.model_ready;
    snapshot.selected_amp = state.selected_amp;
    snapshot.uploaded = state.uploaded;
    snapshot.cabinet_enabled = audio.CabinetEnabled();
    snapshot.supply_good = supply_good.load(std::memory_order_relaxed);
    snapshot.headphones_in = headphones_in.load(std::memory_order_relaxed);
    snapshot.supply_volts = seed.adc.GetFloat(0) * rev2::kAdcReferenceVolts * rev2::kSupplyPerSense;
    diagnostics::ReportIfDue(seed, snapshot);
}

static void SendTelemetry(const AppState &state) {
    const diagnostics::TimingSummary timing = diagnostics::Timing();
    touchscreen_link::Status status;
    status.cpu_avg_x10 = timing.last_avg_us * 1000 / diagnostics::kBlockBudgetUs;
    status.cpu_peak_x10 = timing.last_max_us * 1000 / diagnostics::kBlockBudgetUs;
    status.overruns = timing.total_overruns;
    status.bypass = bypass;
    status.model_ready = state.model_ready;
    status.amp = state.selected_amp;
    status.uploaded = state.uploaded;
    status.uploaded_hash = state.uploaded_hash;
    touchscreen_link::SendTelemetry(status);
}

// Starts audio, then the watchdog once the callback runs to feed it.
static void StartAudioAndWatchdog() {
    seed.StartAudio(AudioCallback);
    const uint32_t start_ms = daisy::System::GetNow();
    while (!diagnostics::AudioCallbackRunning()) {
        if (daisy::System::GetNow() - start_ms > 100) {
            seed.PrintLine("ERROR: the audio callback isn't running, so there is no sound");
            return;
        }
    }
    watchdog::Start();
    watchdog_running.store(true, std::memory_order_release);
}

int main() {
    InitHardware();
    rig.Init(delay_mem, reverb_mem, chorus_mem); // the SDRAM is up after seed.Init()
    InitUsbConsole();
    InitTouchscreenLink();

    AppState state;
    state.model_ready = audio.LoadAmpModel(state.selected_amp);
    diagnostics::Init();
    StartAudioAndWatchdog();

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
