#include "audio_engine.h"
#include "audio/aux_input.h"
#include "audio/nam_audio.h"
#include "board/battery_sense.h"
#include "board/board_io.h"
#include "board/debounce.h"
#include "board/headphone_amp.h"
#include "board/output_stage.h"
#include "board/rev2.h"
#include "board/supply_gate.h"
#include "board/watchdog.h"
#include "diagnostics.h"
#include "link/touchscreen_link.h"
#include "models/a2_lite.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace audio_engine {
static daisy::DaisySeed *seed = nullptr;
static bool started = false;

static NamAudio audio;
static_assert(static_cast<double>(fx::kSampleRate) == NamAudio::kSampleRate, "The effects are built for another sample rate");
// Only changed while processing is paused.
static bool bypass = false;

static std::atomic<float> master_target{1.0f};
static_assert(touchscreen_link::kDefaultAuxGain * AuxInput::kMakeupGain < 7.943282f, "Over 18 dB, a 2 Vrms AUX source clips at the default volume");
static std::atomic<float> aux_target{touchscreen_link::kDefaultAuxGain};
static AuxInput aux_input(touchscreen_link::kDefaultAuxGain);
static_assert(std::atomic<float>::is_always_lock_free, "Audio atomics must be lock-free");

// A2Lite keeps pointers into these weights, so change only while paused.
static float upload_running[A2Lite::kWeights];

// The delay reads one line, so the slow SDRAM will do. The reverb reads 12 every
// sample, which took 76 us a block from the SDRAM and 36 us from the DTCM, so it
// shares the DTCM with the stack.
static float DSY_SDRAM_BSS delay_mem[fx::Delay::kMemFloats];
static float DTCM_MEM_SECTION reverb_mem[fx::Reverb::kMemFloats];
static float chorus_mem[fx::Chorus::kMemFloats];
static fx::Rig rig;

static daisy::GPIO headphone_pin;
static daisy::GPIO speaker_pin;
static SupplyGate supply_gate;
static BatterySense battery_sense;
// Assumed in until HP_DETECT reads high for 20 ms, preventing a speaker blip at power-up.
static Debounce headphone_detect(20, true);
static_assert(NamAudio::kBlockSize * 1000 == NamAudio::kSampleRate, "Blocks must last 1 ms");
static OutputStage output_stage;
static std::atomic<bool> supply_good{false};
static std::atomic<bool> headphones_in{true};
static std::atomic<float> battery_volts{0.0f};
static std::atomic<float> speaker_level{0.0f};
static std::atomic<bool> watchdog_running{false};
static std::atomic<bool> pause_requested{false};
static std::atomic<bool> processing_paused{false};
static_assert(std::atomic<bool>::is_always_lock_free, "Audio atomics must be lock-free");

enum AdcChannel : uint8_t { kSupplyChannel, kBatteryChannel, kAdcChannelCount };
static uint32_t ticks_per_us = 1;

// Returns the gain it ended on.
static float ApplyMasterAndMeasure(const float *in, float *out, size_t frame_count) {
    static float master_gain = 1.0f;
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
    return target;
}

// AUX is mixed in last, so backing tracks bypass the amp and effects.
static void ProcessChain(const float *guitar, const float *aux, float *mix, float *scratch, size_t n) {
    // The IN meter needs the input as it came.
    float pre[NamAudio::kBlockSize];
    std::copy(guitar, guitar + n, pre);
    rig.ProcessPre(pre, n);
    audio.Process(pre, mix, scratch, n, bypass);
    rig.ProcessPost(mix, n);
    aux_input.MixInto(mix, aux, n, aux_target.load(std::memory_order_relaxed));
}

static void AudioCallback(daisy::AudioHandle::InputBuffer input_channels, daisy::AudioHandle::OutputBuffer output_channels, size_t frame_count) {
    // GetUs() wraps every ~17.9 s (2^32 ticks at 240 MHz), so subtracting two GetUs() values across
    // the wrap yields garbage. Tick subtraction is exact modulo 2^32.
    const uint32_t start_tick = daisy::System::GetTick();
    diagnostics::EnterAudioCallback();

    // Only here: if this callback stops, the watchdog resets the board, which
    // silences both outputs.
    if (watchdog_running.load(std::memory_order_acquire))
        watchdog::Feed();

    const bool powered = supply_gate.Update(seed->adc.GetFloat(kSupplyChannel) * rev2::kAdcReferenceVolts);
    const bool headphones = headphone_detect.Update(!headphone_pin.Read());
    supply_good.store(powered, std::memory_order_relaxed);
    headphones_in.store(headphones, std::memory_order_relaxed);
    battery_sense.Update(seed->adc.GetFloat(kBatteryChannel) * rev2::kAdcReferenceVolts);
    const float battery = battery_sense.SenseVolts() * rev2::kBatteryPerSense;
    battery_volts.store(battery, std::memory_order_relaxed);
    const board_io::Outputs outputs = board_io::Update(powered, battery);
    speaker_level.store(outputs.speaker_gain, std::memory_order_relaxed);

    const bool pause = pause_requested.load(std::memory_order_acquire);
    const bool paused = pause && output_stage.Silent();
    processing_paused.store(paused, std::memory_order_release);

    const size_t n = frame_count < NamAudio::kBlockSize ? frame_count : NamAudio::kBlockSize;
    touchscreen_link::FeedTuner(input_channels[0], n);
    if (paused)
        std::fill(output_channels[0], output_channels[0] + frame_count, 0.0f);
    else
        ProcessChain(input_channels[0], input_channels[1], output_channels[0], output_channels[1], n);
    const float volume = ApplyMasterAndMeasure(input_channels[0], output_channels[0], frame_count);

    OutputStage::Controls controls;
    controls.powered = powered;
    controls.speaker_on = !headphones && outputs.speaker_ready;
    controls.line_on = outputs.line_gain > 0.0f && (headphones || outputs.speaker_faulted);
    controls.play = !pause;
    controls.speaker_gain = outputs.speaker_gain;
    controls.line_gain = outputs.line_gain;
    controls.headphone_makeup = HeadphoneMakeup(outputs.headphone_gain, volume);
    output_stage.Process(output_channels[0], output_channels[0], output_channels[1], frame_count, controls);
    speaker_pin.Write(output_stage.SpeakerEnabled());

    const uint32_t elapsed_ticks = daisy::System::GetTick() - start_tick;
    diagnostics::LeaveAudioCallback(elapsed_ticks / ticks_per_us);
}

void Init(daisy::DaisySeed &daisy_seed) {
    seed = &daisy_seed;
    ticks_per_us = daisy::System::GetTickFreq() / 1000000;

    speaker_pin.Init(rev2::kSpeakerEnable, daisy::GPIO::Mode::OUTPUT);
    speaker_pin.Write(false);
    headphone_pin.Init(rev2::kHeadphoneDetect, daisy::GPIO::Mode::INPUT, daisy::GPIO::Pull::PULLUP);
    board_io::Init();

    static_assert(NamAudio::kSampleRate == 48000.0, "The codec is set to 48 kHz below");
    seed->SetAudioSampleRate(daisy::SaiHandle::Config::SampleRate::SAI_48KHZ);
    seed->SetAudioBlockSize(NamAudio::kBlockSize);

    // Read both continuously in the background: the slowest sampling for 5V_SENSE's 50k source, and
    // little enough oversampling that the reading is new every audio block (libDaisy's default would
    // take 2 ms or more). BATT_SENSE's capacitor allows a fast sample, which keeps it that way.
    daisy::AdcChannelConfig inputs[kAdcChannelCount];
    inputs[kSupplyChannel].InitSingle(rev2::kSupplySense, daisy::AdcChannelConfig::SPEED_810CYCLES_5);
    inputs[kBatteryChannel].InitSingle(rev2::kBatterySense, daisy::AdcChannelConfig::SPEED_64CYCLES_5);
    seed->adc.Init(inputs, kAdcChannelCount, daisy::AdcHandle::OVS_4);
    seed->adc.Start();

    rig.Init(delay_mem, reverb_mem, chorus_mem);
}

bool Start() {
    started = true;
    seed->StartAudio(AudioCallback);
    const uint32_t start_ms = daisy::System::GetNow();
    while (!diagnostics::AudioCallbackRunning()) {
        if (daisy::System::GetNow() - start_ms > 100)
            return false;
    }
    watchdog::Start();
    watchdog_running.store(true, std::memory_order_release);
    return true;
}

// Audio itself keeps running, because stopping it would let the watchdog reset the board. Without a
// running callback the wait times out after 200 ms, and there is nothing to race with.
void Pause() {
    if (!started)
        return;
    pause_requested.store(true, std::memory_order_release);
    const uint32_t start_ms = daisy::System::GetNow();
    while (!processing_paused.load(std::memory_order_acquire) && daisy::System::GetNow() - start_ms < 200) {
    }
}

static void Resume() { pause_requested.store(false, std::memory_order_release); }

bool LoadAmp(AmpId amp) {
    Pause();
    bypass = false;
    const bool ready = audio.LoadAmpModel(amp);
    Resume();
    return ready;
}

bool LoadUploaded(const float *weights) {
    Pause();
    memcpy(upload_running, weights, sizeof(upload_running));
    bypass = false;
    const bool ready = audio.LoadUploadedModel(upload_running);
    Resume();
    return ready;
}

void EnterBypass() {
    Pause();
    bypass = true;
    Resume();
}

void SetCabinet(bool enabled) {
    Pause();
    audio.SetCabinet(enabled);
    Resume();
}

bool CabinetEnabled() { return audio.CabinetEnabled(); }

void SetMasterGain(float gain) { master_target.store(gain, std::memory_order_relaxed); }
float MasterGain() { return master_target.load(std::memory_order_relaxed); }
void SetAuxGain(float gain) { aux_target.store(gain, std::memory_order_relaxed); }

void PollBoard() { board_io::Poll(MasterGain()); }
void ResetSpeaker() { board_io::ResetSpeaker(); }

fx::Rig &Effects() { return rig; }

BoardStatus ReadBoard() {
    BoardStatus board;
    board.supply_good = supply_good.load(std::memory_order_relaxed);
    board.headphones_in = headphones_in.load(std::memory_order_relaxed);
    board.supply_volts = seed->adc.GetFloat(kSupplyChannel) * rev2::kAdcReferenceVolts * rev2::kSupplyPerSense;
    board.battery_volts = battery_volts.load(std::memory_order_relaxed);
    board.speaker_level = speaker_level.load(std::memory_order_relaxed);
    board.speaker_fault = board_io::SpeakerFault();
    board.headphone_amp_failed = board_io::HeadphoneAmpFailed();
    return board;
}
}
