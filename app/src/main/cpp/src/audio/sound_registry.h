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
/// складывается и укладывается в бюджет. `work` — сколько отсчётов
/// насчитали все его слои (удар по телу — по отсчёту на моду). false —
/// `id` не из них.
bool synthInteraction(SoundId id, u32 sampleRate, Sound& out, u64* work = nullptr);

/// Бюджет памяти на звуки взаимодействий: сколько секунд звука они
/// держат все вместе. С работами руками и починками по материалу
/// (проверяющий #191) их шестнадцать — около 12 с; при 48 кГц 15 с —
/// меньше трёх мегабайт.
constexpr f32 INTERACTION_SOUNDS_BUDGET_S = 15.f;
/// Бюджет запуска: сколько секунд отсчётов при 48 кГц насчитывают их
/// слои все вместе. Слои накладываются — пятнадцать монет в звуке сделки
/// звучат меньше секунды, а считаются каждая, — и время синтеза растёт
/// с этой работой, а не с длиной звука. Бюджет — в отсчётах: часы в
/// проверке под санитайзером мерили бы санитайзер. Сколько это в
/// миллисекундах — tools/bench.
constexpr f32 INTERACTION_SYNTH_BUDGET_S = 90.f;

/// Синтезировать звук Резонанса (ROADMAP 3.4.1) — тем же кодом, каким
/// его делает init; как synthInteraction. false — `id` не из них.
bool synthResonance(SoundId id, u32 sampleRate, Sound& out, u64* work = nullptr);

/// Бюджеты звуков Резонанса — те же смыслы, что у взаимодействий:
/// секунды звука все вместе и секунды отсчётов их слоёв при запуске.
constexpr f32 RESONANCE_SOUNDS_BUDGET_S = 8.f;
constexpr f32 RESONANCE_SYNTH_BUDGET_S  = 80.f;

/// Отдать звуки игры движку: банк (audio::setSoundBank) готовится
/// реестром при AudioEngine::init. Звать на старте.
void registerSoundBank();

} // namespace audio
