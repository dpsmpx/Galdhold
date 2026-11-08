/**
 * @file mob_ai.h
 * @brief Мобы: определения, конечный автомат ИИ, спавн, боссы.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/registry.h"
#include "../world/chunk_manager.h"
#include "../world/ai/pathfinding.h"
#include "../physics/creature_motion.h"
#include "../combat/swing.h"
#include "../sim/participants.h"
#include "mob_def.h"
#include <glm/glm.hpp>
#include <cmath>
#include <utility>
#include <vector>

namespace mobs {

/// Что делает роль вида (CombatStyle) сейчас, сверх состояния автомата.
enum class RolePhase : u8 {
    None = 0,
    Retreat,    ///< загонщик: отскок после укуса; таран: отход для разбега
    ChargePrep, ///< таран: роет землю перед броском
    Charge,     ///< таран: бросок по прямой
    ChargeTurn, ///< таран: промахнулся — тормозит и разворачивается
};

/// Замах тарана, роющего землю перед броском (RolePhase::ChargePrep,
/// 3.2.7): голова ходит вниз и назад, как перед ударом, но удар не
/// начинается. Значение — для `anim::AnimState::attack` (−1 — замах,
/// +1 — удар прошёл). Кривая роли вида — игровая, не движка (Р1).
inline f32 chargePrepAttack(f32 t) {
    return -0.55f - 0.4f * std::fabs(std::sin(t * 9.f));
}

/// Компоненты ECS, специфичные для мобов.
struct MobTag {
    u16 id = 0;          // MobId
    /// Архетип особи (MobRegistry::archetype): 0 — «обычная».
    u8  archetype = 0;
    /// Группа (шаг 5): ключ группы (0 — одиночка), номер и роль в ней.
    u8  member = 0;
    GroupRole role = GroupRole::Solo;
    u64 group = 0;
    /// Сила по месту появления (mobs::dangerPower, LOOP-006): множитель
    /// здоровья, урона и опыта. У хозяев залов — 1: встреча выверена.
    f32 power = 1.f;
};

struct MobAI {
    ecs::Entity target{};
    glm::vec3   homePos{0};
    f32         stateTime = 0.f;
    f32         attackCooldown = 0.f;
    f32         repathCooldown = 0.f;
    f32         wanderTimer = 0.f;
    glm::vec3   wanderTarget{0};

    /// Навигация
    std::vector<glm::ivec3> path;
    i32         pathIndex = 0;
    world::ai::MoveParams moveParams{};
    /// Свой ритм поиска пути (world::ai::PathRhythm): общего предела
    /// поисков на такт нет.
    world::ai::PathRhythm pathRhythm{};

    /// Замах: удар начинается раньше, чем попадает. Ту же структуру
    /// носят жители — правило одно на всех, кто бьёт.
    combat::SwingState swing{};
    /// Этот замах — удар по площади (только у боссов). Решается в
    /// начале замаха, а не в момент попадания: иначе телеграф не
    /// может быть длиннее у большого удара.
    bool swingIsSlam = false;

    /// Анимация
    f32 deathTimer = 0.f;
    f32 damageFlash = 0.f;

    /// Ноги: опора, вода, подъём на ступень, застревание.
    /// Считает physics::stepCreature — тем же кодом, что ходит игрок.
    physics::CreatureMotion motion{};

    bool inWater()  const { return motion.inWater; }
    bool onGround() const { return motion.onGround; }

    /// Сколько до следующего выбора цели. Перебор жителей и игрока
    /// каждый кадр на каждую тварь — это шестьдесят проходов по пулу
    /// в кадре; два раза в секунду хватает с запасом.
    f32 targetCooldown = 0.f;
    /// Откат прыжка: тварь, упёршаяся в стену, не должна долбиться
    /// в неё прыжками каждый кадр.
    f32 jumpCooldown = 0.f;

    /// Phase 12: лут выпал (защита от дублей)
    bool lootDropped = false;

    // ---- Бой с боссом (ТЗ 4.5) ----
    /// Текущая фаза, 0 — первая. Растёт по мере падения здоровья.
    u8  bossPhase      = 0;
    /// Сколько обычных ударов прошло с последнего удара по площади.
    u8  slamCounter    = 0;
    /// Отсчёт до входа в новую фазу: босс замирает и «ревёт».
    f32 phaseRoarTimer = 0.f;

    /// Сколько до следующего самолечения. Только для тех, у кого оно
    /// есть (healPeriod > 0).
    f32 healCooldown   = 0.f;

    // ---- Архетип (Archetype) ----
    /// Сколько ещё выжидать на дистанции, прежде чем сблизиться;
    /// ставится при начале погони.
    f32 holdLeft = 0.f;

    // ---- Роль вида (CombatStyle) ----
    RolePhase rolePhase = RolePhase::None;
    /// Сколько ещё длится фаза роли, секунды.
    f32       roleTime  = 0.f;
    /// Направление броска тарана: куда смотрел в конце подготовки.
    glm::vec3 roleDir{0.f};
    /// Откуда считается отскок загонщика: где он укусил.
    glm::vec3 roleAt{0.f};
    /// Отравительница готовит лечение ещё столько секунд (0 — не
    /// готовит) и сколько здоровья было в начале: меньше — сбили.
    f32       healPrep  = 0.f;
    f32       healFrom  = 0.f;
    /// Стережёт ли цель гоблина взглядом в этом такте (роль stalker).
    bool      watched   = false;

    // ---- Недосягаемая цель (решение автора 5 ноября 2026) ----
    // Видит цель, но не достаёт (привязь, высота, нет пути) — не стоит
    // под уроном: лучник стреляет, остальные отходят домой
    // восстановиться. Не видит дольше LOSE_TARGET_S — цель потеряна.
    /// Сколько секунд погоня не сокращает расстояние и лучшее из них.
    /// Тварь идёт по найденному пути (pathAge — сколько секунд назад
    /// путь до цели нашёлся) и сдвинулась от stallFrom — это обход, а не
    /// недосягаемость: вокруг стены расстояние и растёт. Путь есть, а
    /// тварь стоит (проём уже тела — поиск пути ширины не знает), —
    /// застряла. Счёт — на всю погоню, а не на цель: двое стрелков,
    /// бьющие по очереди, иначе обнуляли бы его друг другу. Решает он
    /// только после поиска пути к нынешней цели (searchedFor): сменилась
    /// цель — сперва поиск, иначе стрелок с земли получил бы «пути нет»
    /// от того, кто на крыше. Кто уже заклинил тварь в проёме (jammedBy,
    /// у jamAt — последний такой проём), у того же проёма во второй раз
    /// ждёт не UNREACH_JAM_S, а как без пути; в другом месте — снова
    /// UNREACH_JAM_S.
    f32       stallTime = 0.f;
    f32       bestDist  = 1.0e9f;
    f32       pathAge   = 0.f;
    glm::vec3 stallFrom{ 0.f };
    ecs::Entity searchedFor{};
    ecs::Entity jammedBy{};
    glm::vec3 jamAt{ 0.f };
    /// Сколько секунд цель не видна; до следующей проверки луча.
    f32       unseenTime = 0.f;
    f32       losTimer  = 0.f;
    bool      seesTarget = true;
    /// Отходит восстановиться: лечится, пока не полон и не в бою.
    bool      recovering = false;
    /// Кто недосягаем по месту (высота, нет пути) и где. Пока он жив, не
    /// ушёл от того места на RECOVER_MOVED, не спустился и не подошёл
    /// на удар, его не замечают заново, не берут добычей и на его удары
    /// не бросаются — кого бы тварь ни выбрала целью и полна ли она.
    /// Мест несколько: двое стрелков на двух столбах не гоняют тварь от
    /// одного к другому. За привязью не запоминается — её держит сама
    /// привязь.
    struct Unreachable { ecs::Entity who{}; glm::vec3 at{ 0.f }; };
    static constexpr u32 UNREACH_SLOTS = 8;
    Unreachable unreachable[UNREACH_SLOTS]{};
    u8        unreachNext = 0;
    bool isUnreachable(ecs::Entity e) const {
        if (!e.valid()) return false;
        for (const Unreachable& u : unreachable)
            if (u.who == e) return true;
        return false;
    }
    void rememberUnreachable(ecs::Entity e, const glm::vec3& at) {
        if (!e.valid() || isUnreachable(e)) return;
        for (Unreachable& u : unreachable)
            if (!u.who.valid()) { u = { e, at }; return; }
        unreachable[unreachNext] = { e, at };
        unreachNext = (u8)((unreachNext + 1) % UNREACH_SLOTS);
    }
    /// Сколько секунд назад ранил кто-то (combat::StatusEffects::
    /// hitsBySource; лава и ловушки — не в счёт): ранит — значит,
    /// дотягивается до твари, и недосягаемость её касается, даже когда
    /// луча нет (стрелок на столбе виден снизу не всегда). Память удара
    /// (lastAttacker) ведёт погоню LOSE_TARGET_S после него.
    f32       sinceHit  = 1.0e9f;
    u32       hitsSeen  = 0;
};

/// Встреча с боссом в его зале (ROADMAP 3.2.10): где зал, что из
/// приёмов в ходу. Ставит Spawner::updateBosses вместе с боссом; у
/// подземелья под землёй есть раскладка (world::dungeonLayout) — по
/// ней босс знает свои колонны.
struct BossFight {
    glm::ivec2 hall{ 0 };      ///< середина зала
    i32        floorY = 0;     ///< пол зала
    u32        siteSeed = 0;   ///< зерно подземелья (DungeonSite::seed)
    bool       layout = false; ///< зал — из раскладки подземелья (колонны есть)
    /// Место встречи — квадрат с этой полушириной от середины зала:
    /// дальше хозяин не гонится, без цели — возвращается (COMBAT-005).
    /// 0 — без привязи.
    f32        leash = 0.f;
    /// Сколько ударов осталось в начатой серии (MobDef::series).
    u8         seriesLeft = 0;
    /// До следующего тарана, секунды (MobDef::chargeRest).
    f32        chargeRest = 0.f;
    /// Обвал: до следующего раунда и сколько раундов было.
    f32        rockCooldown = 0.f;
    u32        rockRound = 0;
    /// Метка камня: куда упадёт и сколько ещё ждать; timer < 0 — нет.
    struct Rock {
        glm::vec3 at{ 0.f };
        f32       timer = -1.f;
        f32       dust = 0.f;   ///< до следующей горсти пыли с потолка
    };
    static constexpr u32 ROCKS = 6;
    Rock       rocks[ROCKS];
    /// Сколько колонн зала обрушено тараном.
    u8         pillarsDown = 0;

    // ---- Профиль встречи (mobs/boss_profile.h, content/bosses.toml) ----
    i32        profile = -1;     ///< номер в bossProfiles(); -1 — без профиля
    u8         wrath = 0;        ///< беда ближней деревни: хозяин зала злее
    bool       asleep = false;   ///< спит до шума: подошли ближе wakeRange или ударили
    bool       prowl = false;    ///< ходит по залу от колонны к колонне
    f32        wakeRange = 7.f;
    u8         prowlStep = 0;
    /// Помощники со второй фазы: сколько и кто; helpersDue — сколько
    /// ещё поставить (ставит Spawner: посреди хода ИИ сущности не
    /// заводят).
    u8         helpers = 0;
    u16        helperMob = 0;
    u8         helpersDue = 0;
    bool       helpersRaised = false;
    f32        chargeRestMult = 1.f;
    u8         seriesBonus = 0;
};

/// Таран врезался у точки `at`: колонна зала рядом, если цела, рушится
/// до основания (правка мира). Зовёт ИИ при оглушении тарана; открыто
/// для проверок. @return рухнула ли.
bool breakArenaPillar(world::ChunkManager& world, BossFight& bf, const glm::vec3& at);

/// Тревога: у точки `at` что-то нашумело (порвали паутину, hazards::
/// tearWebs). Враждебные твари ближе `radius` блоков, ещё не занятые
/// боем, берут в цель `who` и идут к нему — как на удар. Хозяин зала
/// стоит на своём месте: его будит только его профиль. @return сколько
/// тварей встревожено
u32 raiseAlarm(ecs::Registry& reg, ecs::Entity who, const glm::vec3& at, f32 radius);

/// Такт встречи с боссом `boss` (фаза по здоровью, отдых тарана,
/// обвал по меткам) с целью `target` в `targetPos`. Зовёт updateMobs
/// каждый такт для боссов с BossFight; открыто для проверок.
void tickBossEncounter(ecs::Registry& reg, sim::Participants who, ecs::Entity boss, f32 dt,
                       ecs::Entity target, const glm::vec3& targetPos);

/// Откат твари между ударами, секунды: от попадания до начала
/// следующего замаха. Полный такт удара — откат плюс замах
/// (MobDef::windupTime); по нему и считается, насколько тварь опасна.
constexpr f32 MOB_ATTACK_COOLDOWN = 1.2f;
/// На столько секунд попадание зажигает вспышку (MobAI::damageFlash) —
/// и отшатывание модели (ART-006).
constexpr f32 HIT_FLASH_S = 0.15f;

/// Фаза боя с боссом по доле оставшегося здоровья.
/// Например, при phaseCount = 3: >2/3 — фаза 0, >1/3 — фаза 1,
/// ниже — фаза 2 (ярость).
inline u8 bossPhaseFor(f32 healthFraction, u8 phaseCount) {
    if (phaseCount <= 1) return 0;
    const f32 step = 1.f / (f32)phaseCount;
    for (u8 p = 0; p + 1 < phaseCount; ++p)
        if (healthFraction > 1.f - step * (f32)(p + 1)) return p;
    return (u8)(phaseCount - 1);
}

/// Общее маленькое состояние группы: кто из её членов сейчас в бою
/// (состояние Attack) — битами номеров в группе.
struct GroupFight {
    u64 group = 0;
    u32 fighting = 0;   ///< сколько в бою
    u32 members = 0;    ///< биты номеров тех, кто в бою
    bool operator==(const GroupFight&) const = default;
};

/// Состояние всех групп по состояниям до хода — поэтому от порядка
/// обработки тварей оно не зависит. По возрастанию ключа группы.
std::vector<GroupFight> groupAttackers(ecs::Registry& reg);

/// Основной апдейт мобов. `who` — участники: на кого нападать, от
/// кого бежать и к кому присматриваться, тварь выбирает из всех, а не
/// из одного игрока.
void updateMobs(world::ChunkManager& world,
                ecs::Registry& reg,
                sim::Participants who,
                f32 dt);

/// Хелперы.
void dealDamage(ecs::Registry& reg, ecs::Entity target, f32 dmg);

// Здесь объявлялась onMobDeath() — «выпадение лута и начисление опыта
// убийце». Тело у неё было пустое, а звать её никто не звал: и лут, и
// опыт давно считает сам updateMobs(), по флагу AIAgent::Dead. Осталась
// только подпись с описанием того, чего она не делала.

} // namespace mobs
