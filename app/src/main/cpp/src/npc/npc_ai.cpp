/**
 * @file npc_ai.cpp
 * @brief NPC: роли, диалоги с ветвлением, поведение жителей.
 */
#include "npc_ai.h"
#include "dialogue.h"
#include "../settlement/memory.h"
#include "../settlement/situation.h"
#include "routine.h"
#include "../ecs/components.h"
#include "../combat/components.h"
#include "../combat/status_effects.h"
#include "../combat/hit_detection.h"
#include "../factions/faction.h"
#include "../world/block_types.h"
#include "../world/features.h"
#include "../world/village_deeds.h"
#include "../world/building_plan.h"
#include "../sim/keyed_random.h"
#include "../world/ai/pathfinding.h"
#include "../physics/creature_motion.h"
#include "../combat/weapon.h"
#include "../core/log.h"
#include "../sim/entity_key.h"
#include "../content/random_streams.h"
#include "../settlement/settlement.h"
#include "../quests/quest.h"
#include "../items/gathering.h"
#include "../world/cues.h"
#include <cmath>
#include <algorithm>
#include <unordered_map>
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
/// Сколько житель рвёт одно растение у колодца — как рука игрока.
constexpr f32 GATHER_SECONDS = 1.5f;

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

/// Ключ ритма поиска пути (world::ai::PathRhythm): у жителя деревни —
/// его постоянный ключ, у прочих — место дома; не порядок появления,
/// который зависит от того, где ходил участник.
u64 rhythmKey(const NpcAI& ai, const NpcTag& tag) {
    if (tag.persistKey != 0) return tag.persistKey;
    const glm::ivec3 h{ (i32)std::floor(ai.homePos.x), (i32)std::floor(ai.homePos.y),
                        (i32)std::floor(ai.homePos.z) };
    return sim::mix64(((u64)(u32)h.x << 32) ^ ((u64)(u32)h.z << 8) ^ (u64)(u32)h.y);
}

/// Поиск пути — в свой такт жителя (PathRhythm; решение автора 7 ноября
/// 2026): общего предела на такт нет — один A* это тысячи чтений
/// вокселей, но два десятка жителей со своими ритмами и откатами
/// разнесены по тактам. @return шёл ли поиск.
bool repath(world::ChunkManager& world, NpcAI& ai,
            const glm::vec3& from, const glm::vec3& to)
{
    if (!ai.pathRhythm.slot()) return false;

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
    return true;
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
    // Не свой такт — поиск в свой, через такт-другой, а не через целый
    // откат; до него — по старому пути или напрямую.
    if (ai.repathCooldown <= 0.f && repath(world, ai, pos, goal)) ai.repathCooldown = repathEvery;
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

/// Раненый житель бежит от ударившего, пока тот ближе этого.
constexpr f32 FLEE_KEEP = 10.f;

/// Живой участник по номеру сущности; пусто — не участник или пал.
ecs::Entity liveParticipant(ecs::Registry& reg, sim::Participants who, u32 id) {
    if (id == 0) return {};
    for (const sim::ParticipantView& p : who) {
        if ((u32)p.entity != id) continue;
        const auto* hp = reg.get<ecs::Health>(p.entity);
        return hp && hp->current > 0.f && !reg.has<combat::Slain>(p.entity) ? p.entity
                                                                             : ecs::Entity{};
    }
    return {};
}

ecs::Entity findGuardTarget(ecs::Registry& reg,
                            sim::Participants who,
                            const NpcDef& def,
                            const NpcAI& ai,
                            const glm::vec3& pos,
                            const glm::vec3& home,
                            f32 maxDist)
{
    // Ударивший жителя на глазах у защитника — враг на время тревоги,
    // какой бы ни была его слава у фракции (NPC-008).
    if (ai.grudgeTimer > 0.f)
        if (const ecs::Entity g = liveParticipant(reg, who, ai.grudge); g.valid())
            if (const auto* tf = reg.get<Transform>(g)) {
                glm::vec3 d = tf->position - pos;
                d.y = 0.f;
                if (glm::dot(d, d) < maxDist * maxDist) return g;
            }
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

/// Враги по клеткам — на один проход updateNpcs (аудит AA-готовности,
/// PERF-001): осмотр угроз перебирал все сущности со здоровьем на каждого
/// жителя до трёх раз за такт — пятая часть такта при двух сотнях тварей.
/// Ответ — тот же, что у перебора: первый враг в порядке пула здоровья,
/// с живой проверкой здоровья и места; клетки — по месту на начало прохода
/// с запасом MARGIN (твари в проходе жителей не ходят). Пул сменился
/// посреди прохода (кто-то ушёл или пришёл) — перебором, как прежде.
struct ThreatIndex {
    static constexpr f32 CELL = 16.f;
    static constexpr f32 MARGIN = 2.f;
    struct Entry { u32 idx; ecs::Entity e; };
    usize builtSize = 0;
    std::unordered_map<u64, std::vector<Entry>> cells;
    static u64 key(i32 cx, i32 cz) { return ((u64)(u32)cx << 32) | (u64)(u32)cz; }
    void build(ecs::Registry& reg) {
        cells.clear();
        auto& hp = reg.pool<ecs::Health>();
        builtSize = hp.size();
        for (usize i = 0; i < hp.size(); ++i) {
            const ecs::Entity e = hp.entityAt((u32)i);
            if (!reg.has<ecs::EnemyTag>(e)) continue;
            const auto* tf = reg.get<ecs::Transform>(e);
            if (!tf) continue;
            cells[key((i32)std::floor(tf->position.x / CELL), (i32)std::floor(tf->position.z / CELL))]
                .push_back({ (u32)i, e });
        }
    }
};
ThreatIndex* g_threats = nullptr;

ecs::Entity threatNearScan(ecs::Registry& reg, const glm::vec3& pos, f32 radius) {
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

/// Есть ли рядом враждебная тварь, от которой безоружному надо бежать.
ecs::Entity threatNear(ecs::Registry& reg, const glm::vec3& pos, f32 radius) {
    auto& hp = reg.pool<ecs::Health>();
    if (!g_threats || g_threats->builtSize != hp.size()) return threatNearScan(reg, pos, radius);
    const f32 r2 = radius * radius;
    const f32 reach = radius + ThreatIndex::MARGIN;
    const i32 x0 = (i32)std::floor((pos.x - reach) / ThreatIndex::CELL);
    const i32 x1 = (i32)std::floor((pos.x + reach) / ThreatIndex::CELL);
    const i32 z0 = (i32)std::floor((pos.z - reach) / ThreatIndex::CELL);
    const i32 z1 = (i32)std::floor((pos.z + reach) / ThreatIndex::CELL);
    u32 best = ~0u;
    ecs::Entity bestE{};
    for (i32 cz = z0; cz <= z1; ++cz)
        for (i32 cx = x0; cx <= x1; ++cx) {
            const auto it = g_threats->cells.find(ThreatIndex::key(cx, cz));
            if (it == g_threats->cells.end()) continue;
            for (const ThreatIndex::Entry& en : it->second) {
                if (en.idx >= best) continue;
                // Пул не тот, что при постройке (ушедший заменён
                // последним), — перебором.
                if (hp.entityAt(en.idx) != en.e) return threatNearScan(reg, pos, radius);
                // Сущность — на своём месте пула здоровья: здоровье — по
                // тому же индексу, без поиска.
                const ecs::Health* h = &hp.at(en.idx);
                auto* tf = reg.get<ecs::Transform>(en.e);
                if (!tf || h->current <= 0.f) continue;
                glm::vec3 d = tf->position - pos;
                d.y = 0.f;
                if (glm::dot(d, d) < r2) {
                    best = en.idx;
                    bestE = en.e;
                }
            }
        }
    return bestE;
}

/// Защитник берёт участника `by` целью на время тревоги (NPC-008).
void grudgeOn(NpcAI& g, ecs::Entity by) {
    g.grudge      = (u32)by;
    g.grudgeTimer = ASSAULT_ALERT_S;
    g.guardTarget = (u32)by;
    g.alertTimer  = std::max(g.alertTimer, 6.f);
    if (g.state != NpcAI::Combat) {
        g.state = NpcAI::Combat;
        g.stateTime = 0.f;
    }
    g.repathCooldown = 0.f;
}

/// Безоружный бежит от участника `by` (NPC-008). Кого прикрывают
/// («защити»), не бежит: бегство увело бы стаю; путник — в дороге.
void fleeFromParticipant(NpcAI& ai, ecs::Entity by) {
    if (ai.holdAtWork || ai.state == NpcAI::Travel) return;
    ai.state     = NpcAI::Flee;
    ai.fleeFrom  = (u32)by;
    ai.gathering = false;
    ai.stateTime = 0.f;
}

/// Малый штраф репутации у фракции `f` (NPC-008).
void assaultPenalty(ecs::Registry& reg, ecs::Entity by, factions::FactionId f) {
    if (f == factions::FactionId::None) return;
    if (auto* rep = reg.get<factions::Reputation>(by)) rep->add(f, -factions::REP_ASSAULT_PENALTY);
}

/// Ответ деревни на удар участника `by` по жителю `victim` (NPC-008;
/// решение автора 31 октября 2026).
void answerAssault(world::ChunkManager& world, ecs::Registry& reg, ecs::Entity victim,
                   NpcAI& ai, const NpcDef& def, const NpcTag& tag, const glm::vec3& pos,
                   ecs::Entity by, settlement::Settlements* settlements, bool victimAlive)
{
    // Отметка «напал» у поселения и малый штраф у фракции — раз на
    // жителя за сутки: молотить одного жителя не дороже одного удара,
    // а обходить деревню с мечом — дорого.
    if (settlements && hasHome(tag) && tag.persistKey &&
        settlements->markAssault(tag.home, tag.persistKey, reg.stableId(by)))
        assaultPenalty(reg, by, def.faction);

    // Раненый: защитник отвечает сам, безоружный бежит от ударившего.
    // Убитому отвечать нечем — за него отвечает стража.
    if (victimAlive && def.defender) grudgeOn(ai, by);
    else if (victimAlive)            fleeFromParticipant(ai, by);

    // Стража, видевшая удар: защитники той же деревни на расстоянии
    // взгляда и с видом на раненого. Сквозь стену дома удара не видно;
    // вплотную — слышно.
    if (!hasHome(tag)) return;
    auto& pool = reg.pool<NpcAI>();
    for (usize i = 0; i < pool.size(); ++i) {
        const ecs::Entity g = pool.entityAt((u32)i);
        if (g == victim) continue;
        const auto* gt  = reg.get<NpcTag>(g);
        const auto* gtf = reg.get<Transform>(g);
        const auto* ghp = reg.get<ecs::Health>(g);
        if (!gt || !gtf || !ghp || ghp->current <= 0.f || gt->home != tag.home) continue;
        const NpcDef& gd = npcRegistry().get(gt->id);
        if (!gd.defender || gd.aggroRange <= 0.f) continue;
        glm::vec3 d = pos - gtf->position;
        d.y = 0.f;
        if (glm::dot(d, d) > gd.aggroRange * gd.aggroRange) continue;
        if (glm::length(d) >= 4.f &&
            !hasLOS(world, gtf->position + glm::vec3(0.f, 1.5f, 0.f),
                    pos + glm::vec3(0.f, 0.9f, 0.f)))
            continue;
        grudgeOn(*pool.get(g), by);
    }
}

/// Колодец деревни — квадрат 5 на 5 с навесом (world::stampWell):
/// столько от его середины по сторонам и столько по высоте.
constexpr i32 WELL_HALF = 2;
constexpr i32 WELL_BELOW = 3, WELL_ABOVE = 5;
/// Дом — участок со стенами (VillagePlot) и свесом кровли в блок, а с
/// фасада — крыльцо, навес и горн на два блока от стены; по высоте — от
/// фундамента под полом (world::houseFloorY) до конька.
constexpr i32 HOUSE_EAVES = 1, HOUSE_FRONT = 2;
constexpr i32 HOUSE_BELOW = 2, HOUSE_ABOVE = 16;
/// Видевший — житель той же деревни не дальше этого, с видом на
/// клетку или на разбиравшего; вплотную — слышно и так.
constexpr f32 VANDAL_SEEN_R = 18.f;

/// Природный грунт: им двор лежит у дома, и копать его — не разбирать дом.
bool naturalGround(u16 b) {
    return b == world::GRASS || b == world::DIRT || b == world::SAND || b == world::GRAVEL ||
           b == world::SNOW;
}

} // namespace

bool answerVandalism(world::ChunkManager& world, ecs::Registry& reg, ecs::Entity by,
                     const glm::ivec3& cell, u16 broken)
{
    const auto* byTf = reg.get<Transform>(by);
    const auto* byHp = reg.get<ecs::Health>(by);
    if (!byTf || !byHp || byHp->current <= 0.f || reg.has<combat::Slain>(by)) return false;

    // Чья деревня: ближайшая, той же меркой, что у дел мира
    // (world::villageAtPoint). Колодец — в её участке сетки, и номер
    // поселения — по нему.
    const world::VillageSite site = world::villageAtPoint(world, cell);
    if (!site.exists) return false;
    const i32 vsx = (i32)std::floor((f32)site.center.x / (f32)world::SUPER_CHUNK_BLOCKS);
    const i32 vsz = (i32)std::floor((f32)site.center.z / (f32)world::SUPER_CHUNK_BLOCKS);

    // Какая постройка: колодец (0) или дом участка i (1 + i). Земля
    // между домами, улица и огород — не постройка.
    i32 building = -1;
    if (std::abs(cell.x - site.center.x) <= WELL_HALF && std::abs(cell.z - site.center.z) <= WELL_HALF &&
        cell.y >= site.center.y - WELL_BELOW && cell.y <= site.center.y + WELL_ABOVE) {
        building = 0;
    } else {
        world::VillagePlot plots[world::VILLAGE_PLOTS_MAX];
        const u32 n = world::villagePlots(site, world.generator(), world.seed(), plots);
        const world::FeatureContext fctx{ &world.generator(), world.seed() };
        for (u32 i = 0; i < n && building < 0; ++i) {
            const world::VillagePlot& p = plots[i];
            if (!p.built) continue;
            i32 x0 = p.x - HOUSE_EAVES, x1 = p.x + p.w - 1 + HOUSE_EAVES;
            i32 z0 = p.z - HOUSE_EAVES, z1 = p.z + p.d - 1 + HOUSE_EAVES;
            switch (p.face) {
                case world::Facing::NegZ: z0 = p.z - HOUSE_FRONT;           break;
                case world::Facing::PosZ: z1 = p.z + p.d - 1 + HOUSE_FRONT; break;
                case world::Facing::NegX: x0 = p.x - HOUSE_FRONT;           break;
                default:                  x1 = p.x + p.w - 1 + HOUSE_FRONT; break;
            }
            if (cell.x < x0 || cell.x > x1 || cell.z < z0 || cell.z > z1) continue;
            // Пол дома, а не улицы у дорожки: на склоне они расходятся на
            // несколько блоков (проверяющий, 1 ноября 2026).
            const i32 floorY = world::houseFloorY(fctx, p.x, p.z, p.w, p.d);
            if (cell.y > floorY + HOUSE_ABOVE) continue;
            // Под стенами — и фундамент. Вне стен (свес, крыльцо, навес) —
            // от настила крыльца вверх, и природный грунт двора на уровне
            // земли — не дом: копать землю у порога — не разбирать дом.
            const bool inWalls = cell.x >= p.x && cell.x < p.x + p.w && cell.z >= p.z && cell.z < p.z + p.d;
            bool part = false;
            if (inWalls)                part = cell.y >= floorY - HOUSE_BELOW;
            else if (cell.y >= floorY)  part = true;
            else                        part = cell.y == floorY - 1 && !naturalGround(broken);
            if (part) building = 1 + (i32)i;
        }
    }
    if (building < 0) return false;

    // Видевшие — живые жители этой деревни.
    const settlement::SettlementId home = settlement::settlementId(vsx, vsz);
    const glm::vec3 at = glm::vec3(cell) + glm::vec3(0.5f);
    const glm::vec3 byBody = byTf->position + glm::vec3(0.f, 0.9f, 0.f);
    // Чья постройка — того и фракция штрафа: хозяина дома (жилец
    // участка), у колодца и у дома без хозяина — фракция жителей деревни
    // (проверяющий, 1 ноября 2026: прежде — фракция первого в пуле).
    factions::FactionId faction = factions::FactionId::None;
    settlement::Settlements* settlements = reg.service<settlement::Settlements>();
    if (const settlement::Settlement* st = settlements ? settlements->find(home) : nullptr; st && building > 0)
        for (const settlement::Resident& r : st->residents)
            if (r.alive && r.house == (u8)(building - 1)) {
                faction = npcRegistry().get(r.npcType).faction;
                break;
            }
    if (faction == factions::FactionId::None) faction = factions::FactionId::Villagers;
    bool seen = false;
    auto& pool = reg.pool<NpcAI>();
    for (usize i = 0; i < pool.size(); ++i) {
        const ecs::Entity e = pool.entityAt((u32)i);
        NpcAI* ai = pool.get(e);
        const auto* tag = reg.get<NpcTag>(e);
        const auto* tf  = reg.get<Transform>(e);
        const auto* hp  = reg.get<ecs::Health>(e);
        if (!ai || !tag || !tf || !hp || hp->current <= 0.f || ai->state == NpcAI::Dead) continue;
        if (tag->home != home) continue;
        // По прямой, а не по горизонтали: житель этажом ниже за
        // перекрытием «вплотную» не слышит (проверяющий, 1 ноября 2026).
        const glm::vec3 eye = tf->position + glm::vec3(0.f, 1.5f, 0.f);
        const f32 dist = glm::length(at - eye);
        if (dist > VANDAL_SEEN_R) continue;
        if (dist >= 4.f && !hasLOS(world, eye, at) && !hasLOS(world, eye, byBody)) continue;
        const NpcDef& def = npcRegistry().get(tag->id);
        if (def.defender) grudgeOn(*ai, by);
        else              fleeFromParticipant(*ai, by);
        seen = true;
    }
    if (!seen) return false;

    // Отметка «напал» и малый штраф — раз на постройку, участника и
    // сутки, как за жителя: ключ постройки — от зерна деревни.
    const u64 buildingKey = sim::mix64(((u64)site.seed << 8) ^ 0xB11D000000000000ull ^ (u64)building);
    if (settlements && settlements->markAssault(home, buildingKey, reg.stableId(by)))
        assaultPenalty(reg, by, faction);
    LOGI("деревня (%d, %d): участник разобрал %s на глазах у жителей", vsx, vsz,
         building == 0 ? "колодец" : "дом");
    return true;
}

bool inDialogue(ecs::Registry& reg, sim::Participants who, ecs::Entity npc) {
    for (const sim::ParticipantView& p : who) {
        if (!p.entity.valid()) continue;
        const ActiveDialogue* d = reg.get<ActiveDialogue>(p.entity);
        if (!d) continue;
        if (d->active && d->npcEntity == (u32)npc) return true;
        // Торговля из разговора ещё идёт — торговец у прилавка.
        if (d->tradeHold > 0.f && d->tradeNpc == (u32)npc) return true;
    }
    return false;
}

void updateNpcs(world::ChunkManager& world,
                ecs::Registry& reg,
                sim::Participants who,
                const world::DayCycle& day,
                f32 dt)
{
    // Враги по клеткам — на весь проход (ThreatIndex).
    ThreatIndex threats;
    threats.build(reg);
    g_threats = &threats;
    struct Unset { ~Unset() { g_threats = nullptr; } } unsetThreats;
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

    // Отметка «напал» (NPC-008) — у поселения, по журналу: спрашиваем
    // раз на деревню и участника за вызов.
    struct MarkMemo { settlement::SettlementId home; ecs::Entity who; bool marked; };
    std::vector<MarkMemo> markMemo;
    auto assaultMark = [&](const NpcTag& t, ecs::Entity who) {
        if (!settlements || !hasHome(t)) return false;
        for (const MarkMemo& m : markMemo)
            if (m.home == t.home && m.who == who) return m.marked;
        const bool marked = settlements->assaultedBy(t.home, reg.stableId(who));
        markMemo.push_back({ t.home, who, marked });
        return marked;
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

    // Торговля из разговора держит торговца, пока не выйдет срок или
    // участник не отойдёт от прилавка (ActiveDialogue::tradeHold).
    for (const sim::ParticipantView& p : who) {
        ActiveDialogue* d = p.entity.valid() ? reg.get<ActiveDialogue>(p.entity) : nullptr;
        if (!d || d->tradeHold <= 0.f) continue;
        d->tradeHold -= dt;
        const auto* ttf = reg.get<Transform>(reg.fromId(d->tradeNpc));
        glm::vec3 gap = ttf ? ttf->position - p.position : glm::vec3(1e9f);
        gap.y = 0.f;
        if (!ttf || glm::dot(gap, gap) > TRADE_REACH * TRADE_REACH) d->tradeHold = 0.f;
    }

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
        ai->pathRhythm.tick(rhythmKey(*ai, *tag));
        if (ai->scanCooldown > 0.f)   ai->scanCooldown -= dt;

        if (ai->jumpCooldown > 0.f)   ai->jumpCooldown -= dt;
        if (ai->alertTimer > 0.f)     ai->alertTimer -= dt;
        if (ai->grudgeTimer > 0.f)    ai->grudgeTimer -= dt;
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

        // ---- Ответ на удар участника (NPC-008) ----
        //
        // Ударили жителя — и прежде деревня молчала до седьмого
        // убийства: раненый стоял, стража ходила у постов. Теперь:
        // раненый бежит от ударившего, защитник отвечает ему, стража,
        // видевшая удар, вступается на время тревоги, у поселения —
        // отметка «напал», у фракции — малый штраф раз за сутки
        // (решение автора 31 октября 2026). Раньше смерти и разговора:
        // убитый с одного удара и житель в разговоре с другим участником
        // тоже зовут стражу (проверяющий 31 октября 2026).
        if (auto* hb = reg.get<combat::HitBy>(e); hb && hb->fresh) {
            hb->fresh = false;
            if (const ecs::Entity by = liveParticipant(reg, who, hb->source); by.valid())
                answerAssault(world, reg, e, *ai, def, *tag, pos, by, settlements,
                              ai->state != NpcAI::Dead && hp->current > 0.f);
        }

        // Смерть
        if (ai->state == NpcAI::Dead || hp->current <= 0.f) {
            ai->state = NpcAI::Dead;
            ai->deathTimer += dt;
            if (ai->deathTimer > 3.0f) toRemove.push_back(e);
            vel->linear.x *= std::exp(-8.f * dt);
            vel->linear.z *= std::exp(-8.f * dt);
            continue;
        }

        // Чанк под жителем не построен — мир о нём знает «камень до
        // потолка», и шаг по нему поднимал тело над крышами (NPC-007).
        // Житель ждёт, как тело игрока.
        // И чанки вокруг: коробка у границы задевает соседний.
        if (!world.isReadyAround(tf->position.x, tf->position.z, world::ChunkManager::BODY_READY_MARGIN)) {
            vel->linear = glm::vec3(0.f);
            continue;
        }

        // Диалог — NPC стоит, но всё равно падает, если под ним
        // разобрали пол: гравитацию ведёт общий шаг в конце кадра.
        // «В разговоре» — пока хоть один участник с ним говорит
        // (NPC-001): закрыли разговор все — житель живёт дальше.
        if (inDialogue(reg, who, e)) {
            vel->linear.x *= std::exp(-8.f * dt);
            vel->linear.z *= std::exp(-8.f * dt);
            physics::stepCreature(world, ai->motion, tf->position, vel->linear,
                                  body, dt, false);
            continue;
        }
        if (ai->state == NpcAI::Talk) {
            ai->state = NpcAI::Idle;
            ai->stateTime = 0.f;
        }

        // ---- Угроза деревне ----
        //
        // Раньше врага искали только в Idle и Wander. Значит защитник,
        // уже вошедший в бой, не видел ни второго волка, ни того, что
        // первый давно мёртв: он стоял над трупом до конца времён.
        // Теперь осмотр идёт ВСЕГДА, два раза в секунду.
        if (def.defender && def.aggroRange > 0.f && ai->scanCooldown <= 0.f) {
            ai->scanCooldown = 0.5f;
            const ecs::Entity enemy = findGuardTarget(reg, who, def, *ai,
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
                // И того, у кого отметка «напал» у этой деревни (NPC-008), —
                // кроме старосты: у него вину заглаживают.
                const bool marked = tag->id != NPC_QUEST_GIVER && assaultMark(*tag, p.entity);
                // Раздатчик при «Враждебны» говорит ради искупления
                // (SETL-001) — и не отходит: иначе за ним пришлось бы
                // гнаться (проверяющий, 31 октября 2026).
                const bool redeems = rep && givesQuests(tag->id) &&
                                     rep->tier(def.faction) == factions::ReputationTier::Hostile;
                if (!marked && (!rep || redeems || factions::modifiersFor(rep->tier(def.faction)).talksToPlayer))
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
                ai->fleeFrom = 0;   // от твари, а не от участника
                ai->gathering = false;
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
                // Утро — к растениям у колодца (ROADMAP 3.4.14, шаг 8;
                // решение автора 25 октября 2026): кому сбор выпал в эти
                // сутки, идёт к тому растению, которое сорвала бы и
                // полночь, — первому спелому в порядке суток.
                glm::vec3 well;
                u64 gday = 0;
                if (!def.defender && settlements->gatherOrder(tag->home, tag->persistKey, well, gday) &&
                    ai->gatherDay != gday) {
                    ai->gatherDay = gday;
                    settlement::GatherPlant p;
                    if (settlements->gatherTarget(tag->home, p)) {
                        ai->gathering = true;
                        ai->plantCell = p.cell;
                        ai->plantKind = (u8)p.kind;
                        ai->plantVariant = p.variant;
                        // Не больше остатка нормы суток: вернувшийся в мир
                        // житель выходит снова, а норма — одна на всех.
                        ai->plantsLeft = (u8)std::min(items::gathering().villagers.plants,
                                                      settlements->gatherLeft(tag->home));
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
                    world::sound(reg, world::Sound::MobAttack, tf->position);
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
                else                    world::sound(reg, world::Sound::SwingLight, tf->position);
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
            // Раненый — от ударившего, пока тот рядом (NPC-008).
            bool attackerNear = false;
            if (const ecs::Entity by = liveParticipant(reg, who, ai->fleeFrom); by.valid())
                if (const auto* btf = reg.get<Transform>(by)) {
                    glm::vec3 d = btf->position - pos;
                    d.y = 0.f;
                    if (glm::dot(d, d) < FLEE_KEEP * FLEE_KEEP) {
                        from = btf->position;
                        attackerNear = true;
                    }
                }

            glm::vec3 away = pos - from;
            away.y = 0.f;
            const f32 len = glm::length(away);
            if (len > 0.1f) away /= len;
            vel->linear.x = away.x * def.moveSpeed * 1.5f;
            vel->linear.z = away.z * def.moveSpeed * 1.5f;

            if (ai->stateTime > 6.f && !attackerNear && !threatNear(reg, pos, 12.f).valid()) {
                ai->state = NpcAI::Idle;
                ai->stateTime = 0.f;
                ai->fleeFrom = 0;
            }
            break;
        }

        case NpcAI::Travel: {
            // Караванщик и переселенец идут к колодцу соседа темпом своей
            // записи (travelSpeed, SIM-005) и, дойдя, ждут там: цель у
            // них и есть дом — караван привезёт груз, переселенец станет
            // жителем соседа в полночь по записи. Цель не дом — дойдя,
            // меняет её местами с домом и идёт обратно.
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
            const f32 speed = ai->travelSpeed > 0.f ? std::min(ai->travelSpeed, def.moveSpeed)
                                                    : def.moveSpeed;
            vel->linear.x = dir.x * speed;
            vel->linear.z = dir.z * speed;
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
                    // Сорвать растение — правкой мира, как у полуночи, со
                    // сроком отрастания от этой минуты; в руки — то, что
                    // оно даёт. Сорвали раньше — оно не в счёт, и житель
                    // идёт к следующему по порядку суток; правка не легла
                    // — к нему же он не возвращается.
                    const settlement::GatherPlant p{ ai->plantCell, (world::FloraKind)ai->plantKind,
                                                     ai->plantVariant };
                    if (settlements->gatherPick(tag->home, tag->persistKey, p) && ai->plantsLeft > 0)
                        --ai->plantsLeft;
                    settlement::GatherPlant next;
                    if (ai->plantsLeft > 0 && settlements->gatherLeft(tag->home) > 0 &&
                        settlements->gatherTarget(tag->home, next) && next.cell != p.cell) {
                        ai->plantCell = next.cell;
                        ai->plantKind = (u8)next.kind;
                        ai->plantVariant = next.variant;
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
