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
static daisy::GPIO headphone_detect_pin;
static daisy::GPIO amp_ready_pin;
static daisy::GPIO speaker_mute_pin;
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
    headphone_detect_pin.Init(combined::kHeadphoneDetect, daisy::GPIO::Mode::INPUT, daisy::GPIO::Pull::NOPULL);
    amp_ready_pin.Init(combined::kAmpReady, daisy::GPIO::Mode::OPEN_DRAIN);
    amp_ready_pin.Write(false);
    speaker_mute_pin.Init(combined::kSpeakerMute, daisy::GPIO::Mode::OUTPUT);
    speaker_mute_pin.Write(true);
    speaker_fault_pin.Init(combined::kSpeakerFault, daisy::GPIO::Mode::INPUT, daisy::GPIO::Pull::PULLUP);
    InitI2c();
}

void Poll(float volume) { headphone_amp.Poll(daisy::System::GetNow(), volume); }

Outputs Update(bool powered, float battery_volts) noexcept {
    headphone_enable_pin.Write(headphone_amp.UpdateEnable(powered));

    speaker_amp.Update(powered, !speaker_fault_pin.Read(), speaker_reset.exchange(false, std::memory_order_relaxed));
    amp_ready_pin.Write(!speaker_amp.ShutDown());
    speaker_fault.store(speaker_amp.Faulted(), std::memory_order_relaxed);

    return {speaker_amp.Ready(), speaker_amp.Faulted(), speaker_level::ForBattery(battery_volts), kLineGain, headphone_amp.Gain()};
}

bool HeadphonesIn() noexcept { return headphone_detect_pin.Read(); }

// Low without +5V, where a high level would feed the unpowered amp.
void MuteSpeaker(bool mute) noexcept { speaker_mute_pin.Write(mute && speaker_amp.Powered()); }

bool SpeakerFault() { return speaker_fault.load(std::memory_order_relaxed); }
void ResetSpeaker() { speaker_reset.store(true, std::memory_order_relaxed); }
bool HeadphoneAmpFailed() { return headphone_amp.Failed(); }
}
