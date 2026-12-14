// Made by tools/voice/make_sd.sh from tools/voice/phrases.txt (voice: piper en_GB-alba-medium). Don't edit by hand.
#pragma once
// Length of each phrase in ms (index = track number; 0 unused), so the finder knows when one has finished.
static const uint16_t VOICE_MS[] = {0, 1718, 2670, 1532, 1300, 2124, 4596, 3993, 4753, 6802, 6941, 4010, 1416, 1102, 3325, 5125, 5856, 1718, 3581, 2345, 3499, 3592, 6518};
static constexpr int VOICE_TRACKS = sizeof(VOICE_MS) / sizeof(VOICE_MS[0]) - 1;
