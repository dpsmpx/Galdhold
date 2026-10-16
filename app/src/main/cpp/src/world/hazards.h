/**
 * @file hazards.h
 * @brief Мир: ловушки в подземельях и замках, лава.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/registry.h"
#include "chunk_manager.h"
#include "../sim/participants.h"
#include <vector>
#include <glm/glm.hpp>

namespace platform { class Assets; }
namespace data { class Errors; }

namespace hazards {

/// Ловушка — сущность ECS, а не блок.
///
/// Блока-ловушки в игре нет, и заводить его пришлось бы вместе с
/// текстурой, мешированием и физикой ради одного случая. Сущность
/// же нужна и так: у ловушки есть состояние (взведена или нет) и
/// перезарядка, а у блока состояния нет.
struct Trap {
    f32  radius   = 1.8f;   ///< на каком расстоянии срабатывает
    f32  damage   = 24.f;
    bool armed    = true;
    f32  rearm    = 0.f;    ///< сколько до повторного взвода
};

/// Постоянный ключ ловушки: по нему она не задваивается при
/// повторном входе в ту же комнату.
struct TrapTag { u64 key = 0; };

/// Где стоят ловушки рядом с точкой.
///
/// Считается из той же раскладки структур, что и сами постройки:
/// ловушка — часть замка и подземелья, а не отдельная случайность.
struct TrapPoint {
    glm::ivec3 pos{0};
    u64        key = 0;
};
void trapPointsNear(const glm::vec3& around, u64 worldSeed,
                    const world::TerrainGenerator& terrain,
                    std::vector<TrapPoint>& out);

/// Заводит и убирает ловушки вокруг игрока.
class TrapSpawner {
public:
    /// who — участники: ловушки заводятся вокруг каждого и уходят,
    /// когда далеко от всех.
    void update(world::ChunkManager& world, ecs::Registry& reg,
                sim::Participants who, u64 worldSeed, f32 dt);

    u32 activeTrapCount() const { return activeCount_; }

private:
    f32 timer_ = 0.f;
    u32 activeCount_ = 0;

    static constexpr f32 SPAWN_DIST   = 64.f;
    static constexpr f32 DESPAWN_DIST = 96.f;
};

/// ---- Тайники ----
///
/// Клад — не сущность и не блок, а СОБЫТИЕ: добравшийся до камеры
/// получает её содержимое разом, россыпью подбираемых предметов.
/// Держать в мире сундук, который никто не откроет, незачем — камера
/// замурована, и дойти до неё можно только одним способом.
/// Кто что нашёл за такт: по записи на вскрытое место.
struct TreasureFind {
    ecs::Entity by{};      ///< кто дошёл первым
    u32         items = 0; ///< сколько стопок высыпалось
};

class TreasureKeeper {
public:
    /// who — участники (Р3): клад открывает ближайший из дошедших до
    /// него; что кем найдено — в `found`. Содержимое — таблицы места
    /// (content/treasures.toml, items::treasureLoot).
    /// @return сколько предметов высыпано за этот такт (0 — никто ни до
    ///         чего не докопался); кости охотника у логова — не клад.
    u32 update(world::ChunkManager& world, ecs::Registry& reg,
               sim::Participants who, u64 worldSeed,
               std::vector<TreasureFind>* found = nullptr);

    u32 openedCount() const { return (u32)opened_.size(); }

    /// Восстановление из сохранения и запрос для него же: вскрытый
    /// клад не должен наполняться заново при каждой загрузке.
    const std::vector<u64>& openedKeys() const { return opened_; }
    void setOpenedKeys(std::vector<u64> keys);

private:
    std::vector<u64> opened_;

    /// На каком расстоянии клад считается найденным.
    ///
    /// Два с половиной блока: камера пять на пять, и дойти до
    /// середины, не разобрав её свода, нельзя.
    static constexpr f32 REACH = 2.5f;

    /// Останки охотника у логова среза (нож пропавшего охотника,
    /// ROADMAP 3.2.11) показываются ближе стольких блоков: на глаз, а
    /// не вплотную, — за ними идут через стаю.
    static constexpr f32 REMAINS_SIGHT = 24.f;
    /// Ключ останков в opened_ — место середины логова с этой солью.
    static constexpr u64 REMAINS_SALT = 0x4B4E1Full << 40;
public:
    /// Где лягут останки в столбце (x, z): первый воздух на твёрдом у
    /// поверхности; y = 0 — некуда. Открыто для проверок.
    static glm::ivec3 remainsSpot(world::ChunkManager& world, i32 x, i32 z);
};

/// Срабатывание: кто наступил, тому и достаётся.
///
/// @return сколько урона нанесено за этот кадр (0 — никто не попался)
f32 tickTraps(ecs::Registry& reg, ecs::Entity victim,
              const glm::vec3& victimPos, f32 dt);

/// ---- Лава ----
///
/// Лава жжёт (ROADMAP 3.2.10, слово автора 15 октября 2026: «сейчас
/// она вообще не наносит урон»): тело, у которого ноги или середина в
/// лаве, получает ожог раз в `interval` секунд и горит после него —
/// горение то же, что от огня (StatusEffects::burnTime), и вода его
/// гасит. Числа — content/hazards.toml (DECISIONS, Р8).
struct LavaRules {
    f32 damage   = 0.f;    ///< урон одного ожога
    f32 interval = 0.5f;   ///< ожог — раз в столько секунд, пока тело в лаве
    f32 burnTime = 0.f;    ///< сколько горит тело после ожога, сек
    f32 burnDps  = 0.f;    ///< урон горения в секунду
};
const LavaRules& lavaRules();

/// Читает content/hazards.toml. При ошибке прежние числа остаются (до
/// первого чтения — нули: лава не жжёт).
bool loadHazards(const platform::Assets& assets, data::Errors& err);

/// В лаве ли тело: ноги (`feet` — низ тела) или середина на высоте
/// `halfHeight` над ними — тот же досмотр, что у контроллера игрока
/// (physics::CharacterState::inLava).
bool bodyInLava(world::ChunkManager& world, const glm::vec3& feet, f32 halfHeight);

/// Такт лавы: каждое живое тело со статусами (StatusEffects) в лаве —
/// ожог, если срок прошлого вышел (StatusEffects::lavaHurt).
/// @return сколько тел обожжено за этот такт
u32 burnInLava(world::ChunkManager& world, ecs::Registry& reg, f32 dt);

/// ---- Паутина ----
///
/// Паутина подземелья (world::PROP_COBWEB) — сторожевая нить: сквозная
/// и не держит, но участник, задевший её ногами или головой, её рвёт, а
/// твари в `alarm` блоках слышат и идут на звук (mobs::raiseAlarm).
/// Пройти комнату тихо — смотреть под ноги и под свод; рвать паутину
/// заранее — тоже шум. Твари свою паутину не рвут: они тут живут.
/// Своё решение, а не вязкая паутина соседних игр (CLAUDE.md,
/// «Оригинальность»; ROADMAP/Защита проекта 3DOWVRPG.md). Числа —
/// content/hazards.toml.
struct WebRules {
    f32 alarm = 10.f;  ///< в скольких блоках твари слышат порванную паутину
};
const WebRules& webRules();

/// Порванная паутина: где и кто.
struct WebTear {
    glm::vec3   at{ 0.f };
    ecs::Entity by{};
};

/// Такт паутины: участник, задевший паутину, рвёт её (правка мира,
/// воздух). Кто и где — в `out`: тревогу поднимает игра
/// (mobs::raiseAlarm) — твари не в этом модуле.
/// @return сколько паутин порвано
u32 tearWebs(world::ChunkManager& world, sim::Participants who, std::vector<WebTear>& out);

} // namespace hazards
