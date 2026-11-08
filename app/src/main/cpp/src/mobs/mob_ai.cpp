/**
 * @file mob_ai.cpp
 * @brief Мобы: определения, конечный автомат ИИ, спавн, боссы.
 */
#include "mob_ai.h"
#include "mob_def.h"
#include "../ecs/components.h"
#include "../combat/components.h"
#include "../combat/status_effects.h"
#include "../combat/guard.h"
#include "../combat/projectile.h"
#include "../progression/progression.h"
#include "../items/item_pickup.h"
#include "../items/loot_table.h"
#include "../world/block_types.h"
#include "../world/dungeon.h"
#include "../world/particles.h"
#include "../core/log.h"
#include "../sim/entity_key.h"
#include "../sim/keyed_random.h"
#include "../content/random_streams.h"
#include "../world/cues.h"
#include <cmath>
#include <algorithm>
#include <bit>
#include <utility>
#include <vector>

namespace mobs {

using namespace ecs;

namespace {

constexpr f32 IDLE_TIME_MIN   = 1.5f;
constexpr f32 IDLE_TIME_MAX   = 4.0f;
constexpr f32 WANDER_RADIUS   = 8.f;
constexpr f32 REPATH_INTERVAL = 1.2f;
/// Любопытное животное подходит к тому, кто ближе этого.
constexpr f32 CURIOUS_RANGE   = 12.f;

/// Тело твари для движения. Составляется из её определения, чтобы
/// ширина и высота брались там же, где их назначили.
physics::CreatureBody bodyOf(const MobDef& def) {
    physics::CreatureBody b;
    b.halfWidth = def.bodyRadius;
    b.height    = def.bodyHeight;
    // Ступень в блок — базовая способность всех: без неё тварь
    // останавливается у первой же грядки. Мелочь вроде курицы
    // поднимается на свою высоту, не выше: курица, влезающая на
    // метровый уступ, выглядит нелепо.
    b.stepHeight = std::min(1.05f, std::max(0.6f, def.bodyHeight * 0.75f));
    b.jumpSpeed  = 7.0f;
    return b;
}

bool hasLOS(world::ChunkManager& world,
            const glm::vec3& from, const glm::vec3& to)
{
    glm::vec3 d = to - from;
    f32 dist = glm::length(d);
    if (dist < 0.001f) return true;
    d /= dist;

    auto& reg = world::blocks();
    world::VoxelReader rd(world);
    const f32 step = 0.4f;
    for (f32 t = 0.4f; t < dist; t += step) {
        glm::vec3 p = from + d * t;
        i32 x = (i32)std::floor(p.x);
        i32 y = (i32)std::floor(p.y);
        i32 z = (i32)std::floor(p.z);
        if (reg.isSolid(rd.at(x, y, z))) return false;
    }
    return true;
}

/// Сколько поисков пути разрешено в текущем кадре.
///
/// Один A* с бюджетом в полторы тысячи шагов — это тысячи обращений к
/// вокселям, а каждое берёт два замка и ищет чанк в таблице: единицы
/// миллисекунд. Когда в кадр попадали сразу несколько мобов, логика
/// съедала пятнадцать миллисекунд из шестнадцати. Мобу, которому не
/// хватило бюджета, ничего не делается: он идёт по старому пути и
/// пересчитает его в следующем кадре.
/// Недосягаемая цель (решение автора 5 ноября 2026): погоня столько
/// секунд не сокращает расстояние — цель недосягаема; цель не видна
/// столько секунд — потеряна; отходящий восстанавливает такую долю
/// здоровья в секунду; луч видимости — не чаще раза в LOS_CHECK_S.
constexpr f32 UNREACH_STALL_S = 4.f;
constexpr f32 LOSE_TARGET_S   = 15.f;
constexpr f32 RECOVER_PER_S   = 0.08f;
constexpr f32 LOS_CHECK_S     = 0.25f;
/// Цель сдвинулась на столько блоков от места, где была недосягаема, —
/// её снова можно пытаться достать.
constexpr f32 RECOVER_MOVED   = 3.f;
/// Спустился ниже места, где был недосягаем, больше чем на прыжок, —
/// забыт: приземление после прыжка на столбе спуском не считается.
constexpr f32 RECOVER_DROP    = 1.5f;
/// Путь до цели свеж столько секунд после найденного (пропуск одного
/// поиска из-за общего запаса — не «пути нет»); сдвиг на столько блоков
/// по нему — обход, а не застревание.
constexpr f32 PATH_FRESH_S    = 2.f;
constexpr f32 STALL_MOVE      = 2.f;
/// Путь есть, а тварь стоит — застряла (проём уже тела: поиск пути
/// ширины не знает). Ждёт дольше UNREACH_STALL_S: у угла стены тварь и с
/// путём топчется по нескольку секунд, прежде чем обойти.
constexpr f32 UNREACH_JAM_S   = 12.f;

/// Ключ ритма поиска пути (world::ai::PathRhythm): место появления и
/// номер в группе — своё у твари, а не порядок появления, который
/// зависит от того, где ходил участник; стая с одного места — со
/// сдвигом по номеру.
u64 rhythmKey(const MobAI& ai, const MobTag& tag) {
    const glm::ivec3 h{ (i32)std::floor(ai.homePos.x), (i32)std::floor(ai.homePos.y),
                        (i32)std::floor(ai.homePos.z) };
    return sim::mix64(((u64)(u32)h.x << 32) ^ ((u64)(u32)h.z << 8) ^ (u64)(u32)h.y) + tag.member;
}

/// @return шёл ли поиск: не свой такт (PathRhythm) — нет; следующий
/// свой — не дальше чем через PathRhythm::SLOTS − 1 тактов.
bool repath(world::ChunkManager& world,
            MobAI& ai,
            const glm::vec3& from, const glm::vec3& to)
{
    if (!ai.pathRhythm.slot()) return false;

    world::ai::PathResult r = world::ai::findPath(
        world,
        { (i32)std::floor(from.x), (i32)std::floor(from.y), (i32)std::floor(from.z) },
        { (i32)std::floor(to.x),   (i32)std::floor(to.y),   (i32)std::floor(to.z) },
        ai.moveParams,
        1500);

    if (r.ok) ai.pathAge = 0.f;
    if (r.ok && r.waypoints.size() > 1) {
        world::ai::smoothPath(world, r.waypoints, ai.moveParams);
        ai.path = std::move(r.waypoints);
        ai.pathIndex = 1;
    } else {
        ai.path.clear();
        ai.pathIndex = 0;
    }
    return true;
}

glm::vec3 followPath(const MobAI& ai, const glm::vec3& pos,
                     bool& reachedEnd)
{
    reachedEnd = false;
    if (ai.path.empty() || ai.pathIndex >= (i32)ai.path.size()) {
        reachedEnd = true;
        return {0,0,0};
    }
    glm::vec3 target = glm::vec3(ai.path[ai.pathIndex]) + glm::vec3(0.5f, 0.0f, 0.5f);
    glm::vec3 toT = target - pos;
    toT.y = 0.f;
    f32 d = glm::length(toT);
    if (d < 0.001f) return {0,0,0};
    return toT / d;
}

/// Кого тварь считает добычей.
///
/// Цель была ровно одна — игрок. Волк, забежавший в деревню, проходил
/// сквозь жителей насквозь, а стража рубила его, не получая сдачи:
/// «бой» был избиением в одну калитку и заканчивался всегда одинаково.
/// Теперь добычей считается и житель, и стражник.
struct Prey {
    ecs::Entity e{};
    glm::vec3   pos{0};
    f32         dist = 1e9f;
    bool valid() const { return e.valid(); }
};

/// Недосягаемого по месту (MobAI::isUnreachable) добычей не берёт: иначе
/// стрелок на столбе, что ближе жителя, заслонял бы его собой.
Prey findPrey(ecs::Registry& reg,
              sim::Participants who,
              const glm::vec3& from,
              f32 maxDist,
              const MobAI* mind = nullptr)
{
    Prey best;
    const f32 maxD2 = maxDist * maxDist;

    auto consider = [&](ecs::Entity e, const glm::vec3& p) {
        if (mind && mind->isUnreachable(e)) return;
        const glm::vec3 d = p - from;
        const f32 d2 = glm::dot(d, d);
        if (d2 > maxD2 || d2 >= best.dist * best.dist) return;
        best.e = e; best.pos = p; best.dist = std::sqrt(d2);
    };

    // Участники — все, а не один игрок: у каждого свой шанс стать
    // добычей, и ближайший им станет.
    for (const sim::ParticipantView& p : who) {
        if (!p.entity.valid()) continue;
        auto* hp = reg.get<ecs::Health>(p.entity);
        if (hp && hp->current > 0.f) consider(p.entity, p.position);
    }

    // Жители. Их в деревне два десятка, а перебор идёт два раза в
    // секунду на тварь — это дешевле, чем кажется, и без него
    // деревню некому защищать ОТ КОГО.
    auto& npcs = reg.pool<ecs::NPCTag>();
    for (usize i = 0; i < npcs.size(); ++i) {
        const ecs::Entity e = npcs.entityAt((u32)i);
        auto* hp = reg.get<ecs::Health>(e);
        auto* tf = reg.get<ecs::Transform>(e);
        if (!hp || !tf || hp->current <= 0.f) continue;
        consider(e, tf->position);
    }
    return best;
}

/// Удар моба по цели.
///
/// `poisonDps`/`poisonTime` берутся из определения твари, а не из
/// ветки по её имени: «особая способность» — это свойство, и вторая
/// ядовитая тварь не должна требовать второй ветки.
void mobAttackPlayer(ecs::Registry& reg, ecs::Entity attacker,
                     ecs::Entity target, f32 damage,
                     f32 poisonDps = 0.f, f32 poisonTime = 0.f,
                     bool breaksGuard = false,
                     f32 slowAmount = 0.f, f32 slowTime = 0.f)
{
    auto* h = reg.get<ecs::Health>(target);
    if (!h || h->current <= 0.f) return;

    const auto& d = progression::derivedOf(reg, target);
    if (d.dodgeChance > 0.f &&
        combat::rollCritical(d.dodgeChance,
                             sim::entityKey(reg, content::RAND_DODGE, target,
                                            reg.stableId(attacker)))) {
        return;
    }

    // Сила по месту появления (LOOP-006): урон и яд — с ней.
    const auto* tag = reg.get<MobTag>(attacker);
    const f32 power = tag ? tag->power : 1.f;

    combat::DamageInstance dmg{};
    dmg.amount     = damage * power;
    dmg.type       = poisonTime > 0.f ? combat::DamageType::Poison
                                      : combat::DamageType::Physical;
    dmg.poisonDps  = poisonDps * power;
    dmg.poisonTime = poisonTime;
    dmg.breaksGuard = breaksGuard;
    dmg.slowAmount   = slowAmount;
    dmg.slowDuration = slowTime;
    // Кто ударил — теперь известно. Ноль стоял здесь всегда, и
    // житель, которого грызёт волк, не мог узнать, кто его грызёт.
    dmg.sourceEntity = (u32)attacker;
    dmg.targetEntity = (u32)target;
    combat::applyDamage(reg, target, dmg);
}

/// Куда смотрит цель: у участника — его взгляд (ParticipantView::look),
/// у прочих — куда идут (скорость такта). Поворот модели не годится: его
/// двигает кадр, а не такт (Р3), и без рендера он стоит. Ноль —
/// неизвестно.
glm::vec3 lookOf(ecs::Registry& reg, sim::Participants who, ecs::Entity target) {
    for (const sim::ParticipantView& p : who)
        if (p.entity == target) return p.look;
    if (const auto* v = reg.get<ecs::Velocity>(target)) {
        const glm::vec3 d{ v->linear.x, 0.f, v->linear.z };
        if (glm::dot(d, d) > 0.04f) return glm::normalize(d);
    }
    return glm::vec3(0.f);
}

/// Есть ли преграда выше шага на пути броска: твёрдое на середине роста
/// прямо по ходу. Ступень, которую берут шагом, и стена, вдоль которой
/// скользят, — не преграда.
bool chargeBlocked(world::ChunkManager& world, const glm::vec3& pos, const glm::vec3& dir,
                   const MobDef& def) {
    const glm::vec3 p = pos + dir * (def.bodyRadius + 0.35f) +
                        glm::vec3(0.f, std::max(def.bodyHeight * 0.6f, 1.1f), 0.f);
    world::VoxelReader rd(world);
    return world::blocks().isSolid(rd.at((i32)std::floor(p.x), (i32)std::floor(p.y),
                                         (i32)std::floor(p.z)));
}

/// Верх земли под телом: по середине и углам опоры (полуширина r) —
/// первый твёрдый блок вниз не дальше четырёх, выше из найденных; нет
/// нигде — сама точка. Прыжок над землёй — не высота: бросок тарана и
/// поиск пути мерят до земли под целью (подпрыгнувший — на ней,
/// стоящий на столбе — на столбе, и на самом его краю тоже).
f32 groundUnder(world::ChunkManager& world, const glm::vec3& p, f32 r = 0.3f) {
    world::VoxelReader rd(world);
    const i32 top = (i32)std::floor(p.y + 0.01f) - 1;
    f32 best = -1.0e9f;
    const glm::vec2 at[5] = { { p.x, p.z }, { p.x - r, p.z - r }, { p.x + r, p.z - r },
                              { p.x - r, p.z + r }, { p.x + r, p.z + r } };
    for (const glm::vec2& c : at) {
        const i32 x = (i32)std::floor(c.x), z = (i32)std::floor(c.y);
        i32 y = top;
        for (i32 k = 0; k < 4; ++k, --y)
            if (world::blocks().isSolid(rd.at(x, y, z))) {
                best = std::max(best, (f32)(y + 1));
                break;
            }
    }
    return best > -1.0e8f ? best : p.y;
}

/// Куда искать путь к цели: клетка земли под ней. Путь к клетке ног
/// подпрыгнувшей цели срывался — на воздухе стоять нельзя, — и погоня
/// считала досягаемую цель недосягаемой (проверяющий PR #229).
glm::vec3 pathGoal(world::ChunkManager& world, const glm::vec3& target) {
    return { target.x, groundUnder(world, target), target.z };
}

/// Сколько блоков твари падать не страшно; глубже — обрыв.
constexpr i32 SAFE_DROP = 3;

/// Край по ходу: в шаге впереди — обрыв глубже SAFE_DROP, вода или
/// лава. Стена и ступень — не край: их берёт и обходит движение.
/// Тварь уже в воде — края нет: выбираться ей куда угодно. Чанк не
/// построен — стена: он читается твёрдым (граница мира,
/// ChunkManager::boundaryBlock), туда не отходят и не падают.
bool edgeAhead(world::VoxelReader& rd, const glm::vec3& pos, const glm::vec3& dir,
               const MobDef& def) {
    const auto& blocks = world::blocks();
    const i32 feet = (i32)std::floor(pos.y + 0.01f);
    if (blocks.get(rd.at((i32)std::floor(pos.x), feet, (i32)std::floor(pos.z))).isLiquid())
        return false;
    const glm::vec3 p = pos + dir * (def.bodyRadius + 0.6f);
    const i32 x = (i32)std::floor(p.x), z = (i32)std::floor(p.z);
    for (i32 y = feet + 1; y >= feet - 1 - SAFE_DROP; --y) {
        const world::BlockDef& b = blocks.get(rd.at(x, y, z));
        if (b.isLiquid()) return true;
        if (b.isSolid) return false;
    }
    return true;
}

bool edgeAhead(world::ChunkManager& world, const glm::vec3& pos, const glm::vec3& dir,
               const MobDef& def) {
    world::VoxelReader rd(world);
    return edgeAhead(rd, pos, dir, def);
}

/// Куда отходить, не сорвавшись: прямо по dir, а там край (edgeAhead) —
/// под 45°, потом под 90° в одну и в другую сторону. Некуда — нуль:
/// стоит у края, а не прыгает с него. Без поиска пути: отход — на
/// несколько шагов, путь ради них не ищут.
glm::vec3 safeStep(world::ChunkManager& world, const glm::vec3& pos, const glm::vec3& dir,
                   const MobDef& def) {
    constexpr f32 DIAG = 0.70710678f;
    const glm::vec3 side{ -dir.z, 0.f, dir.x };
    const glm::vec3 tries[] = { dir, (dir + side) * DIAG, (dir - side) * DIAG, side, -side };
    world::VoxelReader rd(world);
    for (const glm::vec3& d : tries)
        if (!edgeAhead(rd, pos, d, def)) return d;
    return glm::vec3(0.f);
}

/// Колонна зала под ударом тарана (ROADMAP 3.2.10): целая — рушится
/// до основания, основание — щебень. Правка мира (setVoxel) — та же,
/// что у игрока: рухнувшая колонна остаётся рухнувшей и после
/// загрузки. @return рухнула ли сейчас.
bool breakPillar(world::ChunkManager& world, ecs::Registry* reg, BossFight& bf, const glm::vec3& at) {
    if (!bf.layout) return false;
    const world::DungeonLayout L = world::dungeonLayout(bf.hall.x, bf.hall.y, bf.siteSeed);
    const i32 x = (i32)std::floor(at.x), z = (i32)std::floor(at.z);
    for (u32 i = 0; i < L.pillarCount; ++i) {
        const glm::ivec2 c = L.pillars[i];
        if (x < c.x - 1 || x > c.x + 2 || z < c.y - 1 || z > c.y + 2) continue;
        if (!world::blocks().isSolid(world.getVoxel(c.x, L.floorY + 2, c.y))) return false;
        for (i32 y = L.floorY + world::DUNGEON_HALL_HEIGHT - 1; y >= L.floorY; --y)
            for (i32 dz = 0; dz <= 1; ++dz)
                for (i32 dx = 0; dx <= 1; ++dx) {
                    const u16 was = world.getVoxel(c.x + dx, y, c.y + dz);
                    world.setVoxel(c.x + dx, y, c.y + dz, y == L.floorY ? world::GRAVEL : world::AIR);
                    if (was != world::AIR && (y + dx + dz) % 3 == 0)
                        world::burst(reg, world::blockBreakBurstOf({ c.x + dx, y, c.y + dz }, was));
                }
        world::sound(reg, world::Sound::BlockBreak,
                     glm::vec3((f32)c.x + 1.f, (f32)L.floorY + 3.f, (f32)c.y + 1.f), 0.f, 0,
                     world::DUNGEON_BRICK);
        ++bf.pillarsDown;
        LOGI("Колонна зала (%d, %d) рухнула под тараном", c.x, c.y);
        return true;
    }
    return false;
}

/// Такт встречи с боссом (ROADMAP 3.2.10): фаза — по здоровью в любом
/// состоянии; отдых тарана; метки обвала — пыль сыплется, срок вышел —
/// камень бьёт тех, кто под ним; новый раунд обвала с фазы rockPhase,
/// пока цель в зале. Камни бьют участников: зал — их бой.
void tickBossFight(ecs::Registry& reg, sim::Participants who, ecs::Entity e, MobAI& ai,
                   const MobDef& def, BossFight& bf, const ecs::Health& hp,
                   ecs::Entity target, const glm::vec3& targetPos, f32 dt) {
    bf.chargeRest = std::max(0.f, bf.chargeRest - dt);
    ai.phaseRoarTimer = std::max(0.f, ai.phaseRoarTimer - dt);
    const u8 phase = bossPhaseFor(hp.current / hp.max, def.phaseCount);
    if (phase > ai.bossPhase) {
        ai.bossPhase = phase;
        ai.phaseRoarTimer = def.roarPhase;
        ai.swing.cancel();
        LOGI("Босс %s переходит в фазу %u", def.name, (u32)phase + 1);
        // Со второй фазы — помощники профиля (их ставит Spawner).
        if (phase >= 1 && !bf.helpersRaised) {
            bf.helpersRaised = true;
            bf.helpersDue = bf.helpers;
        }
    }

    for (BossFight::Rock& r : bf.rocks) {
        if (r.timer < 0.f) continue;
        r.timer -= dt;
        r.dust -= dt;
        if (r.dust <= 0.f) {
            r.dust = 0.12f;
            // Пыль с потолка и облачко на полу: метку видно, откуда бы
            // ни смотрел.
            world::Burst fall;
            fall.origin  = r.at + glm::vec3(0.f, (f32)world::DUNGEON_HALL_HEIGHT - 0.6f, 0.f);
            fall.dir     = glm::vec3(0.f, -1.f, 0.f);
            fall.count   = 2;
            fall.speed   = 1.5f;
            fall.spread  = 0.35f;
            fall.size    = 0.07f;
            fall.life    = 0.9f;
            fall.gravity = 9.f;
            fall.color   = 0x8C867EFFu;
            world::burst(reg, fall);
            world::Burst puff = fall;
            puff.origin  = r.at + glm::vec3(0.f, 0.08f, 0.f);
            puff.dir     = glm::vec3(0.f, 1.f, 0.f);
            puff.speed   = 0.6f;
            puff.spread  = 0.9f;
            puff.gravity = -0.4f;
            puff.life    = 0.5f;
            world::burst(reg, puff);
        }
        if (r.timer > 0.f) continue;
        r.timer = -1.f;
        for (const sim::ParticipantView& pv : who) {
            const glm::vec3 d = pv.position - r.at;
            if (d.x * d.x + d.z * d.z > def.rockRadius * def.rockRadius || std::fabs(d.y) > 2.5f)
                continue;
            combat::DamageInstance dmg{};
            dmg.amount       = def.rockDamage;
            dmg.type         = combat::DamageType::Physical;
            dmg.sourceEntity = (u32)e;
            dmg.targetEntity = (u32)pv.entity;
            dmg.sourceName   = "Rockfall";
            if (combat::applyDamage(reg, pv.entity, dmg) > 0.f)
                world::soundFor(reg, reg.stableId(pv.entity), world::Sound::PlayerHurt);
        }
        const glm::ivec3 cell{ (i32)std::floor(r.at.x), (i32)std::floor(r.at.y), (i32)std::floor(r.at.z) };
        world::broke(reg, cell, world::STONE, r.at);
    }

    // Обвал — из свода зала подземелья (bf.layout): во дворе замка и в
    // дереве Владыка, выпавший по зерну, камней с неба не зовёт.
    if (!bf.layout || def.rockPhase == 0 || ai.bossPhase + 1 < def.rockPhase || !target.valid()) return;
    // Цель — в зале: обвал — часть этого боя, а не погони по ходам.
    const f32 reach = (f32)world::DUNGEON_HALL_HALF + 1.f;
    if (std::fabs(targetPos.x - ((f32)bf.hall.x + 0.5f)) > reach ||
        std::fabs(targetPos.z - ((f32)bf.hall.y + 0.5f)) > reach)
        return;
    bf.rockCooldown -= dt;
    if (bf.rockCooldown > 0.f) return;
    bf.rockCooldown = def.rockEvery;
    const u32 round = bf.rockRound++;
    const f32 lo = (f32)world::DUNGEON_HALL_HALF - 0.5f;
    for (u32 n = 0; n < def.rockCount; ++n) {
        BossFight::Rock* slot = nullptr;
        for (BossFight::Rock& r : bf.rocks)
            if (r.timer < 0.f) { slot = &r; break; }
        if (!slot) break;
        glm::vec3 at = targetPos;
        if (n > 0) {
            // Остальные — по ключу босса, раунда и номера: тот же бой —
            // те же метки, при любом порядке обработки тварей.
            const u64 kx = sim::entityKey(reg, content::RAND_BOSS_ROCKS, e, (u64)round * 16u + n * 2u);
            const u64 kz = sim::entityKey(reg, content::RAND_BOSS_ROCKS, e, (u64)round * 16u + n * 2u + 1u);
            at.x += (f32)((i32)sim::belowOf(kx, 9) - 4);
            at.z += (f32)((i32)sim::belowOf(kz, 9) - 4);
        }
        at.x = std::clamp(at.x, (f32)bf.hall.x + 0.5f - lo, (f32)bf.hall.x + 0.5f + lo);
        at.z = std::clamp(at.z, (f32)bf.hall.y + 0.5f - lo, (f32)bf.hall.y + 0.5f + lo);
        at.y = (f32)bf.floorY;
        slot->at = at;
        slot->timer = def.rockWarn;
        slot->dust = 0.f;
    }
}

/// Выстрел лучника: стрела из-под глаз в середину цели, с поправкой
/// на падение — та же тяжесть, что у стрел игрока (combat::Projectile).
/// Стрела — снаряд враждебной стороны: её принимает защита цели.
void mobShoot(ecs::Registry& reg, ecs::Entity shooter, const MobDef& def,
              const glm::vec3& from, const glm::vec3& targetPos)
{
    constexpr f32 ARROW_GRAVITY = combat::PROJECTILE_GRAVITY;
    const glm::vec3 origin = from + glm::vec3(0.f, def.eyeHeight * 0.9f, 0.f);
    glm::vec3 aim = targetPos + glm::vec3(0.f, 1.0f, 0.f);
    const f32 dist = glm::length(aim - origin);
    const f32 t = dist / std::max(1.f, def.style.shotSpeed);
    aim.y += 0.5f * ARROW_GRAVITY * t * t;
    glm::vec3 dir = aim - origin;
    const f32 len = glm::length(dir);
    if (len < 1e-3f) return;
    dir /= len;

    combat::ProjectileSpawnParams p;
    p.weaponId     = def.weaponId;
    p.origin       = origin + dir * 0.6f;
    p.direction    = dir;
    p.ownerEntity  = (u32)shooter;
    p.ownerFaction = combat::Faction::Hostile;
    const auto* tag = reg.get<MobTag>(shooter);
    p.damage.amount       = def.attackDamage * (tag ? tag->power : 1.f);
    p.damage.type         = combat::DamageType::Physical;
    p.damage.sourceEntity = (u32)shooter;
    p.speed       = def.style.shotSpeed;
    p.gravity     = ARROW_GRAVITY;
    p.lifeTime    = 3.f;
    p.colorRGBA   = 0xC0A080FF;
    p.scale       = 0.15f;
    combat::spawnProjectile(reg, p);
    world::sound(reg, world::Sound::ArrowShoot, origin);
}

} // namespace

std::vector<GroupFight> groupAttackers(ecs::Registry& reg) {
    std::vector<GroupFight> out;
    auto& tags = reg.pool<MobTag>();
    for (usize i = 0; i < tags.size(); ++i) {
        const ecs::Entity e = tags.entityAt((u32)i);
        const MobTag* tag = tags.get(e);
        if (!tag || tag->group == 0) continue;
        const auto* ag = reg.get<AIAgent>(e);
        auto it = std::lower_bound(out.begin(), out.end(), tag->group,
                                   [](const GroupFight& g, u64 key) { return g.group < key; });
        if (it == out.end() || it->group != tag->group) it = out.insert(it, GroupFight{ tag->group });
        if (ag && ag->state == AIAgent::Attack) {
            ++it->fighting;
            it->members |= 1u << (tag->member & 31u);
        }
    }
    return out;
}

void dealDamage(ecs::Registry& reg, ecs::Entity target, f32 dmg) {
    combat::DamageInstance d{};
    d.amount = dmg;
    d.type   = combat::DamageType::Physical;
    combat::applyDamage(reg, target, d);
}

void updateMobs(world::ChunkManager& world,
                ecs::Registry& reg,
                sim::Participants who,
                f32 dt)
{
    auto& pool = reg.pool<MobAI>();
    const usize n = pool.size();
    std::vector<ecs::Entity> toRemove;

    // Общее маленькое состояние групп — сколько членов уже в бою, по
    // состояниям до хода: каждая тварь читает одно и то же, в каком бы
    // порядке её ни считали.
    const std::vector<GroupFight> fighting = groupAttackers(reg);
    auto fightOf = [&](u64 group) -> GroupFight {
        const auto it = std::lower_bound(fighting.begin(), fighting.end(), group,
                                         [](const GroupFight& g, u64 key) { return g.group < key; });
        return it != fighting.end() && it->group == group ? *it : GroupFight{ group };
    };

    for (usize i = 0; i < n; ++i) {
        ecs::Entity e = pool.entityAt((u32)i);
        auto* ai = pool.get(e);
        auto* tf = reg.get<Transform>(e);
        auto* vel = reg.get<Velocity>(e);
        auto* hp = reg.get<Health>(e);
        auto* tag = reg.get<MobTag>(e);
        auto* agent = reg.get<AIAgent>(e);
        auto* se = reg.get<combat::StatusEffects>(e);

        if (!ai || !tf || !vel || !hp || !tag || !agent) continue;
        // Пятиться лицом к цели — решение этого такта: ставит его ход
        // ниже, если пятится.
        if (auto* fc = reg.get<ecs::Facing>(e)) fc->faceSet = false;

        const MobDef& def = mobRegistry().get(tag->id);
        if (tag->id == MOB_NONE) continue;
        // Чанк под тварью не построен — мир о нём знает одно «камень до
        // потолка», и шаг по нему выталкивал тело вверх: хозяин зала, от
        // которого отошли за круг выгрузки, всплывал из подземелья и
        // стоял на поверхности (аудит AA-готовности, COMBAT-007). Ждёт,
        // как ждёт тело игрока, пока чанк не построится.
        // И чанки вокруг: коробка у границы задевает соседний, и
        // непостроенный выталкивал тварь вверх спасением из блока.
        if (agent->state != AIAgent::Dead &&
            !world.isReadyAround(tf->position.x, tf->position.z, world::ChunkManager::BODY_READY_MARGIN)) {
            vel->linear = glm::vec3(0.f);
            continue;
        }
        // Архетип особи — поправки к поведению вида (mob_def.h):
        // дальность тревоги, порог отхода, дистанция, рывок, засада,
        // привязь к месту; у мирных — робость и любопытство.
        const Archetype& arch = mobRegistry().archetype(tag->archetype);
        const f32 aggroRange = def.aggroRange * arch.aggroMult;
        // Защитник места (leash) замечает и гонит только тех, кто у его
        // места: иначе у края привязи он метался бы — домой, снова в
        // погоню — и искал путь то туда, то обратно.
        //
        // Хозяин зала держится места встречи (COMBAT-005): прежде он
        // уходил за игроком в коридор и стоял там, где его потерял, — бой
        // с колоннами, обвалом и лавой переезжал из зала в ход.
        BossFight* bf = def.isBoss ? reg.get<BossFight>(e) : nullptr;
        auto nearHome = [&](const glm::vec3& p) {
            if (bf && bf->leash > 0.f)
                return std::fabs(p.x - ((f32)bf->hall.x + 0.5f)) <= bf->leash &&
                       std::fabs(p.z - ((f32)bf->hall.y + 0.5f)) <= bf->leash;
            return arch.leash <= 0.f || glm::length(p - ai->homePos) <= arch.leash;
        };
        // Недосягаемый по месту (MobAI::unreachable) забыт, когда пал,
        // ушёл с того места, спустился или подошёл на удар; пока
        // помнится — его не замечают заново, не берут добычей и на его
        // удары не бросаются, кого бы тварь ни выбрала целью. За
        // привязью — не память: недосягаемость держит сама привязь, а
        // шагнувшую внутрь цель тварь достаёт сразу.
        for (MobAI::Unreachable& u : ai->unreachable) {
            if (!u.who.valid()) continue;
            const auto* utf = reg.alive(u.who) ? reg.get<Transform>(u.who) : nullptr;
            const auto* uhp = utf ? reg.get<Health>(u.who) : nullptr;
            if (!uhp || uhp->current <= 0.f) { u.who = ecs::Entity{}; continue; }
            glm::vec3 gap = utf->position - tf->position;
            const f32 rise = gap.y;
            gap.y = 0.f;
            const f32 shift = glm::length(utf->position - u.at);
            // Подошёл на удар — только сам (сдвинулся с места) и без
            // преграды у ног: стрелок у окна бункера, к которому подошла
            // тварь, досягаемым не становится.
            if (shift >= RECOVER_MOVED || utf->position.y < u.at.y - RECOVER_DROP ||
                (shift >= 1.f && std::fabs(rise) < 1.f &&
                 glm::length(gap) <= def.attackRange + 0.4f &&
                 hasLOS(world, tf->position + glm::vec3(0.f, 0.3f, 0.f),
                        utf->position + glm::vec3(0.f, 0.3f, 0.f))))
                u.who = ecs::Entity{};
        }
        auto blockedBy = [&](ecs::Entity who) { return ai->isUnreachable(who); };
        // Удар с источником (не лава, не ловушка) — отметка; по ней
        // память удара и «недавно ранил».
        if (se && se->hitsBySource != ai->hitsSeen) {
            ai->hitsSeen = se->hitsBySource;
            ai->sinceHit = 0.f;
        } else {
            ai->sinceHit += dt;
        }

        if (hp->invulnTime > 0.f) hp->invulnTime = std::max(0.f, hp->invulnTime - dt);
        if (ai->damageFlash > 0.f) ai->damageFlash = std::max(0.f, ai->damageFlash - dt);
        if (ai->attackCooldown > 0.f) ai->attackCooldown -= dt;
        if (ai->repathCooldown > 0.f) ai->repathCooldown -= dt;
        ai->pathRhythm.tick(rhythmKey(*ai, *tag));
        if (ai->roleTime > 0.f) ai->roleTime -= dt;
        ai->stateTime += dt;
        const CombatStyle& style = def.style;

        glm::vec3 pos = tf->position;
        const physics::CreatureBody body = bodyOf(def);
        // Опору и воду считает physics::stepCreature в конце кадра:
        // угадывать их по одному блоку под центром нельзя. Прежняя
        // догадка объявляла тварь стоящей, пока она падала сквозь
        // верхнюю половину блока, — скорость обнулялась, и тварь
        // зависала в воздухе на полблока над землёй.
        if (auto* lo = reg.get<ecs::Locomotion>(e)) lo->grounded = ai->onGround();
        if (ai->jumpCooldown > 0.f) ai->jumpCooldown -= dt;
        if (ai->targetCooldown > 0.f) ai->targetCooldown -= dt;

        if (agent->state == AIAgent::Dead) {
            ai->deathTimer += dt;

            // ---- Phase 12: дроп лута ----
            if (!ai->lootDropped) {
                ai->lootDropped = true;

                std::vector<items::ItemStack> drops;
                // Ключ — убитый и такт смерти: добыча одна и та же, кто
                // бы ни считал.
                items::loot().get(tag->id).roll(drops, 1.0f,
                                                sim::entityKey(reg, content::RAND_LOOT, e));

                if (!drops.empty()) {
                    glm::vec3 dropPos = tf->position + glm::vec3(0.f, 0.6f, 0.f);
                    for (usize k = 0; k < drops.size(); ++k) {
                        const auto& s = drops[k];
                        if (s.empty()) continue;

                        // Детерминированный разброс
                        u32 seed1 = (u32)((e * 17u) ^ ((u32)s.itemId * 31u) ^ (u32)k);
                        u32 seed2 = (u32)((e * 23u) ^ ((u32)s.itemId * 37u) ^ (u32)k);

                        f32 rx = ((f32)(seed1 % 100) / 100.f - 0.5f) * 2.0f;
                        f32 rz = ((f32)(seed2 % 100) / 100.f - 0.5f) * 2.0f;
                        glm::vec3 v{ rx * 2.f, 3.0f + (f32)(seed1 % 100) / 100.f, rz * 2.f };

                        const ecs::Entity pk = items::spawnPickup(reg, dropPos, s, v);
                        // Добыча хозяина подземелья не истлевает: босс
                        // один и не вернётся, а бой с ним может кончиться
                        // бегством за зельями.
                        if (def.isBoss)
                            if (auto* ip = reg.get<items::ItemPickup>(pk)) ip->waits = true;
                    }
                }
            }

            if (ai->deathTimer > 1.6f) {
                toRemove.push_back(e);
            }
            vel->linear = glm::vec3(0);
            continue;
        }

        f32 speedMult = 1.f;
        bool stunned = false;
        if (se) {
            speedMult = se->speedMult();
            stunned = se->stunned();
            if (se->flashTimer > 0.f) {
                ai->damageFlash = std::max(ai->damageFlash, HIT_FLASH_S);
            }
        }

        const bool isHostile = def.hostile;

        // ---- Кого преследуем ----
        //
        // Цель выбирается раз в полсекунды и живёт между кадрами:
        // иначе волк, бегущий к жителю, каждый кадр переобувался бы
        // на игрока и обратно и топтался бы между ними.
        // Без выбранной добычи тварь смотрит на ближайшего участника;
        // нет участников — смотреть не на кого, и цель уходит так
        // далеко, что ни одна дальность её не достанет.
        const sim::ParticipantView* nearest = sim::nearestParticipant(who, pos);
        glm::vec3 targetPos = nearest ? nearest->position
                                      : pos + glm::vec3(1.0e5f, 0.f, 1.0e5f);
        ecs::Entity targetEntity = nearest ? nearest->entity : ecs::Entity{};
        if (isHostile) {
            // Сдача. Кто ударил — того и грызём: волк, которого рубит
            // стражник, разворачивался обратно к жителю и подставлял
            // спину. Теперь бой идёт в обе стороны.
            // Память удара — LOSE_TARGET_S после последнего: дольше не
            // ранил — потерян, как невидимый (решение автора 5 ноября
            // 2026). Сам lastAttacker остаётся: по нему награда за
            // добивание ядом и весть о павшем хозяине.
            if (se && se->lastAttacker != 0 && ai->sinceHit <= LOSE_TARGET_S) {
                const ecs::Entity atk = reg.fromId(se->lastAttacker);
                auto* ahp = reg.get<Health>(atk);
                auto* atf = reg.get<Transform>(atk);
                const bool alive = ahp && atf && ahp->current > 0.f && atk != e &&
                    glm::length(atf->position - pos) < aggroRange * 1.6f;
                // Ударил из-за привязи — недосягаем (решение автора
                // 5 ноября 2026): лучник в дальности выстрела отвечает
                // стрелой (погоня у привязи переходит в выстрел),
                // остальные отходят домой восстановиться — стоять под
                // стрелами незачем. Недосягаемый по месту — то же, пока
                // стоит, где стоял. Лучнику нужен и луч: вне боя он
                // проверяется так же, раз в LOS_CHECK_S, — иначе лучник,
                // потерявший стрелка из виду, метался бы между погоней
                // и домом.
                const bool beyond = alive && (!nearHome(atf->position) || blockedBy(atk));
                bool archerReach = false;
                if (beyond && style.role == CombatRole::Archer &&
                    glm::length(atf->position - pos) <= style.keepMax + 2.f) {
                    if (agent->state != AIAgent::Chase && agent->state != AIAgent::Attack) {
                        ai->losTimer -= dt;
                        if (ai->losTimer <= 0.f) {
                            ai->losTimer = LOS_CHECK_S;
                            ai->seesTarget = hasLOS(world, pos + glm::vec3(0, def.eyeHeight, 0),
                                                    atf->position + glm::vec3(0, 1.f, 0));
                        }
                    }
                    archerReach = ai->seesTarget;
                }
                const bool unreachableHit = beyond && !archerReach;
                if (unreachableHit) {
                    ai->recovering = true;
                    const bool headingHome = agent->state == AIAgent::Patrol &&
                        glm::length(ai->wanderTarget - ai->homePos) < 0.5f;
                    if ((agent->state == AIAgent::Idle || agent->state == AIAgent::Patrol) &&
                        !headingHome && glm::length(pos - ai->homePos) > 2.f) {
                        agent->state = AIAgent::Patrol;
                        ai->wanderTarget = ai->homePos;
                        ai->stateTime = 0.f;
                        ai->repathCooldown = 0.f;
                    }
                }
                if (alive && !unreachableHit)
                {
                    ai->target = atk;
                    ai->targetCooldown = 1.5f;
                    if (agent->state == AIAgent::Idle ||
                        agent->state == AIAgent::Patrol)
                    {
                        agent->state = AIAgent::Chase;
                        ai->stateTime = 0.f;
                        ai->repathCooldown = 0.f;
                        // Ударили — не до выжидания.
                        ai->holdLeft = 0.f;
                        // Видна ли цель — проверить сразу; свежий удар
                        // начинает счёт невидимости заново, память удара
                        // — нет (иначе «ударил и спрятался» держал бы
                        // погоню вечно).
                        ai->losTimer = 0.f;
                        if (ai->sinceHit <= 0.f) ai->unseenTime = 0.f;
                    }
                }
            }
            if (ai->targetCooldown <= 0.f) {
                const Prey p = findPrey(reg, who, pos, aggroRange * 1.6f, ai);
                ai->target = p.valid() ? p.e : ecs::Entity{};
                ai->targetCooldown = 0.5f;
            }
            if (ai->target.valid()) {
                auto* ttf = reg.get<Transform>(ai->target);
                auto* thp = reg.get<Health>(ai->target);
                if (ttf && thp && thp->current > 0.f) {
                    targetPos = ttf->position;
                    targetEntity = ai->target;
                } else {
                    ai->target = ecs::Entity{};
                }
            }
        }
        const f32 distToPlayer = glm::length(targetPos - pos);

        // ---- Видит ли цель и не потерял ли её ----
        //
        // Луч — дорогой, раз в LOS_CHECK_S. Цель не видна дольше
        // LOSE_TARGET_S — потеряна: тварь идёт домой, снова заметит —
        // только глазами (решение автора 5 ноября 2026).
        if (isHostile && targetEntity.valid() &&
            (agent->state == AIAgent::Chase || agent->state == AIAgent::Attack)) {
            ai->losTimer -= dt;
            if (ai->losTimer <= 0.f) {
                ai->losTimer = LOS_CHECK_S;
                ai->seesTarget = hasLOS(world, pos + glm::vec3(0, def.eyeHeight, 0),
                                        targetPos + glm::vec3(0, 1.f, 0));
            }
            ai->unseenTime = ai->seesTarget ? 0.f : ai->unseenTime + dt;
            if (ai->unseenTime > LOSE_TARGET_S) {
                // И память удара — тоже: иначе ответ на удар вернул бы
                // погоню в следующем же такте. Свежий удар вернёт.
                ai->sinceHit = 1.0e9f;
                agent->state = AIAgent::Patrol;
                ai->wanderTarget = ai->homePos;
                ai->stateTime = 0.f;
                ai->repathCooldown = 0.f;
                ai->target = ecs::Entity{};
                ai->targetCooldown = 2.f;
                ai->unseenTime = 0.f;
                ai->stallTime = 0.f;
                ai->bestDist = 1.0e9f;
            }
        } else if (agent->state == AIAgent::Idle) {
            // Счёт невидимости — заново в покое и при входе в погоню
            // глазами или от свежего удара: отскок в Patrol (отход от
            // недосягаемой цели) погоню не обнуляет. Луч в покое не
            // считается видимым заранее: его держит лучник (выше).
            ai->unseenTime = 0.f;
        }
        // Отходит восстановиться — лечится, пока не полон и не в бою.
        // Целая тварь к столбу не возвращается и так: недосягаемого
        // держит память (blockedBy), а не отход.
        if (ai->recovering) {
            if (agent->state == AIAgent::Chase || agent->state == AIAgent::Attack ||
                hp->current >= hp->max)
                ai->recovering = false;
            else
                hp->current = std::min(hp->max, hp->current + RECOVER_PER_S * hp->max * dt);
        }
        // Сближение считается заново в каждой погоне.
        if (agent->state != AIAgent::Chase) {
            ai->stallTime = 0.f;
            ai->bestDist = 1.0e9f;
            ai->pathAge = 0.f;
            ai->stallFrom = pos;
            ai->searchedFor = ecs::Entity{};
        } else {
            // Стареет во всей погоне, а не только в подходе: пятящийся
            // лучник путь не ищет, и найденный раньше не должен
            // казаться свежим.
            ai->pathAge += dt;
        }

        // Встреча с боссом в зале: фаза, отдых тарана, обвал.
        if (bf) tickBossFight(reg, who, e, *ai, def, *bf, *hp, targetEntity, targetPos, dt);
        // Спящий хозяин зала (профиль sleep) встаёт на шум: подошли
        // ближе wakeRange или ударили. До тех пор — как оглушённый:
        // не ходит и не бьёт.
        if (bf && bf->asleep) {
            if ((nearest && distToPlayer < bf->wakeRange) || hp->current < hp->max) {
                bf->asleep = false;
                ai->phaseRoarTimer = def.roarWake;
                world::sound(reg, world::Sound::MobAttack, tf->position);
                LOGI("Босс %s проснулся", def.name);
            } else {
                stunned = true;
            }
        }

        // Гоблин (stalker): стережёт ли цель его взглядом — он в конусе
        // её взгляда. Не знаем, куда она смотрит, — не стережёт.
        ai->watched = false;
        if (style.role == CombatRole::Stalker && targetEntity.valid()) {
            glm::vec3 look = lookOf(reg, who, targetEntity); look.y = 0.f;
            glm::vec3 toMe = pos - targetPos; toMe.y = 0.f;
            const f32 ll = glm::length(look), lm = glm::length(toMe);
            if (ll > 1e-3f && lm > 1e-3f)
                ai->watched = glm::dot(look / ll, toMe / lm) >
                              std::cos(style.watchAngle * 0.01745329252f);
        }

        // Отход раненого — по порогу архетипа: осторожный уходит рано,
        // отчаянный (0) не уходит вовсе.
        const bool wantFlee = isHostile &&
            (hp->current / hp->max < arch.fleeBelow) &&
            (agent->state == AIAgent::Chase || agent->state == AIAgent::Attack);

        if (wantFlee && agent->state != AIAgent::Flee) {
            agent->state = AIAgent::Flee;
            ai->stateTime = 0.f;
            ai->repathCooldown = 0.f;
        }

        // ---- Замах: ровно один тик за кадр ----
        //
        // Вне состояния Attack замаха быть не может: у сбежавшей или
        // отвлёкшейся твари рука не должна остаться занесённой, а
        // удар — прилететь из другого состояния. Оглушённый удара не
        // доводит тем более: иначе стан ничего не решал бы — тварь
        // замерла бы и всё равно ударила, когда замах дотикает.
        if (stunned || agent->state != AIAgent::Attack) ai->swing.cancel();
        // Фаза роли живёт только в погоне: оглушённый, бегущий и
        // забывший цель начинают её заново.
        if (stunned || agent->state != AIAgent::Chase) ai->rolePhase = RolePhase::None;
        const bool swingStruck = ai->swing.tick(dt);

        // ---- Фехтовальщик: защита спереди ----
        //
        // Поднята в бою у цели, к цели лицом; опущена в замахе и
        // guardOpen секунд после удара — окно для ответа — и у
        // оглушённого (пробитого или отбитого). С поднятой защитой
        // подходит медленнее, как и игрок. Выносливость, которой её
        // держат, восстанавливает он сам: прогрессии у тварей нет.
        // Сама защита ставится после хода автомата (ниже): замах,
        // начатый в этом такте, обязан её опустить в этом же такте.
        combat::GuardState* fencerGuard = style.role == CombatRole::Fencer
                                        ? reg.get<combat::GuardState>(e) : nullptr;
        if (fencerGuard && fencerGuard->up) speedMult *= combat::GUARD_SPEED_MULT;
        if (style.role == CombatRole::Fencer)
            if (auto* sta = reg.get<ecs::Stamina>(e))
                sta->current = std::min(sta->max, sta->current + sta->regen * dt);

        if (stunned) {
            vel->linear.x *= std::exp(-8.f * dt);
            vel->linear.z *= std::exp(-8.f * dt);
        } else {
            // ---- Самолечение ----
        //
        // Свойство твари, а не ветка по имени: у кого healPeriod
        // больше нуля, тот и лечится. Лечится, только когда ей и
        // правда плохо, — иначе полоска здоровья стояла бы полной
        // весь бой, и убить такую тварь было бы нельзя вовсе.
        if (def.healPeriod > 0.f && def.healAmount > 0.f) {
            ai->healCooldown -= dt;
            auto* mh = reg.get<ecs::Health>(e);
            const bool wants = mh && mh->current > 0.f && ai->healCooldown <= 0.f &&
                               mh->current < mh->max * def.healBelow;
            if (style.role == CombatRole::Poisoner && mh) {
                // Отравительница лечится не сразу: стоит и готовит
                // лечение healPrep секунд — это видно и слышно; удар в
                // это время его сбивает, и следующая попытка — через
                // полсрока.
                if (ai->healPrep > 0.f) {
                    if (mh->current < ai->healFrom - 0.01f) {
                        ai->healPrep = 0.f;
                        ai->healCooldown = def.healPeriod * style.healRetry;
                        world::sound(reg, world::Sound::MobHurt, tf->position);
                    } else {
                        ai->healPrep -= dt;
                        if (ai->healPrep <= 0.f) {
                            ai->healPrep = 0.f;
                            mh->current = std::min(mh->max, mh->current + def.healAmount * tag->power);
                            ai->healCooldown = def.healPeriod;
                            // Лечение видно: зелёная вспышка на ней.
                            combat::spawnHitFx(reg, tf->position + glm::vec3(0.f, def.bodyHeight * 0.6f, 0.f),
                                               0x60FF90FF, 0.3f, 1.4f, 0.4f);
                        }
                    }
                } else if (wants) {
                    ai->healPrep = style.healPrep;
                    ai->healFrom = mh->current;
                    world::sound(reg, world::Sound::SpellCast, tf->position, 0.f,
                                 (u32)combat::DamageType::Poison);
                }
            } else if (wants) {
                mh->current = std::min(mh->max, mh->current + def.healAmount * tag->power);
                ai->healCooldown = def.healPeriod;
            }
        }

        switch (agent->state) {
            case AIAgent::Idle: {
                vel->linear.x *= std::exp(-6.f * dt);
                vel->linear.z *= std::exp(-6.f * dt);

                // Порог, угол и радиус — три броска одного ключа:
                // тварь, такт.
                const u64 key = sim::entityKey(reg, content::RAND_MOB_IDLE, e);
                // Хозяин зала вне места встречи (отогнан тараном, потерял
                // цель за дверью) — домой, а не стоять в коридоре. Пути
                // домой нет — следующая попытка через секунду, а не каждый
                // такт: поиск пути делит общий бюджет.
                if (bf && !nearHome(pos) && ai->stateTime > 1.f) {
                    agent->state = AIAgent::Patrol;
                    ai->stateTime = 0.f;
                    ai->wanderTarget = ai->homePos;
                    ai->repathCooldown = 0.f;
                    break;
                }
                // В засаде не бродят: стоят, пока добыча не подойдёт.
                // Хозяин зала стережёт середину (профиль wait) или
                // обходит колонны по кругу (prowl).
                if (!arch.ambush && !(bf && !bf->prowl) &&
                    ai->stateTime > sim::rangeOf(sim::subKey(key, 0),
                                                 IDLE_TIME_MIN, IDLE_TIME_MAX)) {
                    agent->state = AIAgent::Patrol;
                    ai->stateTime = 0.f;
                    f32 a = sim::rangeOf(sim::subKey(key, 1), 0.f, 6.28318f);
                    f32 r = sim::rangeOf(sim::subKey(key, 2), 3.f, WANDER_RADIUS);
                    ai->wanderTarget = ai->homePos +
                        glm::vec3(std::cos(a) * r, 0, std::sin(a) * r);
                    if (bf) {
                        constexpr i32 R = world::DUNGEON_HALL_RING;
                        constexpr i32 RING[4][2] = { { R, R }, { -R, R }, { -R, -R }, { R, -R } };
                        const auto& c = RING[bf->prowlStep++ % 4u];
                        ai->wanderTarget = { (f32)(bf->hall.x + c[0]) + 0.5f, (f32)bf->floorY,
                                             (f32)(bf->hall.y + c[1]) + 0.5f };
                    }
                    ai->repathCooldown = 0.f;
                }

                if (isHostile && distToPlayer < aggroRange && nearHome(targetPos) &&
                    !blockedBy(targetEntity)) {
                    if (hasLOS(world, pos + glm::vec3(0, def.eyeHeight, 0),
                                     targetPos + glm::vec3(0, 1.f, 0))) {
                        agent->state = AIAgent::Chase;
                        ai->stateTime = 0.f;
                        ai->repathCooldown = 0.f;
                        ai->holdLeft = arch.holdTime;
                        // Заметил глазами — видит, и счёт заново.
                        ai->seesTarget = true;
                        ai->unseenTime = 0.f;
                        ai->losTimer = LOS_CHECK_S;
                    }
                }
                // Мирное животное: робкое бежит от того, кто подошёл
                // близко; любопытное само подходит посмотреть.
                if (!isHostile && nearest) {
                    if (arch.shyRange > 0.f && distToPlayer < arch.shyRange) {
                        agent->state = AIAgent::Flee;
                        ai->stateTime = 0.f;
                    } else if (arch.approachTo > 0.f && distToPlayer > arch.approachTo + 1.f &&
                               distToPlayer < CURIOUS_RANGE) {
                        glm::vec3 to = targetPos - pos; to.y = 0.f;
                        const f32 d = glm::length(to);
                        if (d > 0.1f) {
                            ai->wanderTarget = pos + to / d * (d - arch.approachTo);
                            agent->state = AIAgent::Patrol;
                            ai->stateTime = 0.f;
                            ai->repathCooldown = 0.f;
                        }
                    }
                }
                break;
            }
            case AIAgent::Patrol: {
                // Не свой такт — поиск в свой, через такт-другой, а не через
                // целый откат.
                if (ai->repathCooldown <= 0.f && repath(world, *ai, pos, ai->wanderTarget))
                    ai->repathCooldown = REPATH_INTERVAL;
                // Поиск ещё впереди (PathRhythm): пути нет не потому, что
                // дошли, — тварь ждёт своего такта на месте, а не бросает
                // прогулку и не идёт по прежнему пути.
                const bool waiting = ai->repathCooldown <= 0.f;
                bool end = false;
                glm::vec3 dir{ 0.f };
                if (!waiting) dir = followPath(*ai, pos, end);
                if (!waiting && (end || ai->stateTime > 8.f)) {
                    agent->state = AIAgent::Idle;
                    ai->stateTime = 0.f;
                    break;
                }
                vel->linear.x = dir.x * def.walkSpeed * speedMult;
                vel->linear.z = dir.z * def.walkSpeed * speedMult;

                if (isHostile && distToPlayer < aggroRange && nearHome(targetPos) &&
                    !blockedBy(targetEntity)) {
                    if (hasLOS(world, pos + glm::vec3(0, def.eyeHeight, 0),
                                     targetPos + glm::vec3(0, 1.f, 0))) {
                        agent->state = AIAgent::Chase;
                        ai->stateTime = 0.f;
                        ai->repathCooldown = 0.f;
                        ai->holdLeft = arch.holdTime;
                        // Заметил глазами — видит, и счёт заново.
                        ai->seesTarget = true;
                        ai->unseenTime = 0.f;
                        ai->losTimer = LOS_CHECK_S;
                    }
                }
                if (!isHostile && arch.shyRange > 0.f && nearest && distToPlayer < arch.shyRange) {
                    agent->state = AIAgent::Flee;
                    ai->stateTime = 0.f;
                }
                if (!waiting && !ai->path.empty() && ai->pathIndex < (i32)ai->path.size()) {
                    glm::vec3 wp = glm::vec3(ai->path[ai->pathIndex]) + glm::vec3(0.5f,0,0.5f);
                    glm::vec2 d2 { wp.x - pos.x, wp.z - pos.z };
                    if (glm::length(d2) < 0.4f) {
                        ai->pathIndex++;
                        if (ai->pathIndex >= (i32)ai->path.size()) {
                            agent->state = AIAgent::Idle;
                            ai->stateTime = 0.f;
                        }
                    }
                }
                break;
            }
            case AIAgent::Chase: {
                // Хозяин зала ревёт на смене фазы и в погоне: стоит.
                if (bf && ai->phaseRoarTimer > 0.f) {
                    vel->linear.x *= std::exp(-8.f * dt);
                    vel->linear.z *= std::exp(-8.f * dt);
                    break;
                }
                // Привязь: защитник своего места дальше него не гонится —
                // возвращается домой. Раньше ролей: архетип работает
                // поверх роли, и ни отход, ни выстрел привязь не
                // обходят.
                //
                // Цель за привязью, но на виду, — недосягаема (ниже): не
                // стоять под уроном. Не видна — домой, как прежде.
                const bool leashed = nearHome(pos) && !nearHome(targetPos) && ai->seesTarget;
                if (!leashed && (!nearHome(pos) || !nearHome(targetPos))) {
                    agent->state = AIAgent::Patrol;
                    ai->wanderTarget = ai->homePos;
                    ai->stateTime = 0.f;
                    ai->target = ecs::Entity{};
                    ai->targetCooldown = 2.f;
                    break;
                }
                // Недосягаемая цель (решение автора 5 ноября 2026): за
                // привязью или погоня не сокращает расстояние (ниже, у
                // счёта застревания): без пути — UNREACH_STALL_S, с путём,
                // но на месте — UNREACH_JAM_S; а цель на виду или недавно
                // ранила. Лучник стреляет оттуда, где стоит; остальные —
                // домой восстановиться. Сменилась цель — путь к ней ищется
                // сразу, и до поиска застревание не решает.
                // Откат — только при смене выбранной цели: запасной
                // «ближайший участник» на равных расстояниях чередуется
                // каждый такт, и поиск шёл бы каждый такт.
                if (ai->target.valid() && ai->target != ai->searchedFor) ai->repathCooldown = 0.f;
                glm::vec3 fromJam = pos - ai->jamAt;
                fromJam.y = 0.f;
                const bool sameJam = targetEntity == ai->jammedBy && glm::length(fromJam) < STALL_MOVE;
                const bool jam = ai->pathAge < PATH_FRESH_S && !sameJam;
                const f32 stallLimit = jam ? UNREACH_JAM_S : UNREACH_STALL_S;
                if (leashed || blockedBy(targetEntity) ||
                    (ai->searchedFor == targetEntity && ai->stallTime > stallLimit &&
                     (ai->seesTarget || ai->sinceHit < UNREACH_STALL_S + 1.f))) {
                    if (!leashed && !blockedBy(targetEntity) && jam) {
                        ai->jammedBy = targetEntity;
                        ai->jamAt = pos;
                    }
                    ai->stallTime = 0.f;
                    ai->bestDist = 1.0e9f;
                    if (style.role == CombatRole::Archer && ai->seesTarget &&
                        distToPlayer <= style.keepMax + 2.f) {
                        // Стреляет из боя: натяжение тетивы и луч на
                        // выпуске — как всегда. Не видит (стрелок на
                        // столбе) — стрелять не во что: отходит.
                        agent->state = AIAgent::Attack;
                        ai->stateTime = 0.f;
                        break;
                    }
                    // Недосягаем по месту — запомнить кого и где; за
                    // привязью — нет (выше, у blockedBy).
                    if (!leashed) ai->rememberUnreachable(targetEntity, targetPos);
                    ai->recovering = true;
                    agent->state = AIAgent::Patrol;
                    ai->wanderTarget = ai->homePos;
                    ai->stateTime = 0.f;
                    ai->repathCooldown = 0.f;
                    break;
                }
                // Ролевые манеры, что держат тварь у цели без погони, —
                // бросок тарана и кружение гоблина под взглядом — путь к
                // цели ищут так же, в свой такт, и пути нет — копят тот
                // же счёт застревания (выше решает недосягаемость):
                // стрелок на столбе не держит их у себя бесконечно, а цель
                // на склоне, куда путь есть, — досягаема (решение автора
                // 5 ноября 2026; находка проверяющего PR #225).
                bool stallCounted = false, searchedNow = false;
                if (style.role == CombatRole::Charger || style.role == CombatRole::Stalker) {
                    if (ai->repathCooldown <= 0.f && repath(world, *ai, pos, pathGoal(world, targetPos))) {
                        ai->searchedFor = targetEntity;
                        ai->repathCooldown = REPATH_INTERVAL * 0.6f;
                        searchedNow = true;
                    }
                    if (ai->pathAge >= PATH_FRESH_S) {
                        ai->stallTime += dt;
                        stallCounted = true;
                    }
                }
                // Загонщик после укуса отскакивает: бежит от цели, пока
                // не отойдёт на retreat блоков от места укуса или не
                // выйдет срок, — и снова в наскок. Бить его — пока он в
                // укусе. Таран отходит так же — на разбег, дальше
                // chargeMin от цели.
                if (ai->rolePhase == RolePhase::Retreat) {
                    glm::vec3 moved = pos - ai->roleAt; moved.y = 0.f;
                    const bool backed = style.role == CombatRole::Charger
                                      ? distToPlayer >= style.chargeMin + 1.f
                                      : glm::length(moved) >= style.retreat;
                    if (ai->roleTime > 0.f && !backed) {
                        glm::vec3 away = pos - targetPos; away.y = 0.f;
                        const f32 len = glm::length(away);
                        if (len > 0.05f) {
                            // Не за край: обрыв, вода — в сторону или
                            // стоит (safeStep).
                            away = safeStep(world, pos, away / len, def);
                            vel->linear.x = away.x * def.chaseSpeed * speedMult;
                            vel->linear.z = away.z * def.chaseSpeed * speedMult;
                        }
                        break;
                    }
                    ai->rolePhase = RolePhase::None;
                    ai->repathCooldown = 0.f;
                }
                // Таран: с разбега — роет землю, бросается по прямой,
                // промахнувшись, разворачивается; врезавшись в преграду,
                // оглушён (после движения, ниже). Блок бросок не держит —
                // ответ на него — уйти с линии.
                if (style.role == CombatRole::Charger) {
                    glm::vec3 to = targetPos - pos; to.y = 0.f;
                    const f32 flat = glm::length(to);
                    auto face = [&](const glm::vec3& d) {
                        if (auto* fc = reg.get<ecs::Facing>(e); fc && d.x * d.x + d.z * d.z > 1e-4f)
                            fc->moveYaw = std::atan2(d.x, d.z);
                    };
                    if (ai->rolePhase == RolePhase::ChargePrep) {
                        vel->linear.x *= std::exp(-10.f * dt);
                        vel->linear.z *= std::exp(-10.f * dt);
                        face(to);
                        // Роет землю — комья из-под ног и шорох, четыре
                        // раза в секунду: подготовку видно и слышно.
                        const f32 before = ai->roleTime + dt;
                        const f32 beat = std::floor(before * 4.f);
                        if (beat != std::floor(ai->roleTime * 4.f)) {
                            const glm::ivec3 under{ (i32)std::floor(pos.x), (i32)std::floor(pos.y) - 1,
                                                    (i32)std::floor(pos.z) };
                            const u16 ground = world.getVoxel(under.x, under.y, under.z);
                            if (ground != world::AIR) {
                                world::burst(reg, world::blockBreakBurstOf(under, ground));
                                // Вариант — по счёту ударов копыт этой
                                // подготовки (AUDIO-001).
                                world::sound(reg, world::Sound::Footstep, pos, 0.f, (u32)(i64)beat, ground);
                            }
                        }
                        if (ai->roleTime > 0.f) break;
                        ai->rolePhase = RolePhase::Charge;
                        ai->roleTime  = style.chargeTime;
                        ai->roleDir   = flat > 0.05f ? to / flat : glm::vec3(0.f, 0.f, 1.f);
                        world::sound(reg, world::Sound::SwingHeavy, tf->position);
                        break;
                    }
                    if (ai->rolePhase == RolePhase::Charge) {
                        vel->linear.x = ai->roleDir.x * style.chargeSpeed * speedMult;
                        vel->linear.z = ai->roleDir.z * style.chargeSpeed * speedMult;
                        face(ai->roleDir);
                        // Пыль из-под ног на бросок — шесть горстей в
                        // секунду: тарана видно и сбоку, и со спины.
                        if (std::floor((ai->roleTime + dt) * 6.f) != std::floor(ai->roleTime * 6.f)) {
                            const glm::ivec3 under{ (i32)std::floor(pos.x), (i32)std::floor(pos.y) - 1,
                                                    (i32)std::floor(pos.z) };
                            const u16 ground = world.getVoxel(under.x, under.y, under.z);
                            if (ground != world::AIR) world::burst(reg, world::blockBreakBurstOf(under, ground));
                        }
                        // Попал — цель на линии броска, в досягаемости
                        // и не дальше тела в сторону: шаг вбок уводит.
                        // И по высоте — земли под целью: стоящего на столбе
                        // бросок не достаёт, а подпрыгнувшего над ним —
                        // достаёт (прыжок из-под броска не уводит).
                        const f32 ahead = glm::dot(to, ai->roleDir);
                        const f32 side  = glm::length(to - ai->roleDir * ahead);
                        if (ahead > -0.3f && ahead < def.attackRange &&
                            side < def.bodyRadius + 0.5f &&
                            std::fabs(groundUnder(world, targetPos) - pos.y) < def.attackRange) {
                            mobAttackPlayer(reg, e, targetEntity, def.attackDamage,
                                            0.f, 0.f, /*breaksGuard=*/true);
                            ai->attackCooldown = MOB_ATTACK_COOLDOWN;
                            ai->rolePhase = RolePhase::Retreat;
                            ai->roleTime  = (style.chargeMin + 1.f) / std::max(1.f, def.chaseSpeed) * 1.5f;
                            break;
                        }
                        // Край по ходу — обрыв, вода — встаёт как
                        // вкопанный и разворачивается: с разбега в
                        // пропасть не прыгает.
                        if (edgeAhead(world, pos, ai->roleDir, def)) {
                            vel->linear.x = vel->linear.z = 0.f;
                            ai->rolePhase = RolePhase::ChargeTurn;
                            ai->roleTime  = style.chargeTurn;
                            ai->attackCooldown = std::max(ai->attackCooldown, style.chargeTurn);
                            break;
                        }
                        // Проскочил мимо или выдохся — тормозит и
                        // разворачивается.
                        if (ai->roleTime <= 0.f || ahead < -style.chargeOvershoot) {
                            ai->rolePhase = RolePhase::ChargeTurn;
                            ai->roleTime  = style.chargeTurn;
                            ai->attackCooldown = std::max(ai->attackCooldown, style.chargeTurn);
                        }
                        break;
                    }
                    if (ai->rolePhase == RolePhase::ChargeTurn) {
                        vel->linear.x *= std::exp(-3.f * dt);
                        vel->linear.z *= std::exp(-3.f * dt);
                        // И на торможении не съезжает за край.
                        const glm::vec3 slide{ vel->linear.x, 0.f, vel->linear.z };
                        const f32 sl = glm::length(slide);
                        if (sl > 0.05f && edgeAhead(world, pos, slide / sl, def))
                            vel->linear.x = vel->linear.z = 0.f;
                        if (ai->roleTime > 0.f) break;
                        ai->rolePhase = RolePhase::None;
                        ai->repathCooldown = 0.f;
                    }
                    // Край на линии броска — вода, обрыв — не разбегается:
                    // бросок оборвался бы с первого шага, и он рыл бы
                    // землю у берега без конца. Идёт к цели, как все, —
                    // поиском пути (кабан плавает).
                    if (ai->attackCooldown <= 0.f && flat >= style.chargeMin &&
                        flat <= style.chargeMax && (!bf || bf->chargeRest <= 0.f) &&
                        ai->phaseRoarTimer <= 0.f && !edgeAhead(world, pos, to / flat, def) &&
                        hasLOS(world, pos + glm::vec3(0, def.eyeHeight, 0),
                               targetPos + glm::vec3(0, 1.f, 0))) {
                        ai->rolePhase = RolePhase::ChargePrep;
                        ai->roleTime  = style.chargePrep;
                        // Босс бросается не каждый раз, как может: между
                        // таранами — серии вблизи (MobDef::chargeRest).
                        if (bf) bf->chargeRest = (ai->bossPhase >= 1 ? def.chargeRestLate : def.chargeRest) *
                                                 bf->chargeRestMult;
                        world::sound(reg, world::Sound::MobAttack, tf->position);
                        vel->linear.x *= std::exp(-10.f * dt);
                        vel->linear.z *= std::exp(-10.f * dt);
                        face(to);
                        break;
                    }
                }
                // Готовит лечение — стоит лицом к цели.
                if (ai->healPrep > 0.f) {
                    vel->linear.x *= std::exp(-8.f * dt);
                    vel->linear.z *= std::exp(-8.f * dt);
                    break;
                }
                // Гоблин под взглядом не нападает: кружит на краю
                // взгляда в circle блоках от цели, уходя из-под него.
                // Отвернулась — бросок.
                if (style.role == CombatRole::Stalker && ai->watched &&
                    distToPlayer < style.circle + STALKER_ENGAGE_MARGIN) {
                    glm::vec3 radial = pos - targetPos; radial.y = 0.f;
                    const f32 r = glm::length(radial);
                    radial = r > 0.05f ? radial / r : glm::vec3(1.f, 0.f, 0.f);
                    const glm::vec3 tangent{ -radial.z, 0.f, radial.x };
                    glm::vec3 look = lookOf(reg, who, targetEntity); look.y = 0.f;
                    // Сторона — та, что уводит из-под взгляда; взгляд
                    // прямо на нём — прежняя: иначе шум округления менял
                    // бы сторону каждый такт.
                    const f32 lean = glm::dot(tangent, look);
                    if (std::fabs(lean) > 0.15f || ai->roleDir.x == 0.f)
                        ai->roleDir.x = lean > 0.f ? -1.f : 1.f;
                    const f32 fix = std::clamp(style.circle - r, -1.f, 1.f);
                    const glm::vec3 d = glm::normalize(tangent * ai->roleDir.x + radial * fix);
                    vel->linear.x = d.x * def.chaseSpeed * style.circleSpeed * speedMult;
                    vel->linear.z = d.z * def.chaseSpeed * style.circleSpeed * speedMult;
                    break;
                }
                // Лучник: вплотную пятится; на своей дистанции и видя
                // цель — натягивает лук (Attack); дальше или за
                // укрытием — подходит, как все. Пятиться некуда — позади
                // край — стреляет в упор.
                if (style.role == CombatRole::Archer) {
                    glm::vec3 away = pos - targetPos; away.y = 0.f;
                    const f32 len = glm::length(away);
                    const glm::vec3 step = distToPlayer < style.keepMin && len > 0.05f
                                         ? safeStep(world, pos, away / len, def)
                                         : glm::vec3(0.f);
                    if (step.x != 0.f || step.z != 0.f) {
                        vel->linear.x = step.x * def.walkSpeed * speedMult;
                        vel->linear.z = step.z * def.walkSpeed * speedMult;
                        // Лицом к цели, а не спиной к ней: лук — на неё.
                        if (auto* fc = reg.get<ecs::Facing>(e)) {
                            fc->faceSet = true;
                            fc->faceYaw = std::atan2(-away.x, -away.z);
                        }
                        break;
                    }
                    if (distToPlayer <= style.keepMax &&
                        hasLOS(world, pos + glm::vec3(0, def.eyeHeight, 0),
                               targetPos + glm::vec3(0, 1.f, 0))) {
                        vel->linear.x *= std::exp(-8.f * dt);
                        vel->linear.z *= std::exp(-8.f * dt);
                        agent->state = AIAgent::Attack;
                        ai->stateTime = 0.f;
                        break;
                    }
                }
                // Группа: бить одну цель одновременно могут не больше
                // GROUP_MAX_ATTACKERS; остальные — и тот, кто держит
                // дистанцию, пока бьются другие, — ждут на кольце.
                if (tag->group != 0 && distToPlayer < GROUP_RING) {
                    const u32 busy = fightOf(tag->group).fighting;
                    const bool wait = busy >= GROUP_MAX_ATTACKERS ||
                                      (tag->role == GroupRole::Harrier && busy > 0);
                    if (wait) {
                        vel->linear.x *= std::exp(-6.f * dt);
                        vel->linear.z *= std::exp(-6.f * dt);
                        if (auto* fc = reg.get<ecs::Facing>(e)) {
                            const glm::vec3 toTarget = targetPos - pos;
                            if (toTarget.x * toTarget.x + toTarget.z * toTarget.z > 1e-4f)
                                fc->moveYaw = std::atan2(toTarget.x, toTarget.z);
                        }
                        break;
                    }
                }
                if (distToPlayer < def.attackRange) {
                    agent->state = AIAgent::Attack;
                    ai->stateTime = 0.f;
                    break;
                }
                if (distToPlayer > aggroRange * 1.6f) {
                    agent->state = AIAgent::Idle;
                    ai->stateTime = 0.f;
                    break;
                }
                // Держит дистанцию: подошёл — стоит лицом к добыче,
                // пока не выйдет срок, и только потом сближается.
                if (ai->holdLeft > 0.f && arch.keepDistance > 0.f &&
                    distToPlayer <= arch.keepDistance) {
                    ai->holdLeft -= dt;
                    vel->linear.x *= std::exp(-6.f * dt);
                    vel->linear.z *= std::exp(-6.f * dt);
                    if (auto* fc = reg.get<ecs::Facing>(e)) {
                        const glm::vec3 toTarget = targetPos - pos;
                        if (toTarget.x * toTarget.x + toTarget.z * toTarget.z > 1e-4f)
                            fc->moveYaw = std::atan2(toTarget.x, toTarget.z);
                    }
                    break;
                }

                // Сближается ли погоня: лучшее расстояние не улучшилось
                // дольше предела — цель недосягаема (выше). Путь к ней
                // нашёлся за PATH_FRESH_S и тварь по нему сдвинулась на
                // STALL_MOVE — это обход: вокруг длинной стены расстояние
                // до добычи и растёт. Стоит при пути — застряла (проём
                // уже тела).
                glm::vec3 shift = pos - ai->stallFrom;
                shift.y = 0.f;
                if (distToPlayer < ai->bestDist - 0.5f) {
                    ai->bestDist = distToPlayer;
                    ai->stallTime = 0.f;
                    ai->stallFrom = pos;
                } else if (ai->pathAge < PATH_FRESH_S && glm::length(shift) > STALL_MOVE) {
                    ai->stallTime = 0.f;
                    ai->stallFrom = pos;
                } else if (!stallCounted) {
                    ai->stallTime += dt;
                }
                // Не свой такт (PathRhythm) — поиск в свой, а не через
                // откат: иначе путь устаревал бы и погоня за досягаемой
                // целью считалась бы застреванием без пути.
                // Уже искали в этом такте (манеры роли, выше; их конец
                // обнуляет откат) — второй A* не нужен.
                if (!searchedNow && ai->repathCooldown <= 0.f &&
                    repath(world, *ai, pos, pathGoal(world, targetPos))) {
                    ai->searchedFor = targetEntity;
                    ai->repathCooldown = REPATH_INTERVAL * 0.6f;
                }
                bool end = false;
                glm::vec3 dir = followPath(*ai, pos, end);
                if (end) {
                    glm::vec3 d = targetPos - pos; d.y = 0;
                    if (glm::length(d) > 0.1f) dir = glm::normalize(d);
                }
                // Заходящий сбоку: издали забирает в сторону от прямой,
                // вблизи — прямо к цели. Сторона — по номеру в группе.
                if (tag->role == GroupRole::Flanker && distToPlayer > GROUP_RING) {
                    glm::vec3 d = targetPos - pos; d.y = 0.f;
                    const f32 len = glm::length(d);
                    if (len > 0.1f) {
                        d /= len;
                        const f32 side = (tag->member & 1u) ? 1.f : -1.f;
                        const glm::vec3 across{ -d.z * side, 0.f, d.x * side };
                        dir = glm::normalize(d + across * 0.8f);
                    }
                }
                // Рывок: первые секунды погони — быстрее.
                const f32 burst = ai->stateTime < ARCHETYPE_BURST_TIME ? arch.burstMult : 1.f;
                vel->linear.x = dir.x * def.chaseSpeed * speedMult * burst;
                vel->linear.z = dir.z * def.chaseSpeed * speedMult * burst;

                if (!ai->path.empty() && ai->pathIndex < (i32)ai->path.size()) {
                    glm::vec3 wp = glm::vec3(ai->path[ai->pathIndex]) + glm::vec3(0.5f,0,0.5f);
                    glm::vec2 d2 { wp.x - pos.x, wp.z - pos.z };
                    if (glm::length(d2) < 0.5f) ++ai->pathIndex;
                }
                break;
            }
            case AIAgent::Attack: {
                vel->linear.x *= std::exp(-4.f * dt);
                vel->linear.z *= std::exp(-4.f * dt);

                // Лишний в бою — назад на кольцо. Войти в бой в один такт
                // могут несколько: все видят одно состояние до хода. В
                // следующий такт остаются первые GROUP_MAX_ATTACKERS по
                // номеру в группе — тоже от порядка обработки не
                // зависит. Замах лишнего обрывается раньше, чем дойдёт
                // до цели: бьют не больше двух.
                if (tag->group != 0) {
                    const GroupFight g = fightOf(tag->group);
                    const u32 before = g.members & ((1u << (tag->member & 31u)) - 1u);
                    if ((g.members >> (tag->member & 31u) & 1u) &&
                        (u32)std::popcount(before) >= GROUP_MAX_ATTACKERS) {
                        agent->state = AIAgent::Chase;
                        ai->stateTime = 0.f;
                        ai->swing.cancel();
                        break;
                    }
                }

                // Смотреть надо на того, кого бьёшь. moveYaw при
                // остановке держит прежнее направление, и тварь,
                // остановившаяся у цели, замахивалась вполоборота:
                // по такому замаху не понять, куда придётся удар.
                if (auto* fc = reg.get<ecs::Facing>(e)) {
                    const glm::vec3 toTarget = targetPos - pos;
                    if (toTarget.x * toTarget.x + toTarget.z * toTarget.z > 1e-4f)
                        fc->moveYaw = std::atan2(toTarget.x, toTarget.z);
                }

                // ---- Босс: смена фазы по порогу здоровья ----
                f32 dmgMult   = 1.f;
                f32 cooldown  = MOB_ATTACK_COOLDOWN;
                f32 windup    = def.windupTime;
                if (def.isBoss) {
                    const u8 phase = bossPhaseFor(hp->current / hp->max,
                                                  def.phaseCount);
                    if (phase > ai->bossPhase) {
                        ai->bossPhase = phase;
                        ai->phaseRoarTimer = 1.2f;   // пауза на переход
                        ai->swing.cancel();          // рёв обрывает замах
                        LOGI("Босс %s переходит в фазу %u", def.name, (u32)phase + 1);
                    }
                    // На последней фазе — ярость: быстрее и больнее.
                    // Замах укорачивается вместе с откатом: иначе
                    // «быстрее» значило бы только «чаще», а между
                    // ударами игрок имел бы прежний запас времени.
                    if (ai->bossPhase + 1 >= def.phaseCount) {
                        dmgMult  = def.enrageMult;
                        cooldown = MOB_ATTACK_COOLDOWN / def.enrageMult;
                        windup  /= def.enrageMult;
                    }
                }

                if (ai->phaseRoarTimer > 0.f) {
                    // Встреча в зале ведёт срок рёва сама (tickBossFight).
                    if (!bf) ai->phaseRoarTimer -= dt;
                    break;   // во время перехода босс не бьёт
                }

                // ---- Замах дошёл до цели ----
                //
                // Досягаемость проверяется ЗДЕСЬ, в момент попадания,
                // а не в момент начала замаха. В этом вся суть: шаг
                // назад или рывок за время замаха уводит из-под
                // удара, и тварь бьёт воздух. Раньше урон приходил в
                // тот же кадр, когда истекал откат, — отойти было
                // физически не от чего.
                // Готовит лечение — замаха нет.
                if (ai->healPrep > 0.f) {
                    ai->swing.cancel();
                    break;
                }
                // Гоблин под взглядом замах не начинает — назад, кружить.
                if (style.role == CombatRole::Stalker && ai->watched && !ai->swing.busy()) {
                    agent->state = AIAgent::Chase;
                    ai->stateTime = 0.f;
                    break;
                }
                const bool archer = style.role == CombatRole::Archer;
                // Видит ли лучник цель — нужно только ему.
                const bool sees = archer &&
                    hasLOS(world, pos + glm::vec3(0, def.eyeHeight, 0),
                           targetPos + glm::vec3(0, 1.f, 0));
                // Свежий луч — и для погони: вышел из выстрела за
                // укрытие — погоня не вернёт его в выстрел по старому.
                if (archer) ai->seesTarget = sees;
                if (swingStruck && archer) {
                    // Лук натянут — стрела, если цель видна; за
                    // укрытием — тетиву отпускает вхолостую.
                    if (sees) mobShoot(reg, e, def, pos, targetPos);
                    ai->attackCooldown = style.shotCooldown;
                } else if (swingStruck) {
                    const f32 reach = ai->swingIsSlam
                                    ? def.slamRadius
                                    : def.attackRange + 0.4f;
                    if (distToPlayer < reach) {
                        if (ai->swingIsSlam) {
                            mobAttackPlayer(reg, e, targetEntity,
                                            def.slamDamage * dmgMult);
                        } else {
                            const bool sticky = style.role == CombatRole::Sticky;
                            mobAttackPlayer(reg, e, targetEntity,
                                            def.attackDamage * dmgMult,
                                            def.poisonDps, def.poisonTime, false,
                                            sticky ? style.slow : 0.f,
                                            sticky ? style.slowTime : 0.f);
                        }
                    } else {
                        // Промах слышно: свист вхолостую — это и есть
                        // награда за уклонение. Тяжёлое и лёгкое
                        // различаются по той же мерке, что у игрока,
                        // — по длине замаха.
                        if (windup > 0.40f) world::sound(reg, world::Sound::SwingHeavy, tf->position);
                        else                world::sound(reg, world::Sound::SwingLight, tf->position);
                    }
                    if (def.isBoss && !ai->swingIsSlam) ++ai->slamCounter;
                    ai->attackCooldown = cooldown *
                                         (ai->swingIsSlam ? 1.6f : 1.f);
                    // Серия: удары подряд с короткой паузой, после
                    // серии — передышка, окно для ответа; в ярости обе
                    // короче, как и откат.
                    if (bf && def.series >= 2 && !ai->swingIsSlam) {
                        const f32 k = cooldown / MOB_ATTACK_COOLDOWN;
                        if (bf->seriesLeft == 0) {
                            bf->seriesLeft = (u8)(def.series + bf->seriesBonus - 1);
                            ai->attackCooldown = def.seriesGap * k;
                        } else {
                            --bf->seriesLeft;
                            ai->attackCooldown = (bf->seriesLeft == 0 ? def.seriesPause : def.seriesGap) * k;
                        }
                    }
                    ai->swingIsSlam = false;
                    // Фехтовальщик после удара открыт: защита опущена.
                    if (style.role == CombatRole::Fencer) ai->roleTime = style.guardOpen;
                    // Загонщик: укус — и сразу отскок, попал он или нет.
                    if (style.role == CombatRole::Skirmisher) {
                        ai->rolePhase = RolePhase::Retreat;
                        ai->roleTime  = style.retreatTime;
                        ai->roleAt    = pos;
                        agent->state  = AIAgent::Chase;
                        ai->stateTime = 0.f;
                        break;
                    }
                }

                // ---- Начало замаха ----
                if (!ai->swing.winding() && ai->attackCooldown <= 0.f) {
                    // Со второй фазы каждый третий удар — по площади.
                    const bool slam = def.isBoss && def.slamRadius > 0.f
                                   && ai->bossPhase >= 1
                                   && ai->slamCounter >= 2;
                    // Замахиваться на того, до кого заведомо не
                    // достаёшь, незачем: теперь промах означает, что
                    // цель УШЛА из-под удара, а не что тварь машет в
                    // пустоту от нечего делать.
                    const f32 reach = slam   ? def.slamRadius
                                    : archer ? style.keepMax + 2.f
                                             : def.attackRange + 0.4f;
                    if (distToPlayer < reach && (!archer || sees)) {
                        ai->swingIsSlam = slam;
                        if (slam) {
                            ai->slamCounter = 0;
                            // Большой удар объявляется крупно: иначе
                            // выйти из круга в пять метров нельзя, и
                            // «особая атака» отличалась бы только
                            // числом урона.
                            windup *= def.slamWindupMult;
                        }
                        ai->swing.begin(windup);
                        // Звук — В НАЧАЛЕ замаха, а не в момент урона.
                        // Раньше он приходил вместе с уроном, то есть
                        // не предупреждал ни о чём; теперь это
                        // единственное, что предупреждает об ударе со
                        // спины.
                        world::sound(reg, world::Sound::MobAttack, tf->position);
                    }
                }

                // Не достаёт и не замахивается — значит, надо
                // догонять, а не стоять до истечения полутора секунд.
                // Пока замах идёт, тварь стои́т: удар начат, и
                // доводить его она обязана с места.
                // Лучник уходит из выстрела, когда цель вышла из его
                // дистанции или за укрытие.
                // Слишком близко — уходит, только если есть куда: позади
                // край — остаётся стрелять в упор, а не мечется между
                // погоней и выстрелом каждый такт.
                bool tooClose = false;
                if (archer && distToPlayer < style.keepMin - 1.f) {
                    glm::vec3 away = pos - targetPos; away.y = 0.f;
                    const f32 len = glm::length(away);
                    const glm::vec3 step = len > 0.05f ? safeStep(world, pos, away / len, def) : glm::vec3(0.f);
                    tooClose = step.x != 0.f || step.z != 0.f;
                }
                const bool leave = archer
                    ? (distToPlayer > style.keepMax + 2.f || tooClose || !sees)
                    : distToPlayer > def.attackRange;
                if (!ai->swing.busy() && leave) {
                    agent->state = AIAgent::Chase;
                    ai->stateTime = 0.f;
                    ai->repathCooldown = 0.f;
                } else if (ai->stateTime > 1.5f) {
                    ai->stateTime = 0.f;
                }
                break;
            }
            case AIAgent::Flee: {
                // Готовит лечение и на бегу — стоит: подготовку видно,
                // и ударом её можно сбить.
                if (ai->healPrep > 0.f) {
                    vel->linear.x *= std::exp(-8.f * dt);
                    vel->linear.z *= std::exp(-8.f * dt);
                    break;
                }
                glm::vec3 away = pos - targetPos; away.y = 0;
                f32 d = glm::length(away);
                if (d > 0.1f) away = safeStep(world, pos, away / d, def);
                vel->linear.x = away.x * def.chaseSpeed * speedMult;
                vel->linear.z = away.z * def.chaseSpeed * speedMult;

                // Раненый хищник отходит, пока не оправится; робкое
                // животное — пока не отбежит подальше.
                const bool calm = isHostile
                    ? hp->current / hp->max > 0.7f
                    : distToPlayer > arch.shyRange * 1.6f;
                if (calm || ai->stateTime > 8.f) {
                    agent->state = AIAgent::Idle;
                    ai->stateTime = 0.f;
                }
                break;
            }
            case AIAgent::Dead:
                break;
            }
        }

        // ---- Фехтовальщик: защита — по состоянию после хода ----
        if (fencerGuard) {
            glm::vec3 toT = targetPos - pos; toT.y = 0.f;
            const f32 len = glm::length(toT);
            const bool want = (agent->state == AIAgent::Chase || agent->state == AIAgent::Attack) &&
                              !stunned && !ai->swing.busy() && ai->roleTime <= 0.f &&
                              distToPlayer < style.guardRange && len > 0.05f;
            fencerGuard->tick(dt, want, want ? toT / len : fencerGuard->facing);
            (void)fencerGuard->takeResult();
        }

        // ---- Движение ----
        //
        // Тем же разрешением столкновений, каким ходит игрок:
        // ширина тела, потолок, подъём на ступень, притягивание к
        // земле при спуске. Своя копия «коллизии» у мобов проверяла
        // один столбец в центре и ширину тела не знала вовсе.
        const glm::vec2 wish{ vel->linear.x, vel->linear.z };
        const bool wantsMove = glm::dot(wish, wish) > 0.04f;
        physics::stepCreature(world, ai->motion, tf->position, vel->linear,
                              body, dt, wantsMove);

        // Таран врезался в преграду — оглушён: окно для удара. И на
        // торможении после броска, пока несётся быстрее бега. Преграда —
        // твёрдое выше шага прямо по ходу (chargeBlocked): ступень он
        // берёт с ходу, вдоль стены скользит.
        const bool rushing = ai->rolePhase == RolePhase::Charge ||
            (ai->rolePhase == RolePhase::ChargeTurn &&
             vel->linear.x * vel->linear.x + vel->linear.z * vel->linear.z > def.chaseSpeed * def.chaseSpeed);
        if (rushing && ai->motion.hitWall && chargeBlocked(world, tf->position, ai->roleDir, def)) {
            ai->rolePhase = RolePhase::None;
            vel->linear.x = vel->linear.z = 0.f;
            world::sound(reg, world::Sound::HitBlock, tf->position, 0.f, 0, world::STONE);
            // Хозяин зала, врезавшийся в колонну, её рушит — и сам
            // оглушён дольше: колонн всё меньше, бой меняется. Одно
            // оглушение на удар о преграду — с отдыхом, как любое
            // (COMBAT-013).
            f32 stunFor = style.chargeStun;
            if (bf && breakPillar(world, &reg, *bf, tf->position + ai->roleDir * (def.bodyRadius + 0.7f)))
                stunFor += def.pillarStun;
            if (se) se->stun(stunFor);
        }

        // Упёрлись и не идём — прыжок. Ступенью берётся один блок,
        // прыжком — расщелина и забор в полтора. Без этого стая
        // толпилась у первой же изгороди, пока игрок смотрел.
        if (ai->motion.stuckTime > 0.6f && ai->jumpCooldown <= 0.f) {
            if (physics::tryJump(ai->motion, vel->linear, body)) {
                ai->jumpCooldown = 1.2f;
                ai->motion.stuckTime = 0.f;
            }
            // Заодно ищем дорогу заново: упор — это чаще всего
            // устаревший путь, а не забор.
            ai->repathCooldown = 0.f;
        }

        if (tf->position.y < -10.f) toRemove.push_back(e);
    }

    for (ecs::Entity e : toRemove) {
        reg.destroy(e);
    }
}

bool breakArenaPillar(world::ChunkManager& world, BossFight& bf, const glm::vec3& at) {
    // Без реестра — колонна рушится прямым вызовом (проверки): осколки
    // и звук — сразу.
    return breakPillar(world, nullptr, bf, at);
}

u32 raiseAlarm(ecs::Registry& reg, ecs::Entity who, const glm::vec3& at, f32 radius) {
    if (!who.valid() || !reg.alive(who)) return 0;
    u32 n = 0;
    auto& pool = reg.pool<MobAI>();
    for (usize i = 0; i < pool.size(); ++i) {
        const ecs::Entity e = pool.entityAt((u32)i);
        auto* ai = pool.get(e);
        auto* agent = reg.get<AIAgent>(e);
        const auto* tf = reg.get<Transform>(e);
        const auto* tag = reg.get<MobTag>(e);
        if (!ai || !agent || !tf || !tag) continue;
        const MobDef& def = mobRegistry().get(tag->id);
        if (!def.hostile || def.isBoss) continue;
        if (agent->state != AIAgent::Idle && agent->state != AIAgent::Patrol) continue;
        if (glm::length(tf->position - at) > radius) continue;
        // Как на удар (ответ на lastAttacker в updateMobs): цель — тот,
        // кто нашумел; погоня — сразу, без выжидания.
        ai->target = who;
        ai->targetCooldown = 1.5f;
        agent->state = AIAgent::Chase;
        ai->stateTime = 0.f;
        ai->repathCooldown = 0.f;
        ai->holdLeft = 0.f;
        // Новая погоня — счёт невидимости заново, луч — в первом такте.
        ai->unseenTime = 0.f;
        ai->losTimer = 0.f;
        ++n;
    }
    return n;
}

void tickBossEncounter(ecs::Registry& reg, sim::Participants who, ecs::Entity boss, f32 dt,
                       ecs::Entity target, const glm::vec3& targetPos) {
    auto* ai = reg.get<MobAI>(boss);
    auto* bf = reg.get<BossFight>(boss);
    auto* tag = reg.get<MobTag>(boss);
    auto* hp = reg.get<ecs::Health>(boss);
    if (!ai || !bf || !tag || !hp) return;
    tickBossFight(reg, who, boss, *ai, mobRegistry().get(tag->id), *bf, *hp, target, targetPos, dt);
}

} // namespace mobs
