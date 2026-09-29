/**
 * @file sound.cpp
 * @brief Звук: банк, из которого движок берёт звуки по номеру.
 */
#include "sound.h"

namespace audio {

namespace {
SoundBank gBank{};
}

void setSoundBank(const SoundBank& bank) { gBank = bank; }
const SoundBank& soundBank() { return gBank; }

} // namespace audio
