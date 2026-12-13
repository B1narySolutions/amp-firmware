#include "audio/nam_audio.h"
#include "board/debounce.h"
#include "board/output_stage.h"
#include "board/rev2.h"
#include "board/supply_gate.h"
#include "board/watchdog.h"
#include "daisy_seed.h"
#include "effects.h"
#include "link/touchscreen_link.h"
#include "models/a2_lite.h"
#include "seed_link_proto.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>

daisy::DaisySeed seed;
static NamAudio audio;
static_assert(static_cast<double>(fx::kSampleRate) == NamAudio::kSampleRate, "The effects are built for another sample rate");
static std::atomic<uint32_t> audio_callbacks{0};
static std::atomic<uint32_t> max_callback_us{0};
static std::atomic<uint32_t> total_callback_us{0};
static std::atomic<uint32_t> overruns{0};
static std::atomic<uint32_t> requested_amp{1};
static std::atomic<bool> cabinet_toggle_requested{false};
static std::atomic<bool> bootloader_requested{false};
// '+' and '-' presses waiting, as a signed count of 3 dB steps.
static std::atomic<int32_t> volume_steps{0};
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

// The effects (../touchscreen/seed-dsp/effects, as on Marcelo's touchscreen-link
// branch): gate, comp and drive before the amp model, chorus, delay and reverb after it, in the
// touchscreen's chain order. The delay's 196 KB go in the SDRAM (it reads one line); the reverb
// reads 12 lines every sample, too slow from the SDRAM (about 75 us a block), so its 100 KB go in
// the DTCM (the stack keeps the top 28 KB); the chorus's 8 KB in the ordinary RAM.
static float DSY_SDRAM_BSS delay_mem[fx::Delay::kMemFloats];
static float DTCM_MEM_SECTION reverb_mem[fx::Reverb::kMemFloats];
static float chorus_mem[fx::Chorus::kMemFloats];
static fx::Rig rig;
static std::atomic<char> fx_key{0};                // console key for the effects, from the USB interrupt
static std::atomic<bool> stm_dfu_requested{false}; // 'U': reboot into the STM32's DFU

// Process must never allocate (amp_model.h). The host tests check that; this
// catches it on the board. The callback marks itself, operator new counts
// what is allocated meanwhile, and the status report prints an error.
static std::atomic<bool> in_audio_callback{false};
static std::atomic<uint32_t> callback_allocations{0};

// Replaces the standard operator new for the whole firmware, adding that
// count. Like the toolchain's own, it aborts when malloc fails: newlib-nano's
// libstdc++ is built without exceptions, so it never throws bad_alloc.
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
// Wall-clock time one audio block covers; the callback must finish within it.
static constexpr uint32_t kBlockBudgetUs = static_cast<uint32_t>(NamAudio::kBlockSize * 1000000.0 / NamAudio::kSampleRate);

static void RecordCallbackTiming(uint32_t elapsed_us) {
    // Raise the peak if this is the longest callback since the last status line.
    uint32_t previous = max_callback_us.load(std::memory_order_relaxed);
    while (elapsed_us > previous && !max_callback_us.compare_exchange_weak(previous, elapsed_us, std::memory_order_relaxed)) {
    }

    // Add to the totals the status line averages and counts from.
    total_callback_us.fetch_add(elapsed_us, std::memory_order_relaxed);
    if (elapsed_us >= kBlockBudgetUs)
        overruns.fetch_add(1, std::memory_order_relaxed);
    audio_callbacks.fetch_add(1, std::memory_order_relaxed);
}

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
    in_audio_callback.store(true, std::memory_order_relaxed);

    // Only here: if this callback stops, the watchdog resets the board, which
    // silences both outputs.
    if (watchdog_running.load(std::memory_order_acquire))
        watchdog::Feed();

    // The board: whether +5V is up, and whether headphones are in.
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

    // Headphones on output 1, the speaker on output 2.
    output_stage.Process(output_channels[0], output_channels[0], output_channels[1], frame_count, powered, headphones, !pause);
    speaker_pin.Write(output_stage.SpeakerEnabled());

    // Record how long the block took.
    in_audio_callback.store(false, std::memory_order_relaxed);
    const uint32_t elapsed_ticks = daisy::System::GetTick() - start_tick;
    RecordCallbackTiming(elapsed_ticks / ticks_per_us);
}

// USB interrupt: record a command only. Never allocate or construct a model
// here.
void OnUsbReceive(uint8_t *data, uint32_t *byte_count) {
    // '0'-'5' select bypass or an amp; 'C' toggles the cabinet; 'B' asks for
    // the Daisy bootloader and 'U' for the STM32's own DFU; the effect keys
    // toggle an effect (ApplyFxKey); '+' and '-' turn the volume.
    for (uint32_t i = 0; i < *byte_count; ++i) {
        if (data[i] >= '0' && data[i] <= '5')
            requested_amp.store(data[i] - '0', std::memory_order_relaxed);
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

// Sent by scripts/flash_boot.sh so make upload works without the BOOT and
// RESET buttons. Resets into the Daisy bootloader, which waits for a new app,
// or with 'U' into the STM32 ROM DFU bootloader; does not return.
static void EnterBootloaderIfRequested() {
    if (!bootloader_requested.load(std::memory_order_relaxed))
        return;

    // Fade out and announce the reboot. The callback must go on feeding the
    // watchdog, or it would reset back into this firmware first.
    PauseProcessing();
    seed.PrintLine(">>> rebooting into the %s", stm_dfu_requested.load(std::memory_order_relaxed) ? "STM32 DFU" : "Daisy bootloader");
    seed.DelayMs(50); // Let the USB transfer finish before the reset.
    // Run by the Daisy bootloader: 'B' goes back to it and it waits for a new app (in QSPI); 'U'
    // goes to the STM32's own DFU, which can replace the bootloader itself (or restore a backup).
    daisy::System::ResetToBootloader(stm_dfu_requested.load(std::memory_order_relaxed) ? daisy::System::BootloaderMode::STM : daisy::System::BootloaderMode::DAISY_INFINITE_TIMEOUT);
}

struct AppState {
    AmpId selected_amp = AmpId::Fender;
    uint32_t current_command = 1;
    bool model_ready = false;
    uint32_t last_report_ms = 0;
    bool led_on = false;
    uint32_t report_count = 0;
    bool board_reported = false;
    bool reported_supply = false;
    bool reported_headphones = false;
    // An SD profile uploaded by the touchscreen is running (its CRC32), rather than a built-in.
    bool uploaded = false;
    uint32_t uploaded_hash = 0;
    // Last measured block timing and overruns since boot, for the touchscreen's STATUS.
    uint32_t last_avg_us = 0;
    uint32_t last_max_us = 0;
    uint32_t total_overruns = 0;
#ifdef A2_LITE_PROFILE
    uint32_t profile_blocks = 0;
    uint32_t input_mark = 0;
    uint32_t layer_marks[a2_lite::kLayers] = {};
    uint32_t head_mark = 0;
#endif
};

#ifdef A2_LITE_PROFILE
// Prints average cycles per block for each A2-Lite stage since the last
// table. cyc/MAC divides a layer's cycles by its dilated-tap multiply-adds
// (kernel * 9 per frame), so it is comparable across kernel sizes.
static void ReportProfile(AppState &state) {
    const uint32_t blocks = state.profile_blocks;
    state.profile_blocks = 0;
    if (blocks == 0)
        return;

    // Average cycles per block since the last table, from a running counter.
    const auto take = [blocks](volatile uint32_t &counter, uint32_t &mark) {
        const uint32_t now = counter;
        const uint32_t delta = now - mark;
        mark = now;
        return delta / blocks;
    };

    // Table header and the input stage.
    const uint32_t input = take(a2_lite::profile::input_cycles, state.input_mark);
    uint32_t total = input;
    seed.PrintLine("=== A2-Lite cycles/block over %lu blocks (budget %lu cycles) ===", static_cast<unsigned long>(blocks), static_cast<unsigned long>(daisy::System::GetSysClkFreq() / 1000000 * kBlockBudgetUs));
    seed.PrintLine("  input     %6lu", static_cast<unsigned long>(input));

    // One row per layer, with cycles per multiply-add.
    for (int i = 0; i < a2_lite::kLayers; ++i) {
        const uint32_t cycles = take(a2_lite::profile::layer_cycles[i], state.layer_marks[i]);
        total += cycles;
        const uint32_t macs = static_cast<uint32_t>(a2_lite::kKernelSizes[i]) * a2_lite::kWeightsPerTap * NamAudio::kBlockSize;
        const uint32_t cyc_per_mac_x100 = cycles * 100 / macs;
        seed.PrintLine("  L%02d k%2d d%3d %6lu  %lu.%02lu cyc/MAC", i, a2_lite::kKernelSizes[i], a2_lite::kDilations[i], static_cast<unsigned long>(cycles), static_cast<unsigned long>(cyc_per_mac_x100 / 100), static_cast<unsigned long>(cyc_per_mac_x100 % 100));
    }

    // Head and total.
    const uint32_t head = take(a2_lite::profile::head_cycles, state.head_mark);
    total += head;
    seed.PrintLine("  head      %6lu", static_cast<unsigned long>(head));
    seed.PrintLine("  total     %6lu", static_cast<unsigned long>(total));
}
#endif

// Several lines, because libDaisy cuts a print off at 128 bytes.
static void PrintHeader() {
    seed.PrintLine("--- NAM A2-Lite | %lu-sample blocks @ 48 kHz | budget %lu us/block", static_cast<unsigned long>(NamAudio::kBlockSize), static_cast<unsigned long>(kBlockBudgetUs));
    seed.PrintLine("--- amps: 0=bypass 1=Twin65 2=AC30 3=JCM800 4=Princeton 5=Randall | C=cabinet EQ | + and - = volume");
    seed.PrintLine("--- effects: G=gate K=compressor O=Tube Screamer M=Big Muff H=chorus D=delay R=hall reverb S=spring reverb");
    seed.PrintLine("--- update: B=Daisy bootloader U=STM32 DFU");
}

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

    // Audio format: 48 kHz, 48-sample blocks.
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
#ifdef A2_LITE_PROFILE
    a2_lite::profile::EnableCycleCounter();
#endif

    // Route incoming USB bytes to the key handler.
    seed.usb_handle.SetReceiveCallback(OnUsbReceive, daisy::UsbHandle::FS_INTERNAL);
}

static void ApplyPendingAmpCommand(AppState &state) {
    // Do nothing unless the USB handler has recorded a new command.
    const uint32_t command = requested_amp.load(std::memory_order_relaxed);
    if (command == state.current_command)
        return;

    // Pause processing before changing the model or its state. Construction
    // and prewarming may allocate and take longer than an audio block.
    PauseProcessing();

    // Command 0 is bypass; anything else loads that amp.
    bypass = command == 0;
    if (!bypass) {
        state.selected_amp = static_cast<AmpId>(command);
        state.model_ready = audio.LoadAmpModel(state.selected_amp);
        state.uploaded = false;
    }
    state.current_command = command;

    // Resume audio and report the result.
    ResumeProcessing();
    if (bypass)
        seed.PrintLine(">>> bypass");
    else
        seed.PrintLine(">>> %s %s", AmpName(state.selected_amp), state.model_ready ? "loaded" : "FAILED to load");
}

static void ApplyPendingCabinetCommand() {
    // Do nothing unless the USB handler has asked for a toggle. The request
    // is a flag rather than a target state because each amp load resets the
    // cabinet to that amp's default.
    if (!cabinet_toggle_requested.exchange(false, std::memory_order_relaxed))
        return;

    // Pause processing so the callback never sees the filter mid-reset.
    const bool enabled = !audio.CabinetEnabled();
    PauseProcessing();
    audio.SetCabinet(enabled);
    ResumeProcessing();
    seed.PrintLine(">>> cabinet EQ %s", enabled ? "on" : "off");
}

// Turns the volume for the '+' and '-' keys, 3 dB a press and never above full.
// A connected touchscreen sets it again every 5 s.
static void ApplyVolumeKeys() {
    const int32_t steps = volume_steps.exchange(0, std::memory_order_relaxed);
    if (steps == 0)
        return;

    // 10^(3/20), once per press. A muted touchscreen stays muted.
    float gain = master_target.load(std::memory_order_relaxed);
    for (int32_t i = 0; i < std::abs(steps); ++i)
        gain = steps > 0 ? gain * 1.412538f : gain / 1.412538f;
    if (gain > 0.0f)
        gain = std::clamp(gain, 0.001f, 1.0f);
    master_target.store(gain, std::memory_order_relaxed);
    seed.PrintLine(">>> volume %lu%%", static_cast<unsigned long>(gain * 100.0f + 0.5f));
}

// Prints the supply and headphone jack state at startup and when either
// changes, and the supply every second while +5V is too low to play.
static void ReportBoard(AppState &state) {
    const bool supply = supply_good.load(std::memory_order_relaxed);
    const bool headphones = headphones_in.load(std::memory_order_relaxed);
    const bool supply_changed = !state.board_reported || supply != state.reported_supply;
    const bool headphones_changed = headphones != state.reported_headphones;

    // Remember what is about to be printed.
    state.board_reported = true;
    state.reported_supply = supply;
    state.reported_headphones = headphones;

    // While +5V is low nothing plays, whatever is plugged in.
    const float volts = seed.adc.GetFloat(0) * rev2::kAdcReferenceVolts * rev2::kSupplyPerSense;
    const auto millivolts = static_cast<unsigned long>(volts * 1000.0f + 0.5f);
    if (!supply) {
        seed.PrintLine(">>> +5V LOW (%lu mV): headphone and speaker outputs muted", millivolts);
        return;
    }

    // Say where the sound goes whenever that may have changed.
    if (supply_changed)
        seed.PrintLine(">>> +5V good (%lu mV)", millivolts);
    if (supply_changed || headphones_changed)
        seed.PrintLine(headphones ? ">>> headphones plugged in (J4): speaker output (J5) muted" : ">>> no headphones plugged in (J4): speaker output (J5) on");
}

static void ReportStatus(AppState &state) {
    // Report once per second.
    const uint32_t now_ms = daisy::System::GetNow();
    if (now_ms - state.last_report_ms < 1000)
        return;

    // Toggle the LED, and print the header every 20 status lines.
    state.last_report_ms = now_ms;
    state.led_on = !state.led_on;
    seed.SetLed(state.led_on);
    if (state.report_count++ % 20 == 0)
        PrintHeader();

    // Read and reset the counters the audio callback has been filling.
    const uint32_t callbacks = audio_callbacks.exchange(0);
    const uint32_t max_us = max_callback_us.exchange(0);
    const uint32_t total_us = total_callback_us.exchange(0);
    const uint32_t overrun_count = overruns.exchange(0);

    // Turn them into averages, percentages of the budget, and headroom.
    const uint32_t avg_us = callbacks ? total_us / callbacks : 0;
    const uint32_t avg_pct = avg_us * 100 / kBlockBudgetUs;
    const uint32_t peak_pct = max_us * 100 / kBlockBudgetUs;
    const int32_t headroom_us = static_cast<int32_t>(kBlockBudgetUs) - static_cast<int32_t>(max_us);
    const bool active = !bypass && state.model_ready;
    state.last_avg_us = avg_us;
    state.last_max_us = max_us;
    state.total_overruns += overrun_count;

    // Print the status line.
    const char *mode = bypass ? "bypass" : (state.model_ready ? "active" : "failed");
    const char *cabinet = !active ? "-" : audio.CabinetEnabled() ? "on" : "off";
    seed.PrintLine("[%-6s %-18s]  cab %-3s  avg %3lu%% (%4lu us)  peak %3lu%% (%4lu us)  headroom %5ld us  blocks %4lu  overruns %lu", mode, active ? (state.uploaded ? "SD profile" : AmpName(state.selected_amp)) : "-", cabinet, static_cast<unsigned long>(avg_pct), static_cast<unsigned long>(avg_us), static_cast<unsigned long>(peak_pct), static_cast<unsigned long>(max_us), static_cast<long>(headroom_us), static_cast<unsigned long>(callbacks), static_cast<unsigned long>(overrun_count));
    if (overrun_count)
        seed.PrintLine(">>> OVERRUN: %lu audio blocks took longer than %lu us", static_cast<unsigned long>(overrun_count), static_cast<unsigned long>(kBlockBudgetUs));
    ReportBoard(state);

    // An allocation in the callback is a bug; hwtest fails a run that shows one.
    if (const uint32_t allocations = callback_allocations.exchange(0))
        seed.PrintLine("ERROR: %lu allocations in the audio callback", static_cast<unsigned long>(allocations));
#ifdef A2_LITE_PROFILE
    state.profile_blocks += callbacks;
    if (state.report_count % 5 == 0)
        ReportProfile(state);
#endif
}

// Switches to an SD profile the touchscreen selected.
static void ApplyPendingUpload(AppState &state) {
    touchscreen_link::Profile profile;
    if (!touchscreen_link::TakeSelectedProfile(profile))
        return;

    // The touchscreen resends its whole state every 5 s: don't reload a model that's running.
    if (state.uploaded && state.uploaded_hash == profile.hash && !bypass && state.model_ready)
        return;

    // Pause, swap the weights the engine reads, and build the model on them.
    PauseProcessing();
    memcpy(upload_running, profile.weights, sizeof(upload_running));
    bypass = false;
    state.model_ready = audio.LoadUploadedModel(upload_running);
    state.uploaded = true;
    state.uploaded_hash = profile.hash;
    state.current_command = kUploadedCommand;
    requested_amp.store(kUploadedCommand, std::memory_order_relaxed);

    // Resume audio and report the result.
    ResumeProcessing();
    seed.PrintLine(">>> SD profile %08lx %s", static_cast<unsigned long>(state.uploaded_hash), state.model_ready ? "loaded" : "FAILED to load");
}

// Console keys, for bench tests without the touchscreen: each toggles one effect at the
// touchscreen's default settings for that model.
static void ApplyFxKey() {
    const char key = fx_key.exchange(0, std::memory_order_relaxed);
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
        const bool on = !(rig.On(k.fx) && rig.Model(k.fx) == k.model);
        rig.SetFx(k.fx, on, k.model);
        for (int i = 0; i < fx::kMaxKnobs; ++i)
            rig.SetParam(static_cast<uint16_t>(k.fx << 8 | i), k.knobs[i]);
        seed.PrintLine(">>> effect: %s %s", k.name, on ? "on" : "off");
    }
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

static void SendTelemetry(const AppState &state) {
    touchscreen_link::Status status;
    status.cpu_avg_x10 = state.last_avg_us * 1000 / kBlockBudgetUs;
    status.cpu_peak_x10 = state.last_max_us * 1000 / kBlockBudgetUs;
    status.overruns = state.total_overruns;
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
    while (audio_callbacks.load(std::memory_order_relaxed) == 0) {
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
    InitTouchscreenLink();

    // Load the default amp and start audio.
    AppState state;
    state.model_ready = audio.LoadAmpModel(state.selected_amp);
    StartAudioAndWatchdog();
    state.last_report_ms = daisy::System::GetNow();

    // Audio runs in the callback; this loop handles commands and reporting.
    while (true) {
        EnterBootloaderIfRequested();
        ApplyPendingAmpCommand(state);
        ApplyPendingCabinetCommand();
        ApplyVolumeKeys();
        ApplyFxKey();
        touchscreen_link::Poll();
        ApplyPendingUpload(state);
        ReportStatus(state);
        SendTelemetry(state);
        seed.DelayMs(1);
    }
}
