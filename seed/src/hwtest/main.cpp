// Plays and records for the host suite in hwtest/, which does all the analysis.
//
// Protocol: newline-terminated text commands, one reply line each.
//   id              HWTEST proto=2 ... (audio board, Daisy version, rates, limits, SDRAM check, +5V)
//   put <frames>    then frames * 2 float32 (L, R interleaved, little-endian)
//                   as raw bytes; replies OK put <frames> crc=<crc32>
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
#include "hwtest/capture.h"
#include "usbd_cdc.h"
#include <array>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" USBD_HandleTypeDef hUsbDeviceFS;

namespace {
constexpr uint32_t kProtocolVersion = 2;
constexpr uint32_t kSampleRate = static_cast<uint32_t>(audio_format::kSampleRate);
constexpr size_t kBlockSize = audio_format::kBlockSize;
constexpr uint32_t kBlockBudgetUs = kBlockSize * 1000000 / kSampleRate;
static_assert(kBlockSize * 1000 == kSampleRate, "SupplyGate needs 1 ms blocks");
constexpr size_t kChannels = Capture::kChannels;
// 20 s of stereo float32 is 7.7 MB per buffer; the SDRAM holds 64 MB.
constexpr size_t kMaxFrames = 20 * kSampleRate;
constexpr uint32_t kMaxLoadPercent = 95;

constexpr size_t kLoadTableSize = 4096;
constexpr std::array<float, kLoadTableSize> kLoadTable = [] {
    std::array<float, kLoadTableSize> table{};
    for (size_t i = 0; i < kLoadTableSize; ++i)
        table[i] = 1.0f / static_cast<float>(i + 1);
    return table;
}();
}

daisy::DaisySeed seed;

// Only the CPU touches SDRAM: the USB FS core copies through
// its FIFO and the audio DMA uses libDaisy's own buffers.
DSY_SDRAM_BSS static float stimulus[kMaxFrames * kChannels];
DSY_SDRAM_BSS static float recording[kMaxFrames * kChannels];

static Capture capture;
static SupplyGate supply_gate;
static daisy::GPIO headphone_pin;
static daisy::GPIO speaker_pin;
static std::atomic<bool> watchdog_running{false};
static std::atomic<uint32_t> load_percent{0};
static volatile float load_sink = 0.0f;

static std::atomic<uint32_t> callbacks{0};
static std::atomic<uint32_t> max_callback_us{0};
static std::atomic<uint32_t> overruns{0};
static uint32_t ticks_per_us = 1;

// Owned by the USB interrupt. A command line is handed to the main loop through command_ready; an
// upload writes straight into stimulus.
static char rx_line[64];
static size_t rx_length = 0;
static char command[sizeof(rx_line)];
static std::atomic<bool> command_ready{false};
static uint32_t upload_remaining = 0;
static uint32_t upload_position = 0;
static uint32_t upload_frames = 0;
static bool upload_discard = false;
static std::atomic<bool> upload_done{false};
static std::atomic<bool> upload_rejected{false};
static std::atomic<bool> bootloader_requested{false};
static uint32_t stimulus_frames = 0;

static float SenseVolts() { return seed.adc.GetFloat(0) * rev2::kAdcReferenceVolts; }
static uint32_t SupplyMillivolts() { return static_cast<uint32_t>(SenseVolts() * rev2::kSupplyPerSense * 1000.0f); }

static void RecordTiming(uint32_t elapsed_us) {
    // Only this callback writes it between captures.
    if (elapsed_us > max_callback_us.load(std::memory_order_relaxed))
        max_callback_us.store(elapsed_us, std::memory_order_relaxed);
    if (elapsed_us >= kBlockBudgetUs)
        overruns.fetch_add(1, std::memory_order_relaxed);
    callbacks.fetch_add(1, std::memory_order_relaxed);
}

static void RunSyntheticLoad(uint32_t start_tick) {
    const uint32_t percent = load_percent.load(std::memory_order_relaxed);
    if (percent == 0)
        return;

    const uint32_t target_ticks = percent * kBlockBudgetUs * ticks_per_us / 100;
    float sum = 0.0f;
    size_t index = 0;
    while (daisy::System::GetTick() - start_tick < target_ticks) {
        for (size_t k = 0; k < 64; ++k)
            sum += kLoadTable[index] * kLoadTable[(index + k * 67) % kLoadTableSize];
        index = (index + 1) % kLoadTableSize;
    }
    load_sink = sum;
}

void AudioCallback(daisy::AudioHandle::InputBuffer in, daisy::AudioHandle::OutputBuffer out, size_t frame_count) {
    const uint32_t start_tick = daisy::System::GetTick();

    // Only here: a hang would otherwise loop the last block at full level and
    // stop the +5V check, so the watchdog resets the board into silence.
    if (watchdog_running.load(std::memory_order_acquire))
        watchdog::Feed();

    const float sense_volts = SenseVolts();
    const bool powered = supply_gate.Update(sense_volts);
    board_io::Update(powered, 0.0f);
    const BoardReading board{powered, sense_volts * rev2::kSupplyPerSense, !headphone_pin.Read()};
    capture.Process(in, out, frame_count, board);

    RunSyntheticLoad(start_tick);
    RecordTiming((daisy::System::GetTick() - start_tick) / ticks_per_us);
}

// A refused upload still swallows its bytes, so they can't
// be read as commands (a stray 'B' would reboot the board).
static void BeginUpload(const char *argument) {
    const unsigned long frames = strtoul(argument, nullptr, 10);
    if (frames == 0 || frames > 100 * kMaxFrames) {
        upload_rejected.store(true, std::memory_order_relaxed);
        return;
    }
    upload_discard = frames > kMaxFrames || capture.Current() != Capture::State::Idle;
    upload_frames = static_cast<uint32_t>(frames);
    upload_position = 0;
    upload_remaining = upload_frames * kChannels * sizeof(float);
}

// USB interrupt: never blocks.
void OnUsbReceive(uint8_t *data, uint32_t *byte_count) {
    auto *stimulus_bytes = reinterpret_cast<uint8_t *>(stimulus);
    for (uint32_t i = 0; i < *byte_count; ++i) {
        const uint8_t byte = data[i];

        if (upload_remaining > 0) {
            if (!upload_discard)
                stimulus_bytes[upload_position++] = byte;
            if (--upload_remaining == 0)
                (upload_discard ? upload_rejected : upload_done).store(true, std::memory_order_release);
            continue;
        }

        // Commands are lowercase, so a capital B is always the reboot request.
        if (byte == 'B') {
            bootloader_requested.store(true, std::memory_order_relaxed);
            continue;
        }

        if (byte != '\n' && byte != '\r') {
            if (rx_length < sizeof(rx_line) - 1)
                rx_line[rx_length++] = static_cast<char>(byte);
            continue;
        }
        if (rx_length == 0)
            continue;
        rx_line[rx_length] = '\0';
        rx_length = 0;

        // An upload has to start here, before its first byte arrives.
        if (strncmp(rx_line, "put ", 4) == 0)
            BeginUpload(rx_line + 4);
        else if (!command_ready.load(std::memory_order_acquire)) {
            memcpy(command, rx_line, sizeof(command));
            command_ready.store(true, std::memory_order_release);
        }
    }
}

static bool WaitTxIdle(uint32_t timeout_ms) {
    const uint32_t start = daisy::System::GetNow();
    for (;;) {
        const auto *cdc = static_cast<USBD_CDC_HandleTypeDef *>(hUsbDeviceFS.pClassData);
        if (cdc == nullptr || cdc->TxState == 0)
            return cdc != nullptr;
        if (daisy::System::GetNow() - start > timeout_ms)
            return false;
    }
}

// 4000 is not a multiple of the 64-byte packet size, so
// every full chunk ends in a short packet the host sees.
static bool Send(const void *data, size_t size) {
    const auto *bytes = static_cast<const uint8_t *>(data);
    while (size > 0) {
        const size_t chunk = size < 4000 ? size : 4000;
        if (!WaitTxIdle(1000))
            return false;
        if (seed.usb_handle.TransmitInternal(const_cast<uint8_t *>(bytes), chunk) != daisy::UsbHandle::Result::OK)
            return false;
        bytes += chunk;
        size -= chunk;
    }
    return WaitTxIdle(1000);
}

// Integers only: nano.specs has no float printf.
static void Print(const char *format, ...) {
    static char line[192];
    va_list args;
    va_start(args, format);
    int length = vsnprintf(line, sizeof(line) - 1, format, args);
    va_end(args);
    if (length < 0)
        return;
    if (length > static_cast<int>(sizeof(line)) - 2)
        length = sizeof(line) - 2;
    line[length++] = '\n';
    Send(line, length);
}

// The same as zlib.crc32.
static uint32_t Crc32(const void *data, size_t size) {
    static uint32_t table[256];
    static bool table_ready = false;
    if (!table_ready) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t value = i;
            for (int bit = 0; bit < 8; ++bit)
                value = (value & 1) ? 0xEDB88320u ^ (value >> 1) : value >> 1;
            table[i] = value;
        }
        table_ready = true;
    }

    uint32_t crc = 0xFFFFFFFFu;
    const auto *bytes = static_cast<const uint8_t *>(data);
    for (size_t i = 0; i < size; ++i)
        crc = table[(crc ^ bytes[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

// Returns the first failing word index, or -1.
static int32_t TestSdram() {
    static_assert(sizeof(float) == sizeof(uint32_t));
    constexpr size_t kWords = kMaxFrames * kChannels;
    const std::array<uint32_t *, 2> buffers{reinterpret_cast<uint32_t *>(stimulus), reinterpret_cast<uint32_t *>(recording)};

    for (uint32_t pass = 0; pass < 2; ++pass) {
        const uint32_t flip = pass ? 0xFFFFFFFFu : 0u;
        for (size_t b = 0; b < buffers.size(); ++b)
            for (size_t i = 0; i < kWords; ++i)
                buffers[b][i] = (static_cast<uint32_t>(i) * 2654435761u + b) ^ flip;
        for (size_t b = 0; b < buffers.size(); ++b)
            for (size_t i = 0; i < kWords; ++i)
                if (buffers[b][i] != ((static_cast<uint32_t>(i) * 2654435761u + b) ^ flip))
                    return static_cast<int32_t>(b * kWords + i);
    }
    return -1;
}

static void SendCapture(const char *kind, uint32_t frame_count, uint32_t expected_ms) {
    const uint32_t start = daisy::System::GetNow();
    while (capture.Current() == Capture::State::Running) {
        if (daisy::System::GetNow() - start > expected_ms + 2000) {
            capture.Stop();
            Print("ERR capture timed out: is audio running?");
            return;
        }
    }
    const bool supply_lost = capture.Current() == Capture::State::SupplyLost;
    capture.Stop();
    if (supply_lost) {
        Print("ERR +5V is low (%lu mV), so the outputs are silent: power the board, not only the Daisy's USB", static_cast<unsigned long>(SupplyMillivolts()));
        return;
    }

    const size_t bytes = frame_count * kChannels * sizeof(float);
    Print("DATA kind=%s frames=%lu channels=%u bytes=%lu crc=%08lx callbacks=%lu max_us=%lu overruns=%lu load=%lu", kind, static_cast<unsigned long>(frame_count), static_cast<unsigned>(kChannels), static_cast<unsigned long>(bytes), static_cast<unsigned long>(Crc32(recording, bytes)), static_cast<unsigned long>(callbacks.load()), static_cast<unsigned long>(max_callback_us.load()), static_cast<unsigned long>(overruns.load()), static_cast<unsigned long>(load_percent.load()));
    Send(recording, bytes);
    Print("END");
}

static void ResetTiming() {
    callbacks.store(0, std::memory_order_relaxed);
    max_callback_us.store(0, std::memory_order_relaxed);
    overruns.store(0, std::memory_order_relaxed);
}

static void HandleCommand(const char *line, int32_t sdram_failure) {
    char word[16] = {};
    unsigned long argument = 0;
    const int fields = sscanf(line, "%15s %lu", word, &argument);
    if (fields < 1) {
        Print("ERR empty command");
        return;
    }

    if (strcmp(word, "id") == 0) {
        Print("HWTEST proto=%lu audio_board=%s board=%d sr=%lu block=%u maxframes=%lu sdram=%s sdram_fail_word=%ld sysclk_mhz=%lu supply_mv=%lu", static_cast<unsigned long>(kProtocolVersion), board_io::kBoardName, static_cast<int>(seed.CheckBoardVersion()), static_cast<unsigned long>(kSampleRate), static_cast<unsigned>(kBlockSize), static_cast<unsigned long>(kMaxFrames), sdram_failure < 0 ? "ok" : "FAIL", static_cast<long>(sdram_failure), static_cast<unsigned long>(daisy::System::GetSysClkFreq() / 1000000), static_cast<unsigned long>(SupplyMillivolts()));
    } else if (strcmp(word, "load") == 0 && fields == 2) {
        load_percent.store(argument > kMaxLoadPercent ? kMaxLoadPercent : argument, std::memory_order_relaxed);
        Print("OK load %lu", static_cast<unsigned long>(load_percent.load()));
    } else if (strcmp(word, "run") == 0 && fields == 2) {
        if (argument == 0 || argument > stimulus_frames)
            Print("ERR run %lu: only %lu frames uploaded", argument, static_cast<unsigned long>(stimulus_frames));
        else {
            ResetTiming();
            capture.StartAudio(stimulus, recording, argument);
            SendCapture("audio", static_cast<uint32_t>(argument), argument / (kSampleRate / 1000));
        }
    } else if (strcmp(word, "sense") == 0 && fields == 2) {
        if (argument == 0 || argument > kMaxFrames)
            Print("ERR sense %lu: out of range", argument);
        else {
            ResetTiming();
            capture.StartSense(recording, argument);
            SendCapture("sense", static_cast<uint32_t>(argument), argument);
        }
    } else {
        Print("ERR unknown command: %s", line);
    }
}

int main() {
    seed.Init(true);
    ticks_per_us = daisy::System::GetTickFreq() / 1000000;
    seed.SetAudioSampleRate(daisy::SaiHandle::Config::SampleRate::SAI_48KHZ);
    seed.SetAudioBlockSize(kBlockSize);

    // Low mutes the speaker amp for as long as the test firmware runs.
    speaker_pin.Init(rev2::kSpeakerEnable, daisy::GPIO::Mode::OUTPUT);
    speaker_pin.Write(false);
    headphone_pin.Init(rev2::kHeadphoneDetect, daisy::GPIO::Mode::INPUT, daisy::GPIO::Pull::PULLUP);
    board_io::Init();

    // As in audio_engine.cpp: slow sampling for the 50k source, and a new reading every block.
    daisy::AdcChannelConfig supply;
    supply.InitSingle(rev2::kSupplySense, daisy::AdcChannelConfig::SPEED_810CYCLES_5);
    seed.adc.Init(&supply, 1, daisy::AdcHandle::OVS_4);
    seed.adc.Start();

    const int32_t sdram_failure = TestSdram();

    // Without libDaisy's logger, whose buffering could reorder text and binary data.
    seed.usb_handle.Init(daisy::UsbHandle::FS_INTERNAL);
    seed.usb_handle.SetReceiveCallback(OnUsbReceive, daisy::UsbHandle::FS_INTERNAL);
    seed.StartAudio(AudioCallback);
    const uint32_t audio_start_ms = daisy::System::GetNow();
    while (callbacks.load(std::memory_order_relaxed) == 0 && daisy::System::GetNow() - audio_start_ms < 100) {
    }
    // Without a running callback nothing could play, or feed the watchdog.
    if (callbacks.load(std::memory_order_relaxed) > 0) {
        watchdog::Start();
        watchdog_running.store(true, std::memory_order_release);
    }

    uint32_t last_blink_ms = 0;
    bool led_on = false;
    while (true) {
        board_io::Poll(1.0f);

        if (bootloader_requested.load(std::memory_order_relaxed)) {
            // Audio keeps running, silent, because stopping it would let the
            // watchdog reset back into this firmware first.
            daisy::System::Delay(50);
            daisy::System::ResetToBootloader(daisy::System::BootloaderMode::DAISY_INFINITE_TIMEOUT);
        }

        if (upload_done.exchange(false, std::memory_order_acquire)) {
            stimulus_frames = upload_frames;
            Print("OK put %lu crc=%08lx", static_cast<unsigned long>(upload_frames), static_cast<unsigned long>(Crc32(stimulus, upload_frames * kChannels * sizeof(float))));
        }
        if (upload_rejected.exchange(false, std::memory_order_relaxed))
            Print("ERR put: frames must be 1 to %lu, with no capture running", static_cast<unsigned long>(kMaxFrames));

        if (command_ready.load(std::memory_order_acquire)) {
            HandleCommand(command, sdram_failure);
            command_ready.store(false, std::memory_order_release);
        }

        const uint32_t now = daisy::System::GetNow();
        if (now - last_blink_ms >= 100) {
            last_blink_ms = now;
            led_on = !led_on;
            seed.SetLed(led_on);
        }
    }
}
