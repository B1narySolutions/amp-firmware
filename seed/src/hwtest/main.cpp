// Plays and records for the host suite in hwtest/, which does all the analysis.
//
// Protocol: newline-terminated text commands, one reply line each.
//   id              HWTEST proto=2 ... (audio board, Daisy version, rates, limits, SDRAM check, +5V)
//   put <frames>    then frames * 2 float32 (L, R interleaved, little-endian)
//                   as raw bytes; replies OK put <frames> crc=<crc32>.
//                   After more than 1 s without data it is abandoned, with no reply, and the
//                   bytes after that are commands again; run then needs a new put
//   run <frames>    plays the first frames of the stimulus, records both inputs;
//                   refuses, or stops, while +5V is low
//   sense <blocks>  records +5V in volts and headphones in (1 or 0) once a block
//   load <percent>  busy-waits each callback to that share of the budget
// run and sense reply with a DATA line, the raw float32 recording and an END line. Errors reply ERR
// <reason>. A 'B' byte reboots into the Daisy bootloader.
#include "audio/audio_format.h"
#include "board/board_io.h"
#include "board/rev2.h"
#include "board/supply_gate.h"
#include "board/watchdog.h"
#include "daisy_seed.h"
#include "hwtest/callback_timing.h"
#include "hwtest/capture.h"
#include "hwtest/command_receiver.h"
#include "hwtest/crc32.h"
#include "hwtest/memory_test.h"
#include "hwtest/synthetic_load.h"
#include "hwtest/usb_port.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <string_view>

static constexpr uint32_t kProtocolVersion = 2;
static constexpr uint32_t kSampleRate = static_cast<uint32_t>(audio_format::kSampleRate);
static_assert(audio_format::kBlockBudgetUs == 1000, "SupplyGate needs 1 ms blocks");
// 20 s of stereo float32 is 7.7 MB per buffer; the SDRAM holds 64 MB.
static constexpr uint32_t kMaxFrames = 20 * kSampleRate;
static constexpr size_t kBufferSize = kMaxFrames * Capture::kChannels;

// Only the CPU touches SDRAM: the USB FS core copies through
// its FIFO and the audio DMA uses libDaisy's own buffers.
DSY_SDRAM_BSS static std::array<float, 2 * kBufferSize> sdram;
static constexpr std::span<float> stimulus = std::span(sdram).first<kBufferSize>();
static constexpr std::span<float> recording = std::span(sdram).last<kBufferSize>();

static daisy::DaisySeed seed;
static Capture capture;
static CommandReceiver receiver(stimulus);
static CallbackTiming timing;
static SyntheticLoad synthetic_load;
static uint32_t ticks_per_us = 1;
static std::atomic<bool> watchdog_running{false};

// The audio callback's.
static SupplyGate supply_gate;

// The main loop's.
static std::optional<size_t> bad_sdram_word;

static float SenseVolts() { return seed.adc.GetFloat(0) * rev2::kAdcReferenceVolts; }
static uint32_t SupplyMillivolts() { return static_cast<uint32_t>(SenseVolts() * rev2::kSupplyPerSense * 1000.0f); }

static BoardReading UpdateBoard() {
    const float sense_volts = SenseVolts();
    const bool powered = supply_gate.Update(sense_volts);
    board_io::Update(powered, 0.0f);
    board_io::MuteSpeaker(true);
    return {powered, sense_volts * rev2::kSupplyPerSense, board_io::HeadphonesIn()};
}

static void AudioCallback(daisy::AudioHandle::InputBuffer in, daisy::AudioHandle::OutputBuffer out, size_t frame_count) {
    const uint32_t start_tick = daisy::System::GetTick();

    // Only here: a hang would otherwise loop the last block at full level and
    // stop the +5V check, so the watchdog resets the board into silence.
    if (watchdog_running.load(std::memory_order_acquire))
        watchdog::Feed();

    capture.Process(in, out, frame_count, UpdateBoard());
    synthetic_load.Run(start_tick, ticks_per_us);
    timing.Record((daisy::System::GetTick() - start_tick) / ticks_per_us);
}

static void OnUsbReceive(uint8_t *data, uint32_t *byte_count) { receiver.Receive({data, *byte_count}, capture.Current() == Capture::State::Idle, daisy::System::GetNow()); }

// Waits for the capture to end and leaves it idle. Running means it timed out.
static Capture::State FinishCapture(uint32_t expected_ms) {
    const uint32_t start_ms = daisy::System::GetNow();
    while (capture.Current() == Capture::State::Running && daisy::System::GetNow() - start_ms <= expected_ms + 2000) {
    }
    const Capture::State state = capture.Current();
    capture.Stop();
    return state;
}

static void SendRecording(const char *kind, uint32_t frames, uint32_t expected_ms) {
    switch (FinishCapture(expected_ms)) {
    case Capture::State::Done:
        break;
    case Capture::State::SupplyLost:
        usb_port::PrintLine("ERR +5V is low (%lu mV), so the outputs are silent: power the board, not only the Daisy's USB", SupplyMillivolts());
        return;
    default:
        usb_port::PrintLine("ERR capture timed out: is audio running?");
        return;
    }

    const auto data = std::as_bytes(recording.first(frames * Capture::kChannels));
    usb_port::PrintLine("DATA kind=%s frames=%lu channels=%u bytes=%u crc=%08lx callbacks=%lu max_us=%lu overruns=%lu load=%lu", kind, frames, Capture::kChannels, data.size(), Crc32(data), timing.Callbacks(), timing.MaxUs(), timing.Overruns(), synthetic_load.Percent());
    usb_port::Send(data);
    usb_port::PrintLine("END");
}

static void Identify() {
    const long bad_word = bad_sdram_word ? static_cast<long>(*bad_sdram_word) : -1;
    usb_port::PrintLine("HWTEST proto=%lu audio_board=%s board=%d sr=%lu block=%u maxframes=%lu sdram=%s sdram_fail_word=%ld sysclk_mhz=%lu supply_mv=%lu", kProtocolVersion, board_io::kBoardName, static_cast<int>(seed.CheckBoardVersion()), kSampleRate, audio_format::kBlockSize, kMaxFrames, bad_sdram_word ? "FAIL" : "ok", bad_word, daisy::System::GetSysClkFreq() / 1000000, SupplyMillivolts());
}

static void SetLoad(uint32_t percent) {
    synthetic_load.SetPercent(percent);
    usb_port::PrintLine("OK load %lu", synthetic_load.Percent());
}

static void Run(uint32_t frames) {
    const uint32_t stimulus_frames = receiver.StimulusFrames();
    if (frames == 0 || frames > stimulus_frames) {
        usb_port::PrintLine("ERR run %lu: only %lu frames uploaded", frames, stimulus_frames);
        return;
    }
    timing.Reset();
    capture.StartAudio(stimulus.data(), recording.data(), frames);
    SendRecording("audio", frames, frames / (kSampleRate / 1000));
}

static void Sense(uint32_t blocks) {
    if (blocks == 0 || blocks > kMaxFrames) {
        usb_port::PrintLine("ERR sense %lu: out of range", blocks);
        return;
    }
    timing.Reset();
    capture.StartSense(recording.data(), blocks);
    SendRecording("sense", blocks, blocks);
}

static void HandleCommand(const char *line) {
    char word[16] = {};
    uint32_t argument = 0;
    const int fields = sscanf(line, "%15s %lu", word, &argument);
    const std::string_view name(word);

    if (fields < 1)
        usb_port::PrintLine("ERR empty command");
    else if (name == "id")
        Identify();
    else if (name == "load" && fields == 2)
        SetLoad(argument);
    else if (name == "run" && fields == 2)
        Run(argument);
    else if (name == "sense" && fields == 2)
        Sense(argument);
    else
        usb_port::PrintLine("ERR unknown command: %s", line);
}

static void PollUsb() {
    if (receiver.BootloaderRequested()) {
        // Audio keeps running, silent, because stopping it would let the
        // watchdog reset back into this firmware first.
        daisy::System::Delay(50);
        daisy::System::ResetToBootloader(daisy::System::BootloaderMode::DAISY_INFINITE_TIMEOUT);
    }

    if (const auto frames = receiver.TakeUpload()) {
        const auto data = std::as_bytes(stimulus.first(*frames * Capture::kChannels));
        usb_port::PrintLine("OK put %lu crc=%08lx", *frames, Crc32(data));
    }
    if (receiver.TakeUploadRejection())
        usb_port::PrintLine("ERR put: frames must be 1 to %lu, with no capture running", kMaxFrames);

    if (const char *command = receiver.Command()) {
        HandleCommand(command);
        receiver.FinishCommand();
    }
}

// Fast, to tell this firmware apart from the main one.
static void BlinkLed() {
    static uint32_t last_blink_ms = 0;
    static bool led_on = false;
    const uint32_t now_ms = daisy::System::GetNow();
    if (now_ms - last_blink_ms < 100)
        return;
    last_blink_ms = now_ms;
    led_on = !led_on;
    seed.SetLed(led_on);
}

static void StartSupplySense() {
    // As in audio_engine.cpp: slow sampling for the 50k source, and a new reading every block.
    daisy::AdcChannelConfig supply;
    supply.InitSingle(rev2::kSupplySense, daisy::AdcChannelConfig::SPEED_810CYCLES_5);
    seed.adc.Init(&supply, 1, daisy::AdcHandle::OVS_4);
    seed.adc.Start();
}

static void StartAudio() {
    seed.StartAudio(AudioCallback);
    const uint32_t start_ms = daisy::System::GetNow();
    while (timing.Callbacks() == 0 && daisy::System::GetNow() - start_ms < 100) {
    }
    // Without a running callback nothing could play, or feed the watchdog.
    if (timing.Callbacks() > 0) {
        watchdog::Start();
        watchdog_running.store(true, std::memory_order_release);
    }
}

int main() {
    seed.Init(true);
    ticks_per_us = daisy::System::GetTickFreq() / 1000000;
    seed.SetAudioSampleRate(daisy::SaiHandle::Config::SampleRate::SAI_48KHZ);
    seed.SetAudioBlockSize(audio_format::kBlockSize);

    board_io::Init();
    StartSupplySense();
    bad_sdram_word = FindBadWord(sdram);
    usb_port::Init(seed.usb_handle, OnUsbReceive);
    StartAudio();

    while (true) {
        board_io::Poll(1.0f);
        PollUsb();
        BlinkLed();
    }
}
