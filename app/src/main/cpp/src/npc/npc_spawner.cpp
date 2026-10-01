/**
 * @file npc_spawner.cpp
 * @brief NPC: роли, диалоги с ветвлением, поведение жителей.
 */
#include "npc_spawner.h"
#include "../physics/creature_motion.h"
#include "../combat/weapon.h"
#include "npc_rig.h"
#include "npc_def.h"
#include "npc_ai.h"
#include "../ecs/components.h"
#include "../content/stable_kinds.h"
#include "../sim/keyed_random.h"
#include "../combat/components.h"
#include "../trade/trade.h"
#include "../items/item_def.h"
#include "../items/item_pickup.h"
#include "../world/block_types.h"
#include "../core/log.h"
#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <utility>
#include <vector>

namespace npc {

using namespace ecs;

// Детерминированный уникальный ключ для NPC.
//
// Ноль — не ключ, а признак «ключа нет»: его носят разовые NPC вроде
// посыльного, и спавнер по нему никого не узнаёт. Прежняя формула
// складывала координаты и номер так, что житель 0 деревни в
// супер-чанке (0,0) получал ровно ноль — то есть квестодатель деревни
// у начала мира, где игрок и появляется. Его не было в списке уже
// живущих, и каждые 0.75 с он рождался заново: куча одинаковых
// квестодателей и торговцев на одном месте. Заодно он не получал
// стабильного идентификатора, так что ни квест на него сослаться, ни
// смерть его записать было нельзя.
//
// Поэтому биты перемешиваются тем же splitmix64, которым их мешает
// случайность симуляции (`sim::mix64`): иначе соседние координаты
// дают соседние ключи. А ноль на выходе заменяется — единственное
// значение, которое эта функция вернуть не может.
u64 npcPersistentKey(i32 sx, i32 sz, u32 idx) {
    u64 k = (u64)(u32)sx | ((u64)(u32)sz << 32);
    k ^= (u64)idx * 0x9E3779B97F4A7C15ULL;
    k = sim::mix64(k);
    return k ? k : 0x9E3779B97F4A7C15ULL;
}

ecs::Entity spawnNpc(world::ChunkManager& world,
                     ecs::Registry& reg,
                     u16 typeId,
                     const glm::vec3& at,
                     u64 persistKey)
{
    const NpcDef& def = npcRegistry().get(typeId);
    if (def.maxHealth <= 0.f) return {};

    // Место должно вмещать жителя целиком: дома ставит генератор, и
    // точка у порога легко оказывается внутри стены или косяка.
    // Раньше такого жителя каждый кадр выдавливало вверх по полблока,
    // и он уезжал на крышу собственного дома.
    physics::CreatureBody body;
    body.halfWidth = def.bodyRadius;
    body.height    = def.bodyHeight;
    glm::vec3 spot = at;
    if (!physics::settle(world, spot, body)) return {};

    const ecs::Entity e = reg.create();

    ecs::Transform tf;
    tf.position = spot;
    reg.add(e, tf);
    reg.add(e, ecs::Velocity{});
    // Поворот — состояние сущности, а не вычисление в рендере.
    // NPC доворачивается спокойнее мобов.
    reg.add(e, ecs::Facing{ 0.f, 0.f, 5.f });

    // Облик особи — из ПОСТОЯННОГО ключа, а не из номера сущности:
    // иначе селянин менял бы рост и цвет рубахи всякий раз, как чанк
    // выгружался и загружался обратно.
    const u32 look = persistKey ? (u32)(persistKey ^ (persistKey >> 32))
                                : ((u32)(i32)at.x * 73856093u) ^ ((u32)(i32)at.z * 19349663u);
    reg.add(e, ecs::Appearance{ look });

    // Длина шага — из ТОЙ ЖЕ оснастки, которую нарисует рендер: у
    // низкого селянина шаг короче, и ноги не должны при этом скользить.
    reg.add(e, ecs::Gait{ 0.f, rigFor(typeId, look).strideLength });
    reg.add(e, ecs::Locomotion{});
    reg.add(e, ecs::Health{ def.maxHealth, def.maxHealth, 0.f, 0.f });

    ecs::Collider col;
    col.halfExtents = glm::vec3(def.bodyRadius, def.bodyHeight * 0.5f,
                                def.bodyRadius);
    reg.add(e, col);

    reg.add(e, ecs::Kind{ ecs::EntityKind::NPC });
    reg.add(e, ecs::NPCTag{});

    combat::Combatant cmb;
    cmb.faction = combat::Faction::NPC;
    cmb.radius  = def.bodyRadius;
    cmb.height  = def.bodyHeight;
    reg.add(e, cmb);
    reg.add(e, combat::StatusEffects{});

    NpcTag tag;
    tag.id = typeId;
    tag.persistKey = persistKey;
    reg.add(e, tag);
    // Устойчивый номер — из того же ключа: житель, ушедший из памяти
    // и вернувшийся, остаётся тем же для всех, кто на него ссылается
    // (квестодатель в журнале заданий, в будущем — команды и снимки).
    if (persistKey != 0)
        reg.setStableId(e, ecs::keyedStableId(content::STABLE_NPC, persistKey));

    // Оружие в руках — настоящее, из общего реестра.
    if (def.weaponId != combat::WEAPON_NONE)
        reg.add(e, combat::EquippedWeapon{ def.weaponId, {} });

    NpcAI ai;
    ai.homePos = spot;
    ai.state   = NpcAI::Idle;
    ai.moveParams.bodyHeight = def.bodyHeight;
    ai.moveParams.allowJump  = true;
    ai.moveParams.allowFall  = true;
    ai.moveParams.allowWater = false;
    reg.add(e, ai);

    return e;
}


// generateVillageNpcs объявлена в заголовке: состав деревни — факт о
// мире, и спрашивают его снаружи. Сам состав — база поселения
// (settlement::baseline): одно правило на спавнер, поселение и
// проверки.
bool generateVillageNpcs(world::ChunkManager& world,
                         i32 sx, i32 sz, u64 worldSeed,
                         std::vector<NpcSpec>& out,
                         std::vector<u64>& keysOut)
{
    out.clear();
    keysOut.clear();
    settlement::Settlement s;
    if (!settlement::baseline(world.generator(), sx, sz, worldSeed, s)) return false;
    for (const settlement::Resident& r : s.residents) {
        out.push_back(NpcSpec{ r.npcType, r.home });
        keysOut.push_back(r.key);
    }
    return true;
}

namespace {

/// Посыльный на дороге.
///
/// Набор составных частей тот же, что у деревенского жителя: иначе он
/// не будет ни рисоваться, ни двигаться, ни получать урон. Отличия
/// ровно два — состояние Travel и цель пути.
ecs::Entity spawnCourier(world::ChunkManager& world, ecs::Registry& reg,
                         const glm::vec3& at, const glm::vec3& target)
{
    const ecs::Entity e = spawnNpc(world, reg, NPC_COURIER, at, /*persistKey=*/0);
    if (!e.valid()) return {};

    // Посыльный не принадлежит деревне: «не появляться снова» к нему
    // не относится — он и так уходит. Отличается от жителя ровно
    // двумя вещами: состоянием Travel и целью пути.
    if (auto* ai = reg.get<NpcAI>(e)) {
        ai->travelTarget = target;
        ai->state        = NpcAI::Travel;
    }
    return e;
}

} // namespace

void NpcSpawner::updateCouriers(world::ChunkManager& world, ecs::Registry& reg,
                                const glm::vec3& playerPos, u64 worldSeed)
{
    // Сколько их уже ходит. Двое — это «дорога живая», а не толпа.
    constexpr u32 MAX_COURIERS = 2;
    u32 alive = 0;
    {
        auto& pool = reg.pool<NpcTag>();
        for (usize i = 0; i < pool.size(); ++i) {
            auto* t = pool.get(pool.entityAt((u32)i));
            if (t && t->id == NPC_COURIER) ++alive;
        }
    }
    if (alive >= MAX_COURIERS) return;

    const i32 sc0x = (i32)std::floor(playerPos.x / (f32)SUPER_BLOCKS);
    const i32 sc0z = (i32)std::floor(playerPos.z / (f32)SUPER_BLOCKS);

    // Те же отрезки, что кладёт applyRoads: от деревни к соседней на
    // восток и на юг. Правило одно, и списка дорог заводить не нужно.
    for (i32 dz = -2; dz <= 2; ++dz)
        for (i32 dx = -2; dx <= 2; ++dx) {
            const world::VillageSite a = world::villageAt(
                sc0x + dx, sc0z + dz, worldSeed, &world.generator());
            if (!a.exists) continue;

            const world::VillageSite ends[2] = {
                world::villageAt(sc0x + dx + 1, sc0z + dz, worldSeed, &world.generator()),
                world::villageAt(sc0x + dx, sc0z + dz + 1, worldSeed, &world.generator()),
            };
            for (const auto& b : ends) {
                if (!b.exists) continue;

                // Ближайшая точка отрезка к игроку: посыльного ставим
                // на дорогу, а не рядом с ней.
                const glm::vec2 A{ (f32)a.center.x, (f32)a.center.z };
                const glm::vec2 B{ (f32)b.center.x, (f32)b.center.z };
                const glm::vec2 P{ playerPos.x, playerPos.z };
                const glm::vec2 v = B - A;
                const f32 len2 = glm::dot(v, v);
                if (len2 < 1.f) continue;
                f32 t = glm::dot(P - A, v) / len2;
                t = std::max(0.f, std::min(1.f, t));
                const glm::vec2 near = A + v * t;
                if (glm::distance(near, P) > 70.f) continue;

                // Ставим впереди по дороге, а не под ноги: посыльный,
                // возникший вплотную, выглядит как подброшенный.
                const glm::vec2 dir = glm::normalize(v);
                const glm::vec2 spotXZ = near + dir * 34.f;

                const i32 bx = (i32)std::floor(spotXZ.x);
                const i32 bz = (i32)std::floor(spotXZ.y);
                if (!world.findChunk(bx >> 5, bz >> 5)) continue;
                const i32 gy = world.generator().surfaceHeight(bx, bz);
                if (world.getVoxel(bx, gy - 1, bz) == world::AIR) continue;

                const glm::vec3 spot{ (f32)bx + 0.5f, (f32)gy, (f32)bz + 0.5f };
                const ecs::Entity e = spawnCourier(world, reg, spot,
                                                   { (f32)b.center.x + 0.5f,
                                                     (f32)b.center.y,
                                                     (f32)b.center.z + 0.5f });
                if (e.valid()) { ++activeCount_; return; }
            }
        }
}

void NpcSpawner::update(world::ChunkManager& world,
                        ecs::Registry& reg,
                        sim::Participants who,
                        u64 worldSeed,
                        f32 dt)
{
    dt = std::clamp(dt, 0.f, 0.25f);
    spawnTimer_ += dt;
    // Поселения — служба реестра: торговля находит по ней склад
    // торговца (trade::marketOf). Снимает её тот, кто уничтожает
    // спавнер.
    reg.setService(&settlements_);
    despawnTimer_ += dt;

    // ---- Кто умер, тот больше не появится ----
    //
    // Проход идёт каждый кадр, без таймера: тело убитого живёт три
    // секунды (npc_ai), и пропустить их можно, только если спавнер
    // перестанут звать. Порядок здесь важен. Умирающего помечаем и
    // оставляем дожить свою анимацию; живого убираем, только если
    // запись поселения УЖЕ говорит, что он мёртв: так бывает, когда
    // она пришла из сохранения или житель умер от голода, пока
    // поселение догоняло своё время.
    {
        std::vector<ecs::Entity> loadedDead;
        auto& pool = reg.pool<NpcAI>();
        for (usize i = 0; i < pool.size(); ++i) {
            ecs::Entity e = pool.entityAt((u32)i);
            auto* ai  = pool.get(e);
            auto* tag = reg.get<NpcTag>(e);
            if (!ai || !tag || tag->persistKey == 0) continue;

            auto* hp = reg.get<Health>(e);
            const bool dying = (ai->state == NpcAI::Dead) ||
                               (hp && hp->current <= 0.f);
            if (dying) {
                // Поселение могло быть забыто загрузкой, пока житель ещё
                // стоял: строим заново, иначе смерть некуда записать.
                if (tag->home)
                    settlements_.at(world.generator(), settlement::settlementX(tag->home),
                                    settlement::settlementZ(tag->home), worldSeed);
                // Кто убил — источник события: из него потом строится
                // история «почему в деревне голод».
                u64 killer = 0;
                if (auto* se = reg.get<combat::StatusEffects>(e); se && se->lastAttacker != 0)
                    if (const Entity k = reg.fromId(se->lastAttacker); k.valid())
                        killer = reg.stableId(k);
                // Что нёс — на землю, настоящими предметами: сделанное
                // уже взято из места и со склада, и пропасть ему некуда.
                if (auto* tf = reg.get<Transform>(e))
                    for (const settlement::Stock& g : settlements_.dropCarried(tag->home, tag->persistKey))
                        for (u32 left = g.count; left > 0;) {
                            items::ItemStack st;
                            st.itemId = g.itemId;
                            st.count  = (u16)std::min<u32>(left, std::max<u16>(1, items::items().maxStack(g.itemId)));
                            left -= st.count;
                            items::spawnPickup(reg, tf->position + glm::vec3(0.f, 0.6f, 0.f), st);
                        }
                settlements_.markDead(tag->home, tag->persistKey, killer);
                continue;
            }
            if (settlements_.isDead(tag->home, tag->persistKey)) loadedDead.push_back(e);
        }
        for (auto e : loadedDead) {
            reg.destroy(e);
            if (activeCount_ > 0) --activeCount_;
        }
    }

    // ---- Спавн ----
    //
    // Деревни вокруг всех участников; в мире — каждый живой житель
    // ровно одной сущностью.
    if (spawnTimer_ >= 0.75f) {
        spawnTimer_ = 0.f;

        // Кто уже в мире — по постоянному ключу, одним проходом.
        std::unordered_set<u64> present;
        {
            auto& tags = reg.pool<NpcTag>();
            for (usize i = 0; i < tags.size(); ++i)
                if (const NpcTag* t = tags.get(tags.entityAt((u32)i)); t && t->persistKey)
                    present.insert(t->persistKey);
        }
        for (const glm::ivec2 cell : sim::cellsAround(who, (f32)SUPER_BLOCKS, 2)) {
            const i32 sx = cell.x;
            const i32 sz = cell.y;

            // Кто живёт в деревне — записи поселения: база и то, что с
            // ней случилось. Вопрос заодно доводит поселение до
            // текущего времени: живут те, что рядом с участниками, в
            // том числе уже заселённые.
            settlement::Settlement* home =
                settlements_.at(world.generator(), sx, sz, worldSeed);
            if (!home) continue;

            // Не заселяем деревню, до которой далеко всем.
            if (home->residents.empty() ||
                sim::nearestParticipantDist2(who, home->residents[0].home) > SPAWN_DIST * SPAWN_DIST)
                continue;

            // Каждый живой житель — ровно одна сущность. Раньше деревню
            // заселяли целиком, если в ней не было ни одного жителя, и
            // тот, кто ушёл из виду отдельно (работник на дальнем месте),
            // не возвращался, пока не уйдёт вся деревня.
            for (const settlement::Resident& r : home->residents) {
                // Убитого не воскрешаем, живого не удваиваем.
                if (!r.alive || present.count(r.key)) continue;
                const NpcSpec s{ r.npcType, r.home };
                const u64 key = r.key;

                const NpcDef& def = npcRegistry().get(s.typeId);
                if (def.maxHealth <= 0.f) continue;

                const ecs::Entity e = spawnNpc(world, reg, s.typeId,
                                               s.pos, key);
                if (!e.valid()) continue;
                present.insert(key);
                if (auto* tag = reg.get<NpcTag>(e)) tag->home = home->id;

                // Торговцу — прилавок. Без него trade::buy и
                // trade::sell всегда отвечали «нет такой позиции»:
                // компонент TradeInventory не добавлялся никому,
                // а значит вся торговля — цены, репутация, экран
                // интерфейса — была недостижима.
                //
                // Прилавок — вид на склад этой деревни (trade.h):
                // своего запаса и кошелька у торговца нет, торгует он
                // предметами и монетами поселения.
                if (def.role == NpcRole::Trader ||
                    def.role == NpcRole::Blacksmith)
                {
                    trade::TradeInventory shop;
                    trade::setupCounter(shop, r.job, home->id);
                    reg.add(e, std::move(shop));
                }

                ++activeCount_;
            }
        }
    }

    // ---- Посыльные ----
    //
    // Раз в четыре секунды, а не каждый кадр: проход перебирает
    // двадцать пять super-chunk'ов и для каждого спрашивает раскладку
    // деревни. Дорога не появляется и не исчезает, спешить некуда.
    courierTimer_ += dt;
    if (courierTimer_ >= 4.0f) {
        courierTimer_ = 0.f;
        for (const sim::ParticipantView& p : who)
            updateCouriers(world, reg, p.position, worldSeed);
    }

    // ---- Деспавн ----
    if (despawnTimer_ >= 2.0f) {
        despawnTimer_ = 0.f;

        std::vector<ecs::Entity> toRemove;
        auto& pool = reg.pool<NpcAI>();
        for (usize i = 0; i < pool.size(); ++i) {
            ecs::Entity e = pool.entityAt((u32)i);
            auto* ai = pool.get(e);
            auto* tf = reg.get<Transform>(e);
            if (!ai || !tf) continue;

            // Уходит тот, кто далеко от всех участников.
            if (sim::nearestParticipantDist2(who, tf->position) > DESPAWN_DIST * DESPAWN_DIST)
                toRemove.push_back(e);
        }
        for (auto e : toRemove) {
            reg.destroy(e);
            if (activeCount_ > 0) --activeCount_;
        }
    }
}

} // namespace npc