// Runs the real main.cpp, touchscreen link, USB console and diagnostics against a fake Daisy, audio
// engine and UART. Each test is its own boot, in its own process.
#include "audio_engine.h"
#include "board/board_io.h"
#include "link/link_uart.h"
#include "models/a2_lite.h"
#include "seed_link_proto.h"
#include <array>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <semaphore>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

// main.cpp is built with main and its two linker symbols renamed (tests/Makefile).
int FirmwareMain();
extern "C" {
extern uint32_t dma_bss[1];
uint32_t dma_bss[1];
}

static uint32_t now_ms = 0;
static uint32_t stop_ms = 0;
static std::binary_semaphore firmware_turn{0};
static std::binary_semaphore test_turn{0};

static bool pc_reads = false;
static const uint8_t *usb_in_flight = nullptr;
static size_t usb_in_flight_size = 0;
static std::string pc_received;
static daisy::UsbHandle::ReceiveCallback usb_receive = nullptr;

static std::deque<uint8_t> uart_to_seed;
static slp_decoder_t touchscreen_decoder;
static slp_status_t status;
static uint32_t status_frames = 0;
static slp_battery_t battery;

static bool audio_starts = true;
static std::string playing;
static int loads = 0;
static std::array<float, A2Lite::kWeights> loaded_weights;
static float master_gain = 1.0f;
static BoardStatus board;
static fx::Rig rig;

static void LetPcRead() {
    if (!pc_reads || !usb_in_flight)
        return;
    pc_received.append(reinterpret_cast<const char *>(usb_in_flight), usb_in_flight_size);
    usb_in_flight = nullptr;
}

namespace daisy {
uint32_t System::GetNow() { return now_ms; }
void System::Delay(uint32_t ms) {
    for (uint32_t i = 0; i < ms; ++i) {
        ++now_ms;
        LetPcRead();
        if (now_ms == stop_ms) {
            test_turn.release();
            firmware_turn.acquire();
        }
    }
}
uint32_t Random::GetValue() {
    static uint32_t value = 1000;
    return ++value;
}
void UsbHandle::SetReceiveCallback(ReceiveCallback callback, UsbPeriph) { usb_receive = callback; }
UsbHandle::Result UsbHandle::TransmitInternal(uint8_t *data, size_t size) {
    if (usb_in_flight)
        return Result::ERR;
    usb_in_flight = data;
    usb_in_flight_size = size;
    return Result::OK;
}
}

namespace link_uart {
void Init() {}
size_t Read(uint8_t *data, size_t max_size) {
    size_t n = 0;
    for (; n < max_size && !uart_to_seed.empty(); ++n) {
        data[n] = uart_to_seed.front();
        uart_to_seed.pop_front();
    }
    return n;
}
void Send(const uint8_t *data, size_t size) {
    for (size_t i = 0; i < size; ++i) {
        slp_frame_t frame;
        if (!slp_decoder_push(&touchscreen_decoder, data[i], &frame))
            continue;
        if (frame.type == SLP_STATUS) {
            assert(slp_status_unpack(frame.payload, frame.len, &status));
            ++status_frames;
        } else if (frame.type == SLP_BATTERY) {
            assert(slp_battery_unpack(frame.payload, frame.len, &battery));
        }
    }
}
}

namespace audio_engine {
void Init(daisy::DaisySeed &) {}
bool Start() { return audio_starts; }
void Pause() {}
bool LoadAmp(AmpId amp) {
    ++loads;
    playing = AmpName(amp);
    return true;
}
bool LoadUploaded(const float *weights) {
    ++loads;
    playing = "upload";
    std::copy(weights, weights + loaded_weights.size(), loaded_weights.begin());
    return true;
}
void EnterBypass() { playing = "bypass"; }
void SetCabinet(bool) {}
bool CabinetEnabled() { return true; }
void SetMasterGain(float gain) { master_gain = gain; }
float MasterGain() { return master_gain; }
void SetAuxGain(float) {}
void PollBoard() {}
void ResetSpeaker() {}
fx::Rig &Effects() { return rig; }
BoardStatus ReadBoard() { return board; }
}

const char *const board_io::kBoardName = "test";

const char *AmpName(AmpId id) {
    static const char *const kNames[kAmpCount] = {"amp 1", "amp 2", "amp 3", "amp 4", "amp 5"};
    return kNames[static_cast<int>(id) - 1];
}

// A main loop that waits for something stops the clock.
static void RunFor(uint32_t ms) {
    stop_ms = now_ms + ms;
    firmware_turn.release();
    if (!test_turn.try_acquire_for(std::chrono::seconds(20))) {
        std::fprintf(stderr, "The main loop is stuck\n");
        std::_Exit(1);
    }
}

static void SendFrame(uint8_t type, const uint8_t *payload, size_t size) {
    static uint8_t sequence = 0;
    uint8_t wire[SLP_MAX_ENCODED];
    const size_t n = slp_frame_encode(type, sequence++, 0, payload, static_cast<uint16_t>(size), wire, sizeof(wire));
    assert(n > 0);
    uart_to_seed.insert(uart_to_seed.end(), wire, wire + n);
}

static void Select(uint8_t kind, uint8_t builtin_id, uint32_t hash) {
    const slp_select_model_t m{kind, builtin_id, hash};
    uint8_t payload[SLP_MAX_PAYLOAD];
    SendFrame(SLP_SELECT_MODEL, payload, slp_select_model_pack(&m, payload, sizeof(payload)));
}

// Returns the profile's hash.
static uint32_t Upload(float first_weight) {
    std::array<float, A2Lite::kWeights> weights{};
    weights[0] = first_weight;
    weights.back() = -first_weight;
    const auto *bytes = reinterpret_cast<const uint8_t *>(weights.data());
    const uint32_t size = sizeof(weights);
    const uint32_t hash = slp_crc32(0, bytes, size);

    uint8_t payload[SLP_MAX_PAYLOAD];
    slp_model_begin_t begin{};
    begin.transfer_id = 1;
    begin.weight_count = A2Lite::kWeights;
    begin.byte_count = size;
    begin.crc32 = hash;
    SendFrame(SLP_MODEL_BEGIN, payload, slp_model_begin_pack(&begin, payload, sizeof(payload)));
    for (uint32_t offset = 0; offset < size; offset += SLP_CHUNK_MAX) {
        const slp_model_chunk_t chunk{1, offset, static_cast<uint8_t>(std::min<uint32_t>(SLP_CHUNK_MAX, size - offset)), bytes + offset};
        SendFrame(SLP_MODEL_CHUNK, payload, slp_model_chunk_pack(&chunk, payload, sizeof(payload)));
    }
    const slp_model_end_t commit{1, 0, 0};
    SendFrame(SLP_MODEL_COMMIT, payload, slp_model_end_pack(&commit, payload, sizeof(payload)));
    return hash;
}

static void PressKey(char key) {
    uint8_t byte = static_cast<uint8_t>(key);
    uint32_t size = 1;
    usb_receive(&byte, &size);
}

static bool PcReceived(const char *text) { return pc_received.find(text) != std::string::npos; }

static void TestAmpRequests() {
    RunFor(100);
    assert(playing == "amp 1" && loads == 1);

    Select(SLP_MODEL_BUILTIN, 2, 0);
    RunFor(5);
    assert(playing == "amp 2");

    PressKey('3');
    RunFor(5);
    assert(playing == "amp 3");

    const uint32_t hash = Upload(0.25f);
    Select(SLP_MODEL_UPLOADED, 0, hash);
    RunFor(100);
    assert(playing == "upload" && loaded_weights[0] == 0.25f && loaded_weights.back() == -0.25f);

    const int loads_before = loads;
    Select(SLP_MODEL_UPLOADED, 0, hash);
    RunFor(5);
    assert(loads == loads_before);

    RunFor(600);
    assert(status.model_kind == SLP_MODEL_UPLOADED && status.model_hash == hash);
}

static void TestLastAmpRequestWins() {
    RunFor(100);
    const uint32_t hash = Upload(0.5f);
    RunFor(100);

    Select(SLP_MODEL_UPLOADED, 0, hash);
    Select(SLP_MODEL_BUILTIN, 3, 0);
    RunFor(50);
    assert(playing == "amp 3");

    Select(SLP_MODEL_BUILTIN, 4, 0);
    Select(SLP_MODEL_UPLOADED, 0, hash);
    RunFor(50);
    assert(playing == "upload");

    Select(SLP_MODEL_BUILTIN, 5, 0);
    RunFor(50);
    Select(SLP_MODEL_UPLOADED, 0, hash);
    Select(SLP_MODEL_BYPASS, 0, 0);
    RunFor(50);
    assert(playing == "bypass");
}

static void TestPcStopsReading() {
    pc_reads = true;
    RunFor(5000);
    assert(PcReceived("blocks"));

    pc_reads = false;
    RunFor(60000);
    const uint32_t frames_before = status_frames;
    Select(SLP_MODEL_BUILTIN, 4, 0);
    RunFor(5000);
    assert(playing == "amp 4" && status_frames >= frames_before + 9);

    pc_reads = true;
    RunFor(50);
    pc_received.clear();
    Select(SLP_MODEL_BUILTIN, 5, 0);
    RunFor(1500);
    assert(PcReceived(">>> amp 5 loaded\r\n") && PcReceived("[active amp 5"));
}

static void TestStatusReachesBoth() {
    pc_reads = true;
    board.supply_good = true;
    board.supply_volts = 5.0f;
    board.battery_volts = 11.5f;
    board.speaker_fault = true;
    RunFor(1600);
    assert(battery.millivolts == 11500 && PcReceived("battery: 11500 mV"));
    assert((status.flags & SLP_STATUS_SPEAKER_FAULT) && PcReceived("SPEAKER FAULT"));
    assert((status.flags & SLP_STATUS_AUDIO_RUNNING) && status.model_kind == SLP_MODEL_BUILTIN && status.builtin_id == 1);
}

static void TestAudioNeverStarts() {
    audio_starts = false;
    RunFor(60000);
    pc_reads = true;
    RunFor(50);
    pc_received.clear();
    RunFor(1000);
    assert(PcReceived("the audio callback isn't running"));
    assert(status_frames > 0 && !(status.flags & SLP_STATUS_AUDIO_RUNNING));
}

static void Boot(void (*test)()) {
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        slp_decoder_init(&touchscreen_decoder);
        std::thread([] {
            firmware_turn.acquire();
            FirmwareMain();
        }).detach();
        test();
        std::_Exit(0);
    }
    int result = 0;
    assert(waitpid(child, &result, 0) == child && WIFEXITED(result) && WEXITSTATUS(result) == 0);
}

int main() {
    Boot(TestAmpRequests);
    Boot(TestLastAmpRequestWins);
    Boot(TestPcStopsReading);
    Boot(TestStatusReachesBoth);
    Boot(TestAudioNeverStarts);
    std::puts("Main loop: amp requests, a PC that stops reading, status and a failed audio start passed");
}
