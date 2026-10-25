/**
 * @file npc_ai.cpp
 * @brief NPC: роли, диалоги с ветвлением, поведение жителей.
 */
#include "npc_ai.h"
#include "../settlement/memory.h"
#include "../settlement/situation.h"
#include "routine.h"
#include "../ecs/components.h"
#include "../combat/components.h"
#include "../combat/status_effects.h"
#include "../combat/hit_detection.h"
#include "../factions/faction.h"
#include "../world/block_types.h"
#include "../world/ai/pathfinding.h"
#include "../physics/creature_motion.h"
#include "../combat/weapon.h"
#include "../audio/audio_events.h"
#include "../core/log.h"
#include "../sim/entity_key.h"
#include "../content/random_streams.h"
#include "../settlement/settlement.h"
#include "../quests/quest.h"
#include "../items/gathering.h"
#include "../world/flora.h"
#include "../world/flora_types.h"
#include <cmath>
#include <algorithm>
#include <vector>

namespace npc {

using namespace ecs;

namespace {

/// Пост стражи, на котором можно стоять: суша в ±3 блоках по высоте от
/// дома (`home`); нет такой — дом. Пост на воде, за обрывом или в стене
/// стражник обходил бы по кругу: дальше — к посту, тайм-аут, снова.
glm::vec3 standablePost(world::ChunkManager& world, const glm::vec3& post, const glm::vec3& home,
                        const world::ai::MoveParams& mp) {
    world::VoxelReader rd(world);
    world::ai::MoveParams dry = mp;
    dry.allowWater = false;
    const i32 x = (i32)std::floor(post.x), z = (i32)std::floor(post.z);
    const i32 y0 = (i32)std::floor(home.y);
    for (i32 k = 0; k <= 6; ++k) {
        const i32 y = y0 + ((k & 1) ? (k + 1) / 2 : -(k / 2));
        if (!world::ai::isStandable(rd, x, y, z, dry)) continue;
        if (world::blocks().get(rd.at(x, y, z)).liquid != world::Liquid::None) continue;
        return { (f32)x + 0.5f, (f32)y, (f32)z + 0.5f };
    }
    return home;
}

constexpr f32 IDLE_MIN = 2.0f;
/// Сколько работник проводит на месте и через сколько бросает дорогу,
/// если так и не дошёл (застрял, путь закрыт).
constexpr f32 WORK_SECONDS  = 12.f;
constexpr f32 WORK_GIVE_UP  = 180.f;
constexpr f32 WORK_ARRIVE   = 1.6f;
/// Сколько житель рвёт одно растение в зарослях — как рука игрока.
constexpr f32 GATHER_SECONDS = 1.5f;

/// Ближайшее к `from` спелое растение у колодца (ROADMAP 3.4.14, шаг 8):
/// ягодный куст с ягодами, цветок, трава, папоротник — в построенных
/// чанках не дальше `radius` от колодца. Чанки вдали не строятся: их
/// растения ждут, пока к ним придёт игрок (мир догоняет запись, 8.3).
/// Растения, чья земля вскопана или место застроено, не в счёт — их не
/// видно и игроку (world::floraStillStands). Записи — копией
/// (floraOf): под замком forEachFlora воксели не читаются.
bool findPlant(const world::ChunkManager& world, const glm::vec3& well, f32 radius,
               const glm::vec3& from, glm::ivec3& cell, world::FloraKind& kind) {
    const i32 x0 = (i32)std::floor(well.x - radius) >> 5, x1 = (i32)std::floor(well.x + radius) >> 5;
    const i32 z0 = (i32)std::floor(well.z - radius) >> 5, z1 = (i32)std::floor(well.z + radius) >> 5;
    bool found = false;
    f32 best = 0.f;
    std::vector<world::FloraInstance> flora;
    for (i32 cz = z0; cz <= z1; ++cz)
        for (i32 cx = x0; cx <= x1; ++cx) {
            if (!world.floraOf({ cx, cz }, flora)) continue;
            const i32 bx = cx * world::CHUNK_SIZE, bz = cz * world::CHUNK_SIZE;
            const auto voxel = [&](i32 x, i32 y, i32 z) { return world.getVoxel(bx + x, y, bz + z); };
            for (const world::FloraInstance& f : flora) {
                if (!items::plantPickable(f.kind, f.variant)) continue;
                const glm::ivec3 c{ bx + f.lx, f.y, bz + f.lz };
                const f32 dx = (f32)c.x + 0.5f - well.x, dz = (f32)c.z + 0.5f - well.z;
                if (dx * dx + dz * dz > radius * radius) continue;
                const f32 ex = (f32)c.x + 0.5f - from.x, ez = (f32)c.z + 0.5f - from.z;
                const f32 d = ex * ex + ez * ez;
                // Ровня — по клетке: тот же ответ при любом порядке чанков.
                if (found && !(d < best || (d == best && (c.x < cell.x || (c.x == cell.x && c.z < cell.z)))))
                    continue;
                if (!world::floraStillStands(f, voxel)) continue;
                found = true;
                best = d;
                cell = c;
                kind = f.kind;
            }
        }
    return found;
}

/// Вариант растения вида `kind` в клетке сейчас; false — его там нет
/// (или его земля вскопана, место застроено).
bool plantAt(const world::ChunkManager& world, const glm::ivec3& cell, world::FloraKind kind, u8& variant) {
    const world::ChunkCoord cc{ cell.x >> 5, cell.z >> 5 };
    const u8 lx = (u8)(cell.x & 31), lz = (u8)(cell.z & 31);
    std::vector<world::FloraInstance> flora;
    if (!world.floraOf(cc, flora)) return false;
    const i32 bx = cc.x * world::CHUNK_SIZE, bz = cc.z * world::CHUNK_SIZE;
    const auto voxel = [&](i32 x, i32 y, i32 z) { return world.getVoxel(bx + x, y, bz + z); };
    for (const world::FloraInstance& f : flora) {
        if (f.kind != kind || f.lx != lx || f.lz != lz || f.y != (i16)cell.y) continue;
        if (!world::floraStillStands(f, voxel)) return false;
        variant = f.variant;
        return true;
    }
    return false;
}
constexpr f32 IDLE_MAX = 5.0f;
constexpr f32 WANDER_RADIUS = 6.f;
physics::CreatureBody bodyOf(const NpcDef& def) {
    physics::CreatureBody b;
    b.halfWidth  = def.bodyRadius;
    b.height     = def.bodyHeight;
    b.stepHeight = 1.05f;      // ступень в блок — базовая способность
    b.jumpSpeed  = 7.0f;
    return b;
}

/// Бюджет поисков пути на кадр — тот же довод, что у мобов: один A*
/// это тысячи чтений вокселей. Жителей в деревне два десятка, и если
/// каждый раз в секунду попросит путь, кадр этого не переживёт.
i32 g_npcPathBudget = 0;

void repath(world::ChunkManager& world, NpcAI& ai,
            const glm::vec3& from, const glm::vec3& to)
{
    if (g_npcPathBudget <= 0) return;
    --g_npcPathBudget;

    world::ai::PathResult r = world::ai::findPath(
        world,
        { (i32)std::floor(from.x), (i32)std::floor(from.y), (i32)std::floor(from.z) },
        { (i32)std::floor(to.x),   (i32)std::floor(to.y),   (i32)std::floor(to.z) },
        ai.moveParams, 900);

    if (r.ok && r.waypoints.size() > 1) {
        world::ai::smoothPath(world, r.waypoints, ai.moveParams);
        ai.path = std::move(r.waypoints);
        ai.pathIndex = 1;
    } else {
        ai.path.clear();
        ai.pathIndex = 0;
    }
}

/// Направление вдоль пути. Если путь кончился или его нет — ноль, и
/// звать надо прямую.
glm::vec3 followPath(NpcAI& ai, const glm::vec3& pos) {
    if (ai.path.empty() || ai.pathIndex >= (i32)ai.path.size()) return {0,0,0};
    const glm::vec3 wp = glm::vec3(ai.path[ai.pathIndex]) + glm::vec3(0.5f, 0.f, 0.5f);
    glm::vec3 d = wp - pos;
    d.y = 0.f;
    const f32 len = glm::length(d);
    if (len < 0.5f) {
        ++ai.pathIndex;
        return {0,0,0};
    }
    return d / len;
}

/// Идти к точке: по пути, если он есть, иначе напрямую.
glm::vec3 steerTo(world::ChunkManager& world, NpcAI& ai,
                  const glm::vec3& pos, const glm::vec3& goal,
                  f32 repathEvery)
{
    if (ai.repathCooldown <= 0.f) {
        repath(world, ai, pos, goal);
        ai.repathCooldown = repathEvery;
    }
    glm::vec3 dir = followPath(ai, pos);
    if (glm::dot(dir, dir) < 1e-6f) {
        glm::vec3 d = goal - pos;
        d.y = 0.f;
        const f32 len = glm::length(d);
        if (len > 0.05f) dir = d / len;
    }
    return dir;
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

// Найти ближайшего врага (для Guard).
/// Ближайший помеченный враг — мобы деревни.
ecs::Entity findNearestEnemy(ecs::Registry& reg,
                             const glm::vec3& pos,
                             const glm::vec3& home,
                             f32 maxDist,
                             f32 homeRadius)
{
    ecs::Entity best{};
    f32 bestD2 = maxDist * maxDist;

    auto& hp = reg.pool<ecs::Health>();
    for (usize i = 0; i < hp.size(); ++i) {
        ecs::Entity e = hp.entityAt((u32)i);
        if (!reg.has<ecs::EnemyTag>(e)) continue;
        // Мёртвый враг — не враг. Труп лежит ещё полторы секунды со
        // всеми своими метками, и стража всё это время рубила его,
        // стоя над ним, вместо того чтобы взяться за следующего.
        auto* h = reg.get<ecs::Health>(e);
        if (!h || h->current <= 0.f) continue;
        auto* tf = reg.get<ecs::Transform>(e);
        if (!tf) continue;

        // Угроза ДЕРЕВНЕ, а не «что-то шевелится за горизонтом».
        // Без этого стража уходила за волком в лес и не возвращалась,
        // а деревня оставалась без защиты.
        if (homeRadius > 0.f) {
            glm::vec3 hd = tf->position - home;
            hd.y = 0.f;
            if (glm::dot(hd, hd) > homeRadius * homeRadius) continue;
        }

        glm::vec3 d = tf->position - pos;
        d.y = 0.f;
        f32 d2 = glm::dot(d, d);
        if (d2 < bestD2) {
            bestD2 = d2;
            best = e;
        }
    }
    return best;
}

/// Кого стража считает врагом.
///
/// Игрок попадает сюда, когда его репутация у фракции NPC упала до
/// враждебной. RelationModifiers::hostile («атакуют ли NPC игрока»)
/// был написан и не читался нигде: вырезав полдеревни, игрок мог
/// спокойно ходить мимо стражи.
///
/// Игрок в приоритете перед мобами: стража, отвернувшаяся от убийцы
/// ради ближайшего гоблина, выглядит сломанной.
/// Докуда защитник гонится за угрозой от своего поста.
///
/// Деревню защищают в деревне. Загнав волка за околицу, стражник
/// поворачивает обратно: иначе одна забредшая тварь уводит весь
/// гарнизон в лес, и следующая заходит в пустую деревню.
constexpr f32 DEFEND_RADIUS = 34.f;

ecs::Entity findGuardTarget(ecs::Registry& reg,
                            sim::Participants who,
                            const NpcDef& def,
                            const glm::vec3& pos,
                            const glm::vec3& home,
                            f32 maxDist)
{
    // Участник, поссорившийся с фракцией стражи, — враг. Любой из
    // них, а не только тот, кто сидит за этим устройством.
    if (def.faction != factions::FactionId::None) {
        for (const sim::ParticipantView& p : who) {
            if (!p.entity.valid()) continue;
            auto* rep = reg.get<factions::Reputation>(p.entity);
            if (!rep || !factions::modifiersFor(rep->tier(def.faction)).hostile) continue;
            auto* tf = reg.get<Transform>(p.entity);
            auto* hp = reg.get<ecs::Health>(p.entity);
            if (!tf || !hp || hp->current <= 0.f) continue;
            glm::vec3 d = tf->position - pos;
            d.y = 0.f;
            if (glm::dot(d, d) < maxDist * maxDist) return p.entity;
        }
    }
    return findNearestEnemy(reg, pos, home, maxDist, DEFEND_RADIUS);
}

/// Чем и как сильно бьёт этот NPC.
///
/// Безоружный бьёт голыми руками — тем, что записано в его
/// определении. У вооружённого решает ОРУЖИЕ: урон, длина замаха,
/// отбрасывание и скорость ударов берутся из общего реестра, того
/// же, которым считается удар игрока.
struct Swing {
    f32 damage;
    f32 reach;
    f32 period;      ///< сколько между ударами
    f32 windup;      ///< сколько длится замах до попадания
    f32 knockback;
    f32 critChance;
    f32 critMult;
};

/// Замах безоружного, секунды. Кулаком бьют коротко — но не
/// мгновенно: мгновенных ударов в игре не осталось ни у кого.
constexpr f32 BARE_HAND_WINDUP = 0.30f;

Swing swingOf(const NpcDef& def) {
    if (def.weaponId == combat::WEAPON_NONE)
        return { def.attackDamage, def.attackRange, 1.4f,
                 BARE_HAND_WINDUP, 0.f, 0.f, 1.f };

    // Замах берётся из ОРУЖИЯ, тот же, каким замахивается игрок.
    // Стражник с мечом и игрок с мечом бьют по одним правилам — это
    // и делает бой читаемым: увиденное на себе работает и на них.
    //
    // Дуга здесь не нужна: рендер берёт её из того же реестра
    // оружия. Поле, в которое пишут и которое не читают, — ровно то,
    // за чем тут следят.
    const combat::WeaponDef& w = combat::weapons().get(def.weaponId);
    return { def.attackDamage + w.baseDamage,
             std::max(def.attackRange, w.reach),
             w.windupTime + w.recoveryTime + 0.35f,
             w.windupTime,
             w.knockback, w.critChance, w.critMult };
}

void npcAttack(ecs::Registry& reg, ecs::Entity npc, ecs::Entity target,
               const Swing& sw)
{
    auto* h = reg.get<ecs::Health>(target);
    if (!h || h->current <= 0.f) return;

    combat::DamageInstance d{};
    d.amount = sw.damage;
    if (sw.critChance > 0.f &&
        combat::rollCritical(sw.critChance,
                             sim::entityKey(reg, content::RAND_CRIT, npc,
                                            reg.stableId(target)))) {
        d.amount *= sw.critMult;
        d.isCritical = true;
    }
    d.type   = combat::DamageType::Physical;
    d.sourceEntity = (u32)npc;
    d.targetEntity = (u32)target;
    combat::applyDamage(reg, target, d);

    // Отбрасывание. Без него удар стражи ничем не отличается от
    // укуса: волк стоит вплотную и грызёт сквозь замах.
    if (sw.knockback > 0.f) {
        auto* atk = reg.get<ecs::Transform>(npc);
        auto* ttf = reg.get<ecs::Transform>(target);
        auto* tv  = reg.get<ecs::Velocity>(target);
        if (atk && ttf && tv) {
            glm::vec3 push = ttf->position - atk->position;
            push.y = 0.f;
            const f32 len = glm::length(push);
            if (len > 0.01f) {
                push /= len;
                tv->linear.x += push.x * sw.knockback;
                tv->linear.z += push.z * sw.knockback;
            }
        }
    }
}

/// Есть ли рядом враждебная тварь, от которой безоружному надо бежать.
ecs::Entity threatNear(ecs::Registry& reg, const glm::vec3& pos, f32 radius) {
    auto& hp = reg.pool<ecs::Health>();
    const f32 r2 = radius * radius;
    for (usize i = 0; i < hp.size(); ++i) {
        ecs::Entity e = hp.entityAt((u32)i);
        if (!reg.has<ecs::EnemyTag>(e)) continue;
        auto* h = reg.get<ecs::Health>(e);
        auto* tf = reg.get<ecs::Transform>(e);
        if (!h || !tf || h->current <= 0.f) continue;
        glm::vec3 d = tf->position - pos;
        d.y = 0.f;
        if (glm::dot(d, d) < r2) return e;
    }
    return {};
}

} // namespace

void updateNpcs(world::ChunkManager& world,
                ecs::Registry& reg,
                sim::Participants who,
                const world::DayCycle& day,
                f32 dt)
{
    // Два пути на кадр — как у мобов. Защитникам они нужнее всего, и
    // очередь до них доходит: бой заказывает путь каждые полсекунды,
    // прогулка — раз в две.
    g_npcPathBudget = 2;
    // Поселения — служба реестра (её кладёт спавнер жителей): приказы
    // на работу и склад, куда сдают сделанное.
    settlement::Settlements* settlements = reg.service<settlement::Settlements>();

    // Часть суток — одна на всех: время мира у жителей общее, и
    // считать его на каждого значило бы считать одно и то же по разу
    // на жителя.
    const Daypart part = daypartOf(day.timeOfDay());

    // Тревога — свойство деревни, не жителя: ответ один на всех её
    // жителей, а стоит он прохода по журналу. Спрашиваем раз на
    // деревню за кадр.
    settlement::SettlementId alarmOf = settlement::NO_SETTLEMENT;
    bool alarmAnswer = false;
    auto alarmed = [&](settlement::SettlementId home) {
        if (!settlements || home == settlement::NO_SETTLEMENT) return false;
        if (home != alarmOf) {
            alarmOf = home;
            alarmAnswer = settlements->alarmed(home, ALARM_DAYS);
        }
        return alarmAnswer;
    };

    // Горе — свойство жителя: друга или соседа убили, он умер от
    // голода (settlement/memory.h) — и житель дольше деревни сидит
    // вечером дома. Проход по журналу — только тем, кто решает, где
    // провести вечер.
    auto grieving = [&](const NpcTag* tag) {
        return settlements && tag && hasHome(*tag) && tag->persistKey &&
               settlement::grieves(*settlements, tag->home, tag->persistKey);
    };

    // Угроза деревни — для поста стражи. Считать её каждый кадр
    // незачем: situationOf смотрит логова вокруг; ответ меняется с
    // журналом и сутками — по ним и память, у самого поселения
    // (Settlement::threatMemo): поселение принадлежит своему миру, и
    // два мира в одном процессе друг другу не мешают.
    auto threatLevel = [&](settlement::SettlementId home) -> u8 {
        if (!settlements || home == settlement::NO_SETTLEMENT) return 0;
        const settlement::Settlement* s = settlements->find(home);
        if (!s) return 0;
        const u64 today = settlement::dayOf(settlements->time());
        // Не длина журнала: полный журнал (JOURNAL_MAX) длины не меняет.
        const settlement::EventId last = s->journal.empty() ? 0 : s->journal.back().id;
        settlement::Settlement::ThreatMemo& memo = s->threatMemo;
        if (memo.day != today || memo.last != last)
            memo = { today, last, settlement::situationOf(*s, &world.generator()).threatLevel };
        return memo.level;
    };

    auto& pool = reg.pool<NpcAI>();
    const usize n = pool.size();
    std::vector<ecs::Entity> toRemove;

    for (usize i = 0; i < n; ++i) {
        ecs::Entity e = pool.entityAt((u32)i);
        auto* ai = pool.get(e);
        auto* tf = reg.get<Transform>(e);
        auto* vel = reg.get<Velocity>(e);
        auto* hp = reg.get<Health>(e);
        auto* tag = reg.get<NpcTag>(e);
        if (!ai || !tf || !vel || !hp || !tag) continue;

        const NpcDef& def = npcRegistry().get(tag->id);
        if (tag->id == NPC_NONE) continue;

        // Таймеры
        if (hp->invulnTime > 0.f) hp->invulnTime = std::max(0.f, hp->invulnTime - dt);
        if (ai->damageFlash > 0.f) ai->damageFlash = std::max(0.f, ai->damageFlash - dt);
        if (ai->attackCooldown > 0.f) ai->attackCooldown -= dt;
        if (ai->offerCooldown > 0.f) ai->offerCooldown -= dt;
        ai->stateTime += dt;

        if (ai->repathCooldown > 0.f) ai->repathCooldown -= dt;
        if (ai->scanCooldown > 0.f)   ai->scanCooldown -= dt;

        if (ai->jumpCooldown > 0.f)   ai->jumpCooldown -= dt;
        if (ai->alertTimer > 0.f)     ai->alertTimer -= dt;
        if (ai->workCheck > 0.f)      ai->workCheck -= dt;

        // ---- Замах: ровно один тик за кадр ----
        //
        // Вне боя замаха быть не может: у жителя, вернувшегося к
        // делам, рука не должна остаться занесённой, а удар —
        // прилететь из состояния «идёт домой».
        if (ai->state != NpcAI::Combat) ai->swing.cancel();
        const bool swingStruck = ai->swing.tick(dt);

        const glm::vec3 pos = tf->position;
        const physics::CreatureBody body = bodyOf(def);
        const Swing swing = swingOf(def);
        // Опора считается в конце кадра тем же кодом, что у игрока.
        if (auto* lo = reg.get<ecs::Locomotion>(e)) lo->grounded = ai->motion.onGround;

        // Смерть
        if (ai->state == NpcAI::Dead || hp->current <= 0.f) {
            ai->state = NpcAI::Dead;
            ai->deathTimer += dt;
            if (ai->deathTimer > 3.0f) toRemove.push_back(e);
            vel->linear.x *= std::exp(-8.f * dt);
            vel->linear.z *= std::exp(-8.f * dt);
            continue;
        }

        // Диалог — NPC стоит, но всё равно падает, если под ним
        // разобрали пол: гравитацию ведёт общий шаг в конце кадра.
        if (ai->inDialogue) {
            vel->linear.x *= std::exp(-8.f * dt);
            vel->linear.z *= std::exp(-8.f * dt);
            physics::stepCreature(world, ai->motion, tf->position, vel->linear,
                                  body, dt, false);
            continue;
        }

        // ---- Угроза деревне ----
        //
        // Раньше врага искали только в Idle и Wander. Значит защитник,
        // уже вошедший в бой, не видел ни второго волка, ни того, что
        // первый давно мёртв: он стоял над трупом до конца времён.
        // Теперь осмотр идёт ВСЕГДА, два раза в секунду.
        if (def.defender && def.aggroRange > 0.f && ai->scanCooldown <= 0.f) {
            ai->scanCooldown = 0.5f;
            const ecs::Entity enemy = findGuardTarget(reg, who, def,
                                                      pos, ai->homePos,
                                                      def.aggroRange);
            // Увидеть врага надо ГЛАЗАМИ: сквозь стену дома тварь
            // не видно. Вплотную — слышно и так.
            bool noticed = enemy.valid();
            if (noticed && ai->guardTarget != (u32)enemy) {
                auto* etf = reg.get<Transform>(enemy);
                if (etf) {
                    glm::vec3 d = etf->position - pos;
                    d.y = 0.f;
                    noticed = glm::length(d) < 4.f ||
                              hasLOS(world, pos + glm::vec3(0.f, 1.5f, 0.f),
                                     etf->position + glm::vec3(0.f, 0.9f, 0.f));
                }
            }
            if (noticed) {
                const bool fresh = (ai->guardTarget != (u32)enemy);
                ai->guardTarget = (u32)enemy;
                ai->alertTimer = 6.f;
                if (ai->state != NpcAI::Combat) {
                    ai->state = NpcAI::Combat;
                    ai->stateTime = 0.f;
                }
                if (fresh) ai->repathCooldown = 0.f;
            } else if (ai->state == NpcAI::Combat && ai->alertTimer <= 0.f) {
                // Врагов нет и тревога отзвучала — по домам.
                ai->guardTarget = 0;
                ai->state = NpcAI::Idle;
                ai->stateTime = 0.f;
                ai->path.clear();
                ai->pathIndex = 0;
            }
        }

        // ---- Дурная слава игрока ----
        //
        // Деревня, с которой игрок в ссоре, не только зовёт стражу:
        // тот, кому драться нечем, отступает. Порог — тот же, по
        // которому с ним перестают разговаривать: кто не станет
        // говорить, не станет и стоять рядом.
        //
        // Близко — это близко к жителю ИЛИ к его дому: встань
        // ненавистный у чужого порога, и хозяин иначе метался бы между
        // «отойти» и «вернуться домой».
        glm::vec3 shunFrom{ 0.f };
        bool shun = false;
        if (!def.defender && def.faction != factions::FactionId::None) {
            f32 best = SHUN_DISTANCE;
            for (const sim::ParticipantView& p : who) {
                if (!p.entity.valid()) continue;
                auto* rep = reg.get<factions::Reputation>(p.entity);
                if (!rep || factions::modifiersFor(rep->tier(def.faction)).talksToPlayer)
                    continue;
                auto* ptf = reg.get<Transform>(p.entity);
                if (!ptf) continue;
                glm::vec3 d = pos - ptf->position;
                glm::vec3 h = ai->homePos - ptf->position;
                d.y = h.y = 0.f;
                const f32 gap = std::min(glm::length(d), glm::length(h));
                if (gap >= best) continue;
                best = gap;
                shunFrom = ptf->position;
                shun = true;
            }
        }

        // ---- Безоружные разбегаются ----
        //
        // Пекарь и торговец стояли посреди боя как столбы и умирали
        // молча. Драться им нечем, но убежать они могут. Кого прикрывают
        // («защити», holdAtWork), — не бежит: его держат на месте, и
        // бегство увело бы стаю в деревню.
        if (!def.defender && def.attackDamage <= 0.f && !ai->holdAtWork &&
            ai->state != NpcAI::Flee && ai->state != NpcAI::Travel)
        {
            if (threatNear(reg, pos, 10.f).valid()) {
                ai->state = NpcAI::Flee;
                ai->stateTime = 0.f;
            }
        }

        switch (ai->state) {

        case NpcAI::Idle: {
            vel->linear.x *= std::exp(-6.f * dt);
            vel->linear.z *= std::exp(-6.f * dt);

            // Отступить от того, кого не выносят, и ждать, пока уйдёт.
            // Отступление впереди распорядка и возвращения домой: иначе
            // житель шёл бы к колодцу мимо ненавистного или возвращался
            // в дом, у порога которого тот стоит.
            if (shun) {
                glm::vec3 away = pos - shunFrom;
                away.y = 0.f;
                const f32 gap = glm::length(away);
                if (gap > 1e-3f && gap < SHUN_DISTANCE) {
                    away /= gap;
                    vel->linear.x = away.x * def.moveSpeed;
                    vel->linear.z = away.z * def.moveSpeed;
                }
                // Отошёл — стои́т: скорость уже погашена выше.
                break;
            }

            // ---- Распорядок дня ----
            //
            // Ночь — дома, вечер — у колодца, день — работа (ниже,
            // приказом поселения), утро — у своего дома. Защитник живёт
            // иначе: караул не спит и к колодцу не ходит, иначе деревню
            // некому сторожить как раз в темноте.
            //
            // В тревоге вечернего сбора нет: соседа убили или он умер
            // от голода — и деревня сидит по домам, а не стоит на миру.
            if (settlements && hasHome(*tag) && !def.defender) {
                const bool fear = alarmed(tag->home) ||
                                  (part == Daypart::Evening && grieving(tag));
                // Трактирщик вечером — в зале, у себя, а не на миру:
                // в таверне как раз сидят (ProfessionDef::eveningShift).
                const bool atWork = part == Daypart::Evening && !fear &&
                                    settlements->eveningShift(tag->home, tag->persistKey);
                if (part == Daypart::Sleep ||
                    (part == Daypart::Evening && fear))
                {
                    ai->state = NpcAI::Sleep;
                    ai->stateTime = 0.f;
                    ai->settled = false;
                    ai->path.clear();
                    ai->pathIndex = 0;
                    ai->repathCooldown = 0.f;
                    break;
                }
                if (part == Daypart::Evening && !atWork) {
                    ai->state = NpcAI::Rest;
                    ai->stateTime = 0.f;
                    ai->settled = false;
                    ai->path.clear();
                    ai->pathIndex = 0;
                    ai->repathCooldown = 0.f;
                    break;
                }
            }

            // Работник днём уходит на своё место: приказ даёт поселение
            // (рабочие часы, жив, ещё не работал в эти сутки).
            if (settlements && hasHome(*tag) && ai->workCheck <= 0.f) {
                ai->workCheck = 2.f;
                // Вернулся в мир с грузом в руках (ушёл из виду по
                // дороге) — он дома: груз на склад.
                settlements->deliver(tag->home, tag->persistKey);
                // Утро — в заросли (ROADMAP 3.4.14, шаг 8; решение
                // автора 25 октября 2026): кому сбор выпал в эти сутки,
                // идёт к настоящему спелому растению у колодца.
                glm::vec3 well;
                u64 gday = 0;
                if (!def.defender && settlements->gatherOrder(tag->home, tag->persistKey, well, gday) &&
                    ai->gatherDay != gday) {
                    ai->gatherDay = gday;
                    world::FloraKind kind{};
                    if (findPlant(world, well, items::gathering().villagers.radius, pos, ai->plantCell, kind)) {
                        ai->gathering = true;
                        ai->plantKind = (u8)kind;
                        ai->plantsLeft = (u8)items::gathering().villagers.plants;
                        ai->gatherWell = well;
                        ai->state = NpcAI::Work;
                        ai->workPhase = NpcAI::ToSite;
                        ai->workSpot = glm::vec3(ai->plantCell) + glm::vec3(0.5f, 0.f, 0.5f);
                        ai->stateTime = 0.f;
                        ai->repathCooldown = 0.f;
                        break;
                    }
                }
                glm::vec3 spot;
                bool atHome = false;
                if (settlements->workOrder(tag->home, tag->persistKey, spot, &atHome)) {
                    ai->gathering = false;
                    ai->state = NpcAI::Work;
                    ai->workPhase = NpcAI::ToSite;
                    // У себя — там, где стоит его сущность: хозяина
                    // таверны и мастерской спавнер ставит в постройку.
                    ai->workSpot = atHome ? ai->homePos : spot;
                    ai->stateTime = 0.f;
                    ai->repathCooldown = 0.f;
                    break;
                }
            }

            // Пост стражника под угрозой — у околицы (guardPost): он
            // держит край деревни со стороны своего места, на коротком
            // поводке. Остальные живут у своего места, как прежде.
            u8 threat = 0;
            glm::vec3 anchor = ai->homePos;
            if (def.defender && tag && hasHome(*tag)) {
                glm::vec3 well;
                threat = threatLevel(tag->home);
                if (threat > 0 && settlements->wellOf(tag->home, well))
                    anchor = standablePost(world, guardPost(ai->homePos, well, threat), ai->homePos,
                                           ai->moveParams);
            }

            // Далеко от дома — возвращаемся. Защитник после погони
            // иначе так и остался бы стоять там, где кончился бой.
            {
                glm::vec3 home = anchor - pos;
                home.y = 0.f;
                if (glm::length(home) > 6.f) {
                    ai->state = NpcAI::Wander;
                    ai->wanderTarget = anchor;
                    ai->stateTime = 0.f;
                    ai->repathCooldown = 0.f;
                    break;
                }
            }

            // Порог, угол и радиус — три броска одного ключа: житель,
            // такт. Порог тянется каждый такт, как и прежде.
            const u64 key = sim::entityKey(reg, content::RAND_NPC_IDLE, e);
            if (ai->stateTime > sim::rangeOf(sim::subKey(key, 0), IDLE_MIN, IDLE_MAX)) {
                ai->state = NpcAI::Wander;
                ai->stateTime = 0.f;
                f32 a = sim::rangeOf(sim::subKey(key, 1), 0.f, 6.28318f);
                // Настороже от дома далеко не отходят: тот же бросок,
                // вдвое короче поводок.
                const f32 leash = (alarmed(tag->home) || threat > 0) ? WANDER_RADIUS * 0.5f
                                                                      : WANDER_RADIUS;
                f32 r = sim::rangeOf(sim::subKey(key, 2), 2.f, leash);
                ai->wanderTarget = anchor +
                    glm::vec3(std::cos(a) * r, 0, std::sin(a) * r);
            }
            break;
        }

        case NpcAI::Wander: {
            glm::vec3 d = ai->wanderTarget - pos;
            d.y = 0.f;
            const f32 len = glm::length(d);
            if (len < 0.8f || ai->stateTime > 12.f) {
                ai->state = NpcAI::Idle;
                ai->stateTime = 0.f;
                ai->path.clear();
                ai->pathIndex = 0;
                break;
            }
            const glm::vec3 dir = steerTo(world, *ai, pos, ai->wanderTarget, 2.0f);
            vel->linear.x = dir.x * def.moveSpeed;
            vel->linear.z = dir.z * def.moveSpeed;
            break;
        }

        case NpcAI::Combat: {
            const ecs::Entity target = reg.fromId(ai->guardTarget);
            auto* ttf = reg.get<Transform>(target);
            auto* thp = reg.get<Health>(target);
            if (!ttf || !thp || thp->current <= 0.f) {
                // Цель кончилась. Не домой сразу: рядом может быть
                // второй, и осмотр в начале кадра его найдёт.
                ai->guardTarget = 0;
                if (ai->alertTimer <= 0.f) {
                    ai->state = NpcAI::Idle;
                    ai->stateTime = 0.f;
                }
                vel->linear.x *= std::exp(-6.f * dt);
                vel->linear.z *= std::exp(-6.f * dt);
                break;
            }

            // Ушёл за околицу — не преследуем: деревню защищают в
            // деревне.
            glm::vec3 fromHome = ttf->position - ai->homePos;
            fromHome.y = 0.f;
            if (glm::length(fromHome) > DEFEND_RADIUS * 1.25f) {
                ai->guardTarget = 0;
                ai->state = NpcAI::Idle;
                ai->stateTime = 0.f;
                ai->path.clear();
                ai->pathIndex = 0;
                break;
            }

            glm::vec3 d = ttf->position - pos;
            d.y = 0.f;
            const f32 dist = glm::length(d);

            if (dist < swing.reach) {
                vel->linear.x *= std::exp(-4.f * dt);
                vel->linear.z *= std::exp(-4.f * dt);
                ai->path.clear();
                ai->pathIndex = 0;
                if (!ai->swing.winding() && ai->attackCooldown <= 0.f) {
                    ai->swing.begin(swing.windup);
                    // Звук — В НАЧАЛЕ замаха. Раньше он приходил
                    // вместе с уроном и потому не предупреждал ни о
                    // чём.
                    audio::events().mobAttack(tf->position);
                }
            } else {
                // Бежим на врага БЕГОМ и ПО ПУТИ: прямая упиралась в
                // угол первого же дома, и защитник топтался у стены,
                // пока волк за ней грыз жителя.
                const glm::vec3 dir = steerTo(world, *ai, pos, ttf->position, 0.6f);
                const f32 speed = def.moveSpeed * 1.35f;
                vel->linear.x = dir.x * speed;
                vel->linear.z = dir.z * speed;
            }

            // Замах дошёл до цели. Досягаемость проверяется ЗДЕСЬ, в
            // момент попадания: волк, успевший отскочить за время
            // замаха, уходит из-под удара — и стражник рубит воздух.
            if (swingStruck) {
                if (dist < swing.reach) npcAttack(reg, e, target, swing);
                else                    audio::events().swingLight(tf->position);
                ai->attackCooldown = swing.period;
            }

            // Смотреть надо на того, кого бьёшь, — даже стоя на
            // месте в замахе. moveYaw при остановке держит прежнее
            // направление, и защитник рубил, отвернувшись.
            if (auto* fc = reg.get<ecs::Facing>(e))
                if (dist > 0.01f) fc->moveYaw = std::atan2(d.x, d.z);
            break;
        }

        case NpcAI::Flee: {
            // Бежим от ближайшей твари, а если её нет — от ближайшего
            // участника. Прежний вариант всегда убегал от игрока:
            // житель, которого грызёт волк, бежал ОТ подошедшей подмоги.
            const sim::ParticipantView* nearest = sim::nearestParticipant(who, pos);
            glm::vec3 from = nearest ? nearest->position : pos;
            if (const ecs::Entity th = threatNear(reg, pos, 14.f); th.valid())
                if (auto* ttf = reg.get<Transform>(th)) from = ttf->position;

            glm::vec3 away = pos - from;
            away.y = 0.f;
            const f32 len = glm::length(away);
            if (len > 0.1f) away /= len;
            vel->linear.x = away.x * def.moveSpeed * 1.5f;
            vel->linear.z = away.z * def.moveSpeed * 1.5f;

            if (ai->stateTime > 6.f && !threatNear(reg, pos, 12.f).valid()) {
                ai->state = NpcAI::Idle;
                ai->stateTime = 0.f;
            }
            break;
        }

        case NpcAI::Travel: {
            // Посыльный идёт к цели и, дойдя, меняет её местами с
            // домом: одного поля хватает на маршрут туда и обратно.
            // Переселенцу (шаг 4.7) возвращаться некуда — цель у него и
            // есть дом, колодец соседа: дошёл — ждёт там, пока запись не
            // поставит его в жители соседа.
            // Сначала — изломы дороги: она обходит широкую воду.
            if (ai->roadNext < ai->road.size()) {
                glm::vec3 b = ai->road[ai->roadNext] - pos;
                b.y = 0.f;
                if (glm::length(b) < 2.5f) {
                    ++ai->roadNext;
                    ai->repathCooldown = 0.f;
                }
            }
            const bool atBend = ai->roadNext < ai->road.size();
            const glm::vec3 aim = atBend ? ai->road[ai->roadNext] : ai->travelTarget;
            glm::vec3 d = ai->travelTarget - pos;
            d.y = 0.f;
            const f32 len = glm::length(d);
            if (!atBend && len < 2.5f) {
                if (ai->travelTarget == ai->homePos) {
                    vel->linear.x = vel->linear.z = 0.f;
                    ai->state = NpcAI::Idle;
                    ai->stateTime = 0.f;
                    break;
                }
                std::swap(ai->travelTarget, ai->homePos);
                std::reverse(ai->road.begin(), ai->road.end());
                ai->roadNext = 0;
                ai->repathCooldown = 0.f;
                ai->stateTime = 0.f;
                break;
            }
            const glm::vec3 dir = steerTo(world, *ai, pos, aim, 2.5f);
            vel->linear.x = dir.x * def.moveSpeed;
            vel->linear.z = dir.z * def.moveSpeed;
            break;
        }

        case NpcAI::Work: {
            // Задача → цель → путь → действие → возврат. Не дошёл за
            // отведённое — бросает: сутки за него посчитает полночь.
            if (!settlements || ai->stateTime > WORK_GIVE_UP) {
                ai->state = NpcAI::Idle;
                ai->gathering = false;
                ai->stateTime = 0.f;
                ai->path.clear();
                ai->pathIndex = 0;
                break;
            }
            const glm::vec3 goal = ai->workPhase == NpcAI::Homeward ? ai->homePos : ai->workSpot;
            glm::vec3 d = goal - pos;
            d.y = 0.f;
            const f32 len = glm::length(d);
            if (ai->workPhase == NpcAI::AtWork) {
                vel->linear.x *= std::exp(-6.f * dt);
                vel->linear.z *= std::exp(-6.f * dt);
                // Прикрывают — работает, пока бой не кончится: уйти домой
                // посреди боя значило бы увести стаю в деревню.
                if (ai->holdAtWork) ai->stateTime = 0.f;
                ai->workTimer -= dt;
                if (ai->workTimer <= 0.f && !ai->holdAtWork && ai->gathering) {
                    // Сорвать настоящее растение — той же правкой, что
                    // рука игрока, с тем же сроком отрастания; в руки —
                    // то, что оно даёт. Сорвали раньше — ищется другое.
                    const world::FloraKind kind = (world::FloraKind)ai->plantKind;
                    const glm::ivec3 c = ai->plantCell;
                    u8 now = 0;
                    if (plantAt(world, c, kind, now) && items::plantPickable(kind, now)) {
                        const u64 where = ((u64)(u32)c.x << 40) ^ ((u64)(u32)c.y << 20) ^ (u64)(u32)c.z;
                        const f64 hold = items::plantRegrowSeconds(
                            kind, false, sim::randomKey(reg.sim().seed, content::RAND_REGROW, where, reg.sim().tick));
                        u8 was = 0;
                        if (world.editFlora(c.x, c.y, c.z, kind, items::plantAfterPick(kind, now), hold, &was) &&
                            was == now)
                            settlements->gatherPick(tag->home, tag->persistKey, kind, now);
                    }
                    if (ai->plantsLeft > 0) --ai->plantsLeft;
                    world::FloraKind next{};
                    if (ai->plantsLeft > 0 &&
                        findPlant(world, ai->gatherWell, items::gathering().villagers.radius, pos, ai->plantCell, next)) {
                        ai->plantKind = (u8)next;
                        ai->workSpot = glm::vec3(ai->plantCell) + glm::vec3(0.5f, 0.f, 0.5f);
                        ai->workPhase = NpcAI::ToSite;
                    } else {
                        ai->workPhase = NpcAI::Homeward;
                    }
                    ai->repathCooldown = 0.f;
                    break;
                }
                if (ai->workTimer <= 0.f && !ai->holdAtWork) {
                    // Сделанное — в руки: домой он несёт настоящие
                    // предметы, и по дороге их можно отнять.
                    settlements->pickUp(tag->home, tag->persistKey);
                    ai->workPhase = NpcAI::Homeward;
                    ai->repathCooldown = 0.f;
                }
                break;
            }
            if (len < WORK_ARRIVE) {
                ai->path.clear();
                ai->pathIndex = 0;
                if (ai->workPhase == NpcAI::ToSite) {
                    ai->workPhase = NpcAI::AtWork;
                    ai->workTimer = ai->gathering ? GATHER_SECONDS : WORK_SECONDS;
                } else {
                    // Дома: груз — на склад.
                    settlements->deliver(tag->home, tag->persistKey);
                    ai->gathering = false;
                    ai->state = NpcAI::Idle;
                    ai->stateTime = 0.f;
                }
                break;
            }
            const glm::vec3 dir = steerTo(world, *ai, pos, goal, 2.0f);
            vel->linear.x = dir.x * def.moveSpeed;
            vel->linear.z = dir.z * def.moveSpeed;
            break;
        }

        case NpcAI::Rest: {
            // Вечер: у колодца, на миру. Колодец — середина деревни, и
            // место у него у каждого своё: кольцо вокруг, угол и радиус
            // — от постоянного ключа жителя. Иначе все приходят в одну
            // точку и стоят друг в друге.
            // Убили соседа — сбор кончился, не дожидаясь темноты.
            if (part != Daypart::Evening || !settlements || shun ||
                alarmed(tag->home))
            {
                ai->state = NpcAI::Idle;
                ai->stateTime = 0.f;
                ai->path.clear();
                ai->pathIndex = 0;
                break;
            }
            if (ai->settled) {
                vel->linear.x *= std::exp(-6.f * dt);
                vel->linear.z *= std::exp(-6.f * dt);
                break;
            }
            if (ai->restSpot.y == 0.f) {
                glm::vec3 well;
                if (!settlements->wellOf(tag->home, well)) {
                    ai->state = NpcAI::Idle;
                    ai->stateTime = 0.f;
                    break;
                }
                const u64 k = sim::subKey(tag->persistKey, 11);
                const f32 a = sim::rangeOf(k, 0.f, 6.28318f);
                const f32 r = sim::rangeOf(sim::subKey(k, 1), REST_RING_MIN, REST_RING_MAX);
                ai->restSpot = well + glm::vec3(std::cos(a) * r, 0.f, std::sin(a) * r);
            }
            glm::vec3 d = ai->restSpot - pos;
            d.y = 0.f;
            // Не дошёл за отведённое — остаётся там, где стоит: вечер
            // короткий, и топтаться в стене до темноты незачем.
            if (glm::length(d) < WORK_ARRIVE || ai->stateTime > REST_GIVE_UP) {
                ai->settled = true;
                ai->path.clear();
                ai->pathIndex = 0;
                vel->linear.x *= std::exp(-6.f * dt);
                vel->linear.z *= std::exp(-6.f * dt);
                break;
            }
            const glm::vec3 dir = steerTo(world, *ai, pos, ai->restSpot, 2.0f);
            vel->linear.x = dir.x * def.moveSpeed;
            vel->linear.z = dir.z * def.moveSpeed;
            break;
        }

        case NpcAI::Sleep: {
            // Ночь: дома. Постели в мире нет — житель стоит у своего
            // места и не бродит; с улицы это и видно: деревня ночью
            // пуста, а не гуляет в темноте.
            // Дома он, пока ночь — или пока вечер в тревоге: то же
            // условие, по которому сюда и попал (Idle выше). Проверять
            // «не утро и не день» было бы не тем же самым: часы мира
            // могут прийти в вечер и из ночи — после загрузки или
            // когда деревня успокоилась, — и житель оставался спать до
            // следующего утра.
            const bool indoors = part == Daypart::Sleep ||
                                 (part == Daypart::Evening &&
                                  (alarmed(tag->home) || grieving(tag)));
            if (!indoors || shun) {
                ai->state = NpcAI::Idle;
                ai->stateTime = 0.f;
                ai->settled = false;
                ai->path.clear();
                ai->pathIndex = 0;
                break;
            }
            if (ai->settled) {
                vel->linear.x *= std::exp(-6.f * dt);
                vel->linear.z *= std::exp(-6.f * dt);
                break;
            }
            glm::vec3 d = ai->homePos - pos;
            d.y = 0.f;
            if (glm::length(d) < SLEEP_ARRIVE || ai->stateTime > SLEEP_GIVE_UP) {
                ai->settled = true;
                ai->path.clear();
                ai->pathIndex = 0;
                vel->linear.x *= std::exp(-6.f * dt);
                vel->linear.z *= std::exp(-6.f * dt);
                break;
            }
            const glm::vec3 dir = steerTo(world, *ai, pos, ai->homePos, 2.0f);
            vel->linear.x = dir.x * def.moveSpeed;
            vel->linear.z = dir.z * def.moveSpeed;
            break;
        }

        case NpcAI::Talk:
        case NpcAI::Follow:
        case NpcAI::Dead:
        default: break;
        }

        // ---- Движение ----
        const glm::vec2 wish{ vel->linear.x, vel->linear.z };
        const bool wantsMove = glm::dot(wish, wish) > 0.04f;
        physics::stepCreature(world, ai->motion, tf->position, vel->linear,
                              body, dt, wantsMove);

        // Упёрлись и стоим — прыжок через забор и новый путь.
        if (ai->motion.stuckTime > 0.6f && ai->jumpCooldown <= 0.f) {
            if (physics::tryJump(ai->motion, vel->linear, body)) {
                ai->jumpCooldown = 1.2f;
                ai->motion.stuckTime = 0.f;
            }
            ai->repathCooldown = 0.f;
        }

        if (tf->position.y < -10.f) toRemove.push_back(e);
    }

    for (ecs::Entity e : toRemove) {
        forgetOffers(reg, e);
        reg.destroy(e);
    }
}

void forgetOffers(ecs::Registry& reg, ecs::Entity npc) {
    NpcAI* ai = reg.get<NpcAI>(npc);
    if (!ai) return;
    for (const NpcAI::QuestOffer& o : ai->offers) {
        const ecs::Entity qe = reg.fromId(o.quest);
        const quests::Quest* q = reg.get<quests::Quest>(qe);
        if (q && q->state == quests::QuestState::Available && !q->isStory()) reg.destroy(qe);
    }
    ai->offers.clear();
}

} // namespace npc
