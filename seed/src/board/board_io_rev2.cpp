#include "board/board_io.h"
#include "board/speaker_level.h"

namespace board_io {
const char *const kBoardName = "rev2";

// Pin 23: HP_DETECT. Needs the pin's pull-up; low means headphones are in.
static constexpr daisy::Pin kHeadphoneDetect = daisy::seed::D16;

// Pin 28: SPK_EN. High unmutes the speaker amp; R17 holds it low through reset.
static constexpr daisy::Pin kSpeakerEnable = daisy::seed::D21;

static daisy::GPIO headphone_pin;
static daisy::GPIO speaker_pin;

void Init() {
    speaker_pin.Init(kSpeakerEnable, daisy::GPIO::Mode::OUTPUT);
    speaker_pin.Write(false);
    headphone_pin.Init(kHeadphoneDetect, daisy::GPIO::Mode::INPUT, daisy::GPIO::Pull::PULLUP);
}

void Poll(float) {}
Outputs Update(bool, float) noexcept { return {true, false, speaker_level::kFixedGain, 0.0f, 1.0f}; }
bool HeadphonesIn() noexcept { return !headphone_pin.Read(); }
void MuteSpeaker(bool mute) noexcept { speaker_pin.Write(!mute); }
bool SpeakerFault() { return false; }
void ResetSpeaker() {}
bool HeadphoneAmpFailed() { return false; }
}
