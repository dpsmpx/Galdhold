/**
 * @file audio_events.h
 * @brief Звук: движок AAudio, процедурные эффекты, динамическая музыка.
 */
#pragma once
#include "../core/types.h"
#include "audio_engine.h"
#include "audio_types.h"
#include <glm/glm.hpp>

namespace crafting { enum class Work : u8; }

namespace audio {

/// Центральный диспетчер игровых событий → звуки.
/// Игровые системы (combat, mob, ui) вызывают методы этого
/// класса, не зная о низкоуровневом AudioEngine.
class AudioEvents {
public:
    void setEngine(AudioEngine* e) { engine_ = e; }

    /// ---- Шаги ----
    /// `step` — номер шага у этого источника: вариант звука — от него
    /// (Sound::parts, AUDIO-001), и подряд идущие шаги одного источника
    /// разные, сколько бы чужих шагов ни прозвучало между ними.
    void footstep(u16 blockId, const glm::vec3& worldPos, u32 step);

    /// ---- Движение ----
    void jump(const glm::vec3& worldPos);
    void land(const glm::vec3& worldPos, f32 impactVelocity);

    /// ---- Ближний бой ----
    void swingLight(const glm::vec3& worldPos);
    void swingHeavy(const glm::vec3& worldPos);
    void hitFlesh(const glm::vec3& worldPos);
    void hitBlock(u16 blockId, const glm::vec3& worldPos);

    /// ---- Дальний бой ----
    void arrowShoot(const glm::vec3& worldPos);
    void arrowHit(const glm::vec3& worldPos);
    void spellCast(const glm::vec3& worldPos, u8 damageType);
    void spellHit(const glm::vec3& worldPos, u8 damageType);

    /// ---- Инвентарь ----
    void pickupItem();
    void pickupCoin();
    void dropItem();

    /// ---- UI ----
    void uiClick();
    void uiBack();
    void uiError();

    /// ---- Игрок ----
    void playerHurt();
    void playerDeath();
    /// Удар сердца при малом здоровье (UXF-003); level 0..1 — громкость.
    void heartbeat(f32 level);
    void levelUp();

    /// ---- Мобы ----
    void mobHurt(const glm::vec3& worldPos);
    void mobDeath(const glm::vec3& worldPos);
    void mobAttack(const glm::vec3& worldPos);

    /// ---- Защита ----
    void guardHit(const glm::vec3& worldPos);
    void guardBreak(const glm::vec3& worldPos);
    void parry(const glm::vec3& worldPos);

    /// ---- Погода ----
    ///
    /// Не событие, а СОСТОЯНИЕ: дождь не «случается», он идёт.
    /// Поэтому здесь одна петля, которой меняют громкость, а не
    /// череда одиночных звуков.
    ///
    /// intensity — 0..1 сила осадков. Ноль глушит петлю совсем.
    void setRain(f32 intensity);

    /// ---- Мир ----
    void blockBreak(u16 blockId, const glm::vec3& worldPos);
    void blockPlace(u16 blockId, const glm::vec3& worldPos);

    /// ---- Взаимодействия (ROADMAP 3.3.8) ----
    ///
    /// Звучит из того места мира, где идёт дело: у станка, алтаря,
    /// торговца, растения, тайника. Своё — еду, питьё, книгу в руках —
    /// игрок слышит без места.
    ///
    /// Работа — по станку, который её делает: WORKBENCH, ANVIL,
    /// ALCHEMY_TABLE; любой другой блок (AIR) — руками, без станка.
    /// Без станка — по работе руками (crafting::Work: оббить, тесать,
    /// жарить, вязать); починка — по тому, как латают (точить, шить,
    /// строгать, оббить).
    void craft(u16 stationBlock, crafting::Work work, const glm::vec3& worldPos);
    void repair(crafting::Work work, const glm::vec3& worldPos);
    void enchant(const glm::vec3& worldPos);
    void eat();
    void drink();
    void gather(const glm::vec3& worldPos);
    void turnPage();
    void trade(const glm::vec3& worldPos);
    void spill(const glm::vec3& worldPos);

    /// ---- Резонанс (ROADMAP 3.4.1) ----
    ///
    /// Финишер — свой звук у каждой формы, из места удара. `form` — номер
    /// combat::FinisherForm: звук о бое не знает, порядок звуков тот же
    /// (static_assert у игрока).
    void finisher(u8 form, const glm::vec3& worldPos);
    /// Первое проявление — всплеск в первом бою.
    void resonanceAwaken(const glm::vec3& worldPos);
    /// Шкала поднялась на ступень и шкала полна — своё, без места.
    void resonanceStep();
    void resonanceReady();
    /// Самый первый финишер (3.4.1, фаза 5): аккорд мира у места удара.
    void resonanceFirstRelease(const glm::vec3& worldPos);

    /// Последний заказанный звук — им проверки узнают, что прозвучало.
    SoundId lastSound() const { return last_; }

private:
    void say(SoundId id, f32 gain);
    void say3D(SoundId id, const glm::vec3& worldPos, f32 gain);

    AudioEngine* engine_ = nullptr;
    SoundId last_ = SOUND_NONE;

    /// Голос дождя. Живёт, пока идёт дождь, и гаснет вместе с ним.
    VoiceHandle rainVoice_{};
    f32 rainGain_ = 0.f;
};

inline AudioEvents& events() {
    static AudioEvents e;
    return e;
}

} // namespace audio
