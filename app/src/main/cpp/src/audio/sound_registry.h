/**
 * @file sound_registry.h
 * @brief Звук Galdhold: процедурные эффекты и музыка игры.
 */
#pragma once
#include "../core/types.h"
#include "audio_types.h"
#include "sound.h"

namespace audio {

/// Реестр звуков. При первом обращении генерирует все звуки
/// процедурно. Потокобезопасен для чтения после init().
class SoundRegistry {
public:
    static SoundRegistry& instance();

    /// Генерация всех звуков. Безопасно вызывать один раз.
    void init(u32 sampleRate = 48000);

    const Sound& get(SoundId id) const;

    bool isInitialized() const { return initialized_; }

private:
    SoundRegistry();
    Sound sounds_[SOUND_COUNT];
    u32   sampleRate_ = 48000;
    bool  initialized_ = false;
};

inline SoundRegistry& sounds() { return SoundRegistry::instance(); }

/// Синтезировать звук взаимодействия (ROADMAP 3.3.8) — тем же кодом,
/// каким его делает init. Отдельно — для проверки, что каждый
/// складывается и укладывается в бюджет. false — `id` не из них.
bool synthInteraction(SoundId id, u32 sampleRate, Sound& out);

/// Бюджет запуска на звуки взаимодействий: сколько секунд звука они
/// синтезируют все вместе. Время синтеза растёт с числом отсчётов, и
/// бюджет — в них: часы в проверке под санитайзером мерили бы
/// санитайзер. Сколько это в миллисекундах — tools/bench.
constexpr f32 INTERACTION_SOUNDS_BUDGET_S = 12.f;

/// Отдать звуки игры движку: банк (audio::setSoundBank) готовится
/// реестром при AudioEngine::init. Звать на старте.
void registerSoundBank();

} // namespace audio
