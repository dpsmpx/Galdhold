/**
 * @file cues.h
 * @brief Что такт мира дал услышать и увидеть (аудит AA-готовности, RC-01).
 *
 * Звук и осколки — представлению, а не миру. Системы такта — игрок,
 * твари, жители, бой, ловушки, подбор — их не пускают, а отдают
 * событием (world::cue, world::sound, world::burst). В такте сеанса
 * (game::WorldSession::tick) событие ложится в отчёт такта
 * (game::TickReport::cues), и проигрывает его тот, у кого есть окно:
 * игра и ролик (game::playCues). Мир без окна — проверки, soak — их не
 * пускает вовсе. Вне такта сеанса (проверка одной системы без сеанса)
 * событие проигрывается сразу, как прежде.
 */
#pragma once
#include "../core/types.h"
#include "particles.h"
#include <glm/glm.hpp>
#include <vector>

namespace ecs { class Registry; }

namespace world {

/// Звук такта — что прозвучало. Имена — по событиям звука
/// (audio::AudioEvents); параметры — в Cue (место, сила, номер, блок).
enum class Sound : u8 {
    Footstep,              ///< block — опора, extra — номер шага
    Jump,
    Land,                  ///< value — скорость удара о землю
    SwingLight,
    SwingHeavy,
    HitFlesh,
    ArrowShoot,
    ArrowHit,
    SpellCast,             ///< extra — тип урона
    SpellHit,              ///< extra — тип урона
    PickupItem,
    PickupCoin,
    UiClick,
    UiError,
    PlayerHurt,
    PlayerDeath,
    LevelUp,
    MobHurt,
    MobDeath,
    MobAttack,
    GuardHit,
    GuardBreak,
    Parry,
    HitBlock,              ///< block — по какому
    BlockBreak,            ///< block — какой, без осколков
    Eat,
    Drink,
    Spill,
    Finisher,              ///< extra — форма добивания
    ResonanceAwaken,
    ResonanceStep,
    ResonanceReady,
    ResonanceFirstRelease,
};

struct Cue {
    enum class Kind : u8 {
        BlockPlace,   ///< поставлен блок
        BlockBreak,   ///< добыт блок (и порвана паутина): звук и щепки
        BlockHit,     ///< удар по блоку: стук и крошка (без крошки — нечем взять)
        Gather,       ///< сорвано рукой: шорох и листочки
        Sound,        ///< звук без осколков (sound)
        Burst,        ///< осколки без звука (puff)
    };
    Kind       kind  = Kind::BlockHit;
    u16        block = 0;          ///< какой блок — звук и цвет осколков
    bool       burst = true;       ///< с осколками
    glm::ivec3 cell{ 0 };          ///< клетка блока
    glm::ivec3 face{ 0 };          ///< грань удара (BlockHit)
    glm::vec3  at{ 0.f };          ///< откуда слышно
    world::Sound sound = world::Sound::UiClick;
    f32        value = 0.f;        ///< сила (Land)
    u32        extra = 0;          ///< номер: шаг, тип урона, форма
    Burst      puff{};             ///< россыпь (Kind::Burst)
};

/// Куда такт сеанса пишет события: сервис реестра на время такта.
/// Нет его — событие проигрывается сразу (playCue).
struct CueSink {
    std::vector<Cue>* out = nullptr;
};

/// Отдать событие: в отчёт такта, если идёт такт сеанса, иначе — сразу.
void cue(ecs::Registry& reg, const Cue& c);
/// Звук такта (Kind::Sound).
void sound(ecs::Registry& reg, Sound s, const glm::vec3& at = glm::vec3(0.f), f32 value = 0.f,
           u32 extra = 0, u16 block = 0);
/// Россыпь такта (Kind::Burst); пустая (count == 0) — не событие.
void burst(ecs::Registry& reg, const Burst& b);

/// То же по указателю на реестр: нет реестра (тело без мира) — сразу.
void cue(ecs::Registry* reg, const Cue& c);
void sound(ecs::Registry* reg, Sound s, const glm::vec3& at = glm::vec3(0.f), f32 value = 0.f,
           u32 extra = 0, u16 block = 0);
void burst(ecs::Registry* reg, const Burst& b);

/// Проиграть событие: звук — audio::events(), осколки — world::particles().
void playCue(const Cue& c);

} // namespace world
