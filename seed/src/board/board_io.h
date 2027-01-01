#pragma once

#include "daisy_seed.h"

// What differs between the boards. make BOARD=... links board_io_rev2.cpp or board_io_combined.cpp.
namespace board_io {
extern const char *const kBoardName;

// Main loop, before audio starts. Leaves the speaker muted, and both amps off where the board can.
void Init();

// Main loop, on every pass. volume is a linear gain in [0, 1].
void Poll(float volume);

struct Outputs {
    // False while the speaker amp is starting, shut down or faulted.
    bool speaker_ready;
    bool speaker_faulted;
    float speaker_gain;
    // The speaker send's level for LINE OUT while the speaker is muted, 0 on a board without one.
    float line_gain;
    // The headphone amp's own gain, 1 where the firmware can't set it.
    float headphone_gain;
};

// Audio callback, once per 1 ms block. battery_volts is 0 while it isn't known.
Outputs Update(bool powered, float battery_volts) noexcept;

// These are the audio callback's too, after Update.
bool HeadphonesIn() noexcept;
void MuteSpeaker(bool mute) noexcept;

// These are the main loop's.
bool SpeakerFault();
// Only does something during a fault. Turning the speaker amp back on takes about 2 s.
void ResetSpeaker();
bool HeadphoneAmpFailed();
}
