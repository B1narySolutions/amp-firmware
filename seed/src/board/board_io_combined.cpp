#include "board/board_io.h"
#include "board/combined.h"
#include "board/headphone_amp.h"
#include "board/speaker_amp.h"
#include "board/speaker_level.h"
#include <atomic>

namespace board_io {
const char *const kBoardName = "combined";

// Full scale, so it doesn't drift with the battery while recording.
static constexpr float kLineGain = 1.0f;

static daisy::I2CHandle i2c;
static daisy::GPIO headphone_enable_pin;
static daisy::GPIO speaker_off_pin;
static daisy::GPIO speaker_fault_pin;

static void InitI2c() {
    daisy::I2CHandle::Config config{};
    config.periph = daisy::I2CHandle::Config::Peripheral::I2C_1;
    config.mode = daisy::I2CHandle::Config::Mode::I2C_MASTER;
    config.speed = daisy::I2CHandle::Config::Speed::I2C_100KHZ;
    config.pin_config.scl = combined::kHeadphoneScl;
    config.pin_config.sda = combined::kHeadphoneSda;
    i2c.Init(config);
}

static bool WriteHeadphoneRegister(uint8_t reg, uint8_t value) {
    constexpr uint32_t kTimeoutMs = 5;
    uint8_t bytes[] = {reg, value};
    if (i2c.TransmitBlocking(HeadphoneAmp::kAddress, bytes, sizeof(bytes), kTimeoutMs) == daisy::I2CHandle::Result::OK)
        return true;
    // A bus error can leave the peripheral busy, and then every later write would fail too.
    InitI2c();
    return false;
}

static HeadphoneAmp headphone_amp(WriteHeadphoneRegister);

// The audio callback's.
static SpeakerAmp speaker_amp;
static std::atomic<bool> speaker_fault{false};
static std::atomic<bool> speaker_reset{false};

void Init() {
    headphone_enable_pin.Init(combined::kHeadphoneEnable, daisy::GPIO::Mode::OUTPUT);
    headphone_enable_pin.Write(false);
    speaker_off_pin.Init(combined::kSpeakerOff, daisy::GPIO::Mode::OUTPUT);
    speaker_off_pin.Write(false);
    speaker_fault_pin.Init(combined::kSpeakerFault, daisy::GPIO::Mode::INPUT, daisy::GPIO::Pull::NOPULL);
    InitI2c();
}

void Poll(float volume) { headphone_amp.Poll(daisy::System::GetNow(), volume); }

Outputs Update(bool powered, float battery_volts) noexcept {
    headphone_enable_pin.Write(headphone_amp.UpdateEnable(powered));

    speaker_amp.Update(powered, !speaker_fault_pin.Read(), speaker_reset.exchange(false, std::memory_order_relaxed));
    speaker_off_pin.Write(speaker_amp.ShutDown());
    speaker_fault.store(speaker_amp.Faulted(), std::memory_order_relaxed);

    return {speaker_amp.Ready(), speaker_amp.Faulted(), speaker_level::ForBattery(battery_volts), kLineGain, headphone_amp.Gain()};
}

bool SpeakerFault() { return speaker_fault.load(std::memory_order_relaxed); }
void ResetSpeaker() { speaker_reset.store(true, std::memory_order_relaxed); }
bool HeadphoneAmpFailed() { return headphone_amp.Failed(); }
}
