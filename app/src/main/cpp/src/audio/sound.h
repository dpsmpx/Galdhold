/**
 * @file sound.h
 * @brief Звук: буфер звука и банк, из которого движок берёт звуки по номеру.
 */
#pragma once
#include "../core/types.h"
#include <vector>

namespace audio {

/// Звуковой буфер. Моно, PCM float32.
/// Длительность вычисляется как frames / sampleRate.
struct Sound {
    std::vector<f32> samples;   // размер = frames
    u32 sampleRate = 48000;
    u32 frames     = 0;
    bool looping   = false;
    f32 defaultGain = 1.0f;
    /// Сколько равных вариантов лежит встык (шаги: одинаковый шаг подряд
    /// слышен как запись). Голос с номером части играет одну
    /// (AudioEngine::play3D, `part`), без номера — весь звук.
    u32 parts = 1;

    bool valid() const {
        return frames > 0 && samples.size() == frames;
    }

    f32 duration() const {
        return sampleRate > 0 ? (f32)frames / (f32)sampleRate : 0.f;
    }

    /// Сэмпл в произвольной позиции (без интерполяции).
    inline f32 at(u32 frame) const {
        if (frame >= frames) return 0.f;
        return samples[frame];
    }
};

/// Номер ноль — «без звука»: его движок не играет.
constexpr u16 NO_SOUND = 0;

/// Банк звуков: что играть по номеру.
///
/// Какие звуки есть и как они звучат, решает потребитель движка: он
/// задаёт банк на старте, до AudioEngine::init. Движок зовёт prepare
/// один раз, когда узнаёт частоту потока, и берёт звуки через get.
struct SoundBank {
    /// Подготовить звуки к частоте потока (синтез, загрузка).
    void (*prepare)(u32 sampleRate) = nullptr;
    /// Звук по номеру; nullptr — такого нет.
    const Sound* (*get)(u16 id) = nullptr;
};

void setSoundBank(const SoundBank& bank);
const SoundBank& soundBank();

} // namespace audio
