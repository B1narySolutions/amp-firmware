#include "board/board_io.h"
#include "board/speaker_level.h"

namespace board_io {
const char *const kBoardName = "rev2";

void Init() {}
void Poll(float) {}
Outputs Update(bool, float) noexcept { return {true, false, speaker_level::kFixedGain, 0.0f, 1.0f}; }
bool SpeakerFault() { return false; }
void ResetSpeaker() {}
bool HeadphoneAmpFailed() { return false; }
}
