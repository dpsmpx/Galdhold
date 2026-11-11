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
#include "../books/book.h"
#include "../world/features.h"
#include "../items/item_def.h"
#include "../items/item_pickup.h"
#include "../world/block_types.h"
#include "../core/log.h"
#include <algorithm>
#include <atomic>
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
    ai.moveParams.bodyRadius = def.bodyRadius;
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

/// Построен ли чанк под точкой. Житель, караванщик и переселенец
/// встают только в построенный: в непостроенном мир читается твёрдым,
/// и тело, поставленное туда, физика выталкивала вверх, пока чанк
/// строился (деревня в 200 блоках при дальности прорисовки меньше).
/// Встанут, когда построят.
bool builtAt(const world::ChunkManager& world, f32 x, f32 z) {
    const i32 bx = (i32)std::floor(x), bz = (i32)std::floor(z);
    const auto chunk = world.findChunk(bx >> 5, bz >> 5);
    return chunk && chunk->generated.load(std::memory_order_acquire);
}

/// Где стоит хозяин общей постройки (3.2.6): в ней, у входа изнутри.
/// Участок — его таверна или мастерская (Resident::house); дома на
/// участке нет (раскладка с рельефом его не построила) — false, и он
/// живёт у своего места, как все. Высота — улицы у двери: settle
/// поднимает до пола постройки.
bool keeperSpot(const world::TerrainGenerator& terrain, const world::VillageSite& site,
                u64 worldSeed, u8 house, glm::vec3& out) {
    world::VillagePlot plots[world::VILLAGE_PLOTS_MAX];
    const u32 n = world::villagePlots(site, terrain, worldSeed, plots);
    if (house >= n || !plots[house].built) return false;
    const world::VillagePlot& p = plots[house];
    // Внутрь — от двери, через дверной проём: перед дверью снаружи
    // (doorX, doorZ), дверь в стене, за ней пол.
    i32 dx = 0, dz = 0;
    switch (p.face) {
        case world::Facing::NegZ: dz = 1;  break;
        case world::Facing::PosZ: dz = -1; break;
        case world::Facing::NegX: dx = 1;  break;
        default:                  dx = -1; break;
    }
    out = { (f32)(p.doorX + 2 * dx) + 0.5f, (f32)p.streetY, (f32)(p.doorZ + 2 * dz) + 0.5f };
    return true;
}

/// Посыльный на дороге.
///
/// Набор составных частей тот же, что у деревенского жителя: иначе он
/// не будет ни рисоваться, ни двигаться, ни получать урон. Отличия
/// ровно два — состояние Travel и цель пути.
/// Караванщик — сущность каравана в пути (шаг 4.5): ключ — ключ
/// каравана, «дом» — поселение-отправитель. Идёт к колодцу получателя
/// темпом записи и, дойдя, ждёт там, пока запись не привезёт груз в
/// полночь (SIM-005: прежде шёл впятеро быстрее записи и ходил между
/// колодцами туда-обратно); груз — в записи каравана, а не на сущности.
ecs::Entity spawnCaravan(world::ChunkManager& world, ecs::Registry& reg,
                         const glm::vec3& at, const settlement::CaravanView& c)
{
    const ecs::Entity e = spawnNpc(world, reg, NPC_COURIER, at, c.key);
    if (!e.valid()) return {};
    if (auto* tag = reg.get<NpcTag>(e)) tag->home = c.from;
    if (auto* ai = reg.get<NpcAI>(e)) {
        ai->travelTarget = c.b;
        ai->homePos      = c.b;
        ai->travelSpeed  = settlement::travelPace(c.path, c.progress, c.pace, at);
        ai->roadNext     = settlement::roadBends(c.path, c.progress, ai->road);
        ai->state        = NpcAI::Travel;
    }
    return e;
}

/// Переселенец на дороге (шаг 4.7): житель с прежним ключом и обликом,
/// «дом» — поселение, откуда ушёл, пока он в пути. Идёт к колодцу
/// соседа; цель и дом у него одно место — дошёл, ждёт там.
ecs::Entity spawnMigrant(world::ChunkManager& world, ecs::Registry& reg,
                         const glm::vec3& at, const settlement::MigrantView& m)
{
    if (npcRegistry().get(m.npcType).maxHealth <= 0.f) return {};
    const ecs::Entity e = spawnNpc(world, reg, m.npcType, at, m.key);
    if (!e.valid()) return {};
    if (auto* tag = reg.get<NpcTag>(e)) tag->home = m.from;
    if (auto* ai = reg.get<NpcAI>(e)) {
        ai->travelTarget = m.b;
        ai->homePos      = m.b;
        ai->travelSpeed  = settlement::travelPace(m.path, m.progress, m.pace, at);
        ai->roadNext     = settlement::roadBends(m.path, m.progress, ai->road);
        ai->state        = NpcAI::Travel;
    }
    return e;
}

} // namespace

void NpcSpawner::prefetchAround(const world::ChunkManager& world, sim::Participants who,
                                u64 worldSeed) {
    settlements_.prefetch(world.generator(),
                          sim::cellsAround(who, (f32)SUPER_BLOCKS, ASK_RING + 1), worldSeed);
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
    // Жители рвут настоящие растения у колодца (3.4.14, шаг 8): мир и
    // его правки — до того, как поселения проживут прошедшие сутки.
    gather_.attach(&world, worldDelta_);
    gather_.update();
    settlements_.setGatherWorld(worldDelta_ ? &gather_ : nullptr);
    // Начатые догоны регионов — частями, в пределе на такт (SIM-001):
    // старый регион проживает сутки отсутствия не в одном такте.
    settlements_.catchUp(CATCH_UP_DAYS);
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
    // Темп путников — по их отставанию от записи, раз в PACE_EVERY.
    paceTimer_ += dt;
    const bool repace = paceTimer_ >= PACE_EVERY;
    if (repace) paceTimer_ = 0.f;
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
            if (dying && tag->id == NPC_COURIER) {
                // Караванщика убил участник — караван пропал: груз на
                // землю настоящими предметами, в записи его больше нет.
                // Убила тварь или мир — гибель видна, а исход каравана
                // пишет угроза дороге суток (settlement::roadToll,
                // SIM-004): груз не падает, запись идёт дальше, и до
                // конца пути караванщика в мир не ставят.
                u64 killer = 0;
                bool byParticipant = false;
                if (auto* se = reg.get<combat::StatusEffects>(e); se && se->lastAttacker != 0)
                    if (const Entity k = reg.fromId(se->lastAttacker); k.valid()) {
                        killer = reg.stableId(k);
                        byParticipant = reg.has<ecs::PlayerTag>(k);
                    }
                if (!byParticipant) {
                    fallenOnRoad_.insert(tag->persistKey);
                    continue;
                }
                if (auto* tf = reg.get<Transform>(e))
                    for (const settlement::Stock& g : settlements_.robCaravan(tag->home, tag->persistKey, killer))
                        for (u32 left = g.count; left > 0;) {
                            items::ItemStack st;
                            st.itemId = g.itemId;
                            st.count  = (u16)std::min<u32>(left, std::max<u16>(1, items::items().maxStack(g.itemId)));
                            left -= st.count;
                            items::spawnPickup(reg, tf->position + glm::vec3(0.f, 0.6f, 0.f), st);
                        }
                continue;
            }
            // Караван пришёл (или отнят): караванщику больше незачем идти.
            if (tag->id == NPC_COURIER) {
                if (!settlements_.caravanOnRoad(tag->home, tag->persistKey)) {
                    loadedDead.push_back(e);
                    continue;
                }
                // Темп — по отставанию от записи (SIM-005): постоял,
                // обходил воду, говорил с игроком — догоняет.
                settlement::CaravanView c;
                if (repace && ai->state == NpcAI::Travel && settlements_.caravan(tag->home, tag->persistKey, c))
                    if (const auto* tf = reg.get<Transform>(e))
                        ai->travelSpeed = settlement::travelPace(c.path, c.progress, c.pace, tf->position);
                continue;
            }
            if (dying) {
                // Поселение могло быть забыто загрузкой, пока житель ещё
                // стоял: строим заново, иначе смерть некуда записать.
                if (hasHome(*tag))
                    settlements_.at(world.generator(), settlement::settlementX(tag->home),
                                    settlement::settlementZ(tag->home), worldSeed);
                // Кто убил — источник события: из него потом строится
                // история «почему в деревне голод».
                u64 killer = 0;
                bool byParticipant = false;
                if (auto* se = reg.get<combat::StatusEffects>(e); se && se->lastAttacker != 0)
                    if (const Entity k = reg.fromId(se->lastAttacker); k.valid()) {
                        killer = reg.stableId(k);
                        byParticipant = reg.has<ecs::PlayerTag>(k);
                    }
                // Путника на дороге убила тварь или мир — как у каравана:
                // гибель видна, исход пишет угроза дороге суток (SIM-004).
                if (!byParticipant && settlements_.migrantOnRoad(tag->home, tag->persistKey)) {
                    fallenOnRoad_.insert(tag->persistKey);
                    continue;
                }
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
            // Ушёл к соседу (шаг 4.7). В пути — идёт к его колодцу:
            // житель, стоявший в мире, когда полночь увела его, просто
            // поворачивает к дороге. Уже там, в жителях соседа, — уходит
            // из мира: соседнее поселение вселит его у себя.
            if (settlements_.migrantOnRoad(tag->home, tag->persistKey)) {
                settlement::MigrantView m;
                if (ai->state != NpcAI::Travel &&
                    settlements_.migrant(tag->home, tag->persistKey, m)) {
                    ai->travelTarget = m.b;
                    ai->homePos      = m.b;
                    // Он ещё в деревне — до дороги и вся дорога для него
                    // впереди, а запись уже прошла долю progress:
                    // догоняет её к полуночи прихода (SIM-005).
                    if (const auto* tf = reg.get<Transform>(e))
                        ai->travelSpeed = settlement::travelPace(m.path, m.progress, m.pace, tf->position);
                    ai->roadNext     = settlement::roadBends(m.path, 0.f, ai->road);
                    ai->state        = NpcAI::Travel;
                    ai->stateTime    = 0.f;
                    ai->path.clear();
                    ai->pathIndex = 0;
                } else if (repace && ai->state == NpcAI::Travel &&
                           settlements_.migrant(tag->home, tag->persistKey, m)) {
                    if (const auto* tf = reg.get<Transform>(e))
                        ai->travelSpeed = settlement::travelPace(m.path, m.progress, m.pace, tf->position);
                }
                continue;
            }
            if (settlements_.movedAway(tag->home, tag->persistKey) ||
                settlements_.isDead(tag->home, tag->persistKey)) {
                loadedDead.push_back(e);
                continue;
            }
            // Принял дело погибшего (SETL-004): в мире он ещё прежним
            // видом — уходит, и спавн тут же вселяет его новым (облик,
            // разговор, прилавок).
            if (const settlement::Settlement* s = std::as_const(settlements_).find(tag->home))
                if (const settlement::Resident* r = s->resident(tag->persistKey);
                    r && r->alive && r->npcType != tag->id)
                    loadedDead.push_back(e);
        }
        for (auto e : loadedDead) {
            forgetOffers(reg, e);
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
        // Регионы на кольцо дальше заготавливаются заранее в рабочих
        // потоках (Settlements::prefetch): постройка региона на главном
        // потоке шла рывком кадра при входе в новые места (SIM-001).
        prefetchAround(world, who, worldSeed);
        for (const glm::ivec2 cell : sim::cellsAround(who, (f32)SUPER_BLOCKS, ASK_RING)) {
            const i32 sx = cell.x;
            const i32 sz = cell.y;

            // Кто живёт в деревне — записи поселения: база и то, что с
            // ней случилось. Вопрос заодно доводит поселение до
            // текущего времени: живут те, что рядом с участниками, в
            // том числе уже заселённые. Догон — частями (ask, SIM-001):
            // пока регион не догнал время, его деревню не заселяют.
            settlement::Settlement* home =
                settlements_.ask(world.generator(), sx, sz, worldSeed);
            if (!home) continue;

            // Не заселяем деревню, до которой далеко всем.
            if (home->residents.empty() ||
                sim::nearestParticipantDist2(who, home->residents[0].home) > spawnDist() * spawnDist())
                continue;

            // Каждый живой житель — ровно одна сущность. Раньше деревню
            // заселяли целиком, если в ней не было ни одного жителя, и
            // тот, кто ушёл из виду отдельно (работник на дальнем месте),
            // не возвращался, пока не уйдёт вся деревня.
            for (const settlement::Resident& r : home->residents) {
                // Убитого не воскрешаем, живого не удваиваем.
                if (!r.alive || present.count(r.key)) continue;
                // Хозяин общей постройки — у себя: в таверне или
                // мастерской, у входа изнутри (3.2.6). Там же он работает
                // и спит (NpcAI::homePos).
                glm::vec3 at = r.home;
                if ((r.job == settlement::Profession::Innkeeper ||
                     r.job == settlement::Profession::Master) &&
                    r.house != settlement::NO_HOUSE)
                    keeperSpot(world.generator(), home->site, worldSeed, r.house, at);
                if (!builtAt(world, at.x, at.z)) continue;
                const NpcSpec s{ r.npcType, at };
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
                // Знахарю тоже: он скупает и продаёт собранное — цветы,
                // повязки (ROADMAP 3.4.14). Старосте — прилавок с одной
                // книгой рецептов: её продают старосты всех деревень и
                // только они (решение автора 16 октября 2026; прежде —
                // торговец первой деревни). Склада у книги нет.
                const bool elder = r.job == settlement::Profession::Elder;
                if (def.role == NpcRole::Trader ||
                    def.role == NpcRole::Blacksmith ||
                    def.role == NpcRole::Healer || elder)
                {
                    trade::TradeInventory shop;
                    trade::setupCounter(shop, r.job, home->id);
                    if (elder)
                        trade::offerBook(shop, books::bookRegistry().get(books::BOOK_RECIPES).item);
                    reg.add(e, std::move(shop));
                }

                ++activeCount_;
            }
        }

        // Регионы, к которым далеко всем, — из памяти. Кольцо на ячейку
        // шире того, в котором поселения спрашивают: участник на
        // границе не строит и не забывает регион через раз. Без
        // участников не забываем ничего — спрашивать некому.
        if (!who.empty())
            settlements_.forgetExcept(sim::cellsAround(who, (f32)SUPER_BLOCKS, FORGET_RING));
    }

    // ---- Караваны на дорогах ----
    //
    // Караван в пути — запись поселения (settlement::Caravan); рядом с
    // участником он выходит в мир караванщиком на своей дороге, там,
    // докуда дошёл по часам мира. Раз в четыре секунды: караваны идут
    // сутками, спешить некуда.
    caravanTimer_ += dt;
    if (caravanTimer_ >= 4.0f) {
        caravanTimer_ = 0.f;
        std::unordered_set<u64> present;
        {
            auto& tags = reg.pool<NpcTag>();
            for (usize i = 0; i < tags.size(); ++i)
                if (const NpcTag* t = tags.get(tags.entityAt((u32)i)); t && t->persistKey)
                    present.insert(t->persistKey);
        }
        static thread_local std::vector<settlement::CaravanView> roads;
        roads.clear();
        settlements_.caravans(roads);
        static thread_local std::vector<settlement::MigrantView> walkers;
        walkers.clear();
        settlements_.migrants(walkers);
        // Павшие на глазах от тварей (SIM-004) — пока их путь в записи
        // идёт, в мир не возвращаются; путь кончился — ключ забыт.
        if (!fallenOnRoad_.empty()) {
            std::unordered_set<u64> still;
            for (const settlement::CaravanView& c : roads) if (fallenOnRoad_.count(c.key)) still.insert(c.key);
            for (const settlement::MigrantView& m : walkers) if (fallenOnRoad_.count(m.key)) still.insert(m.key);
            fallenOnRoad_.swap(still);
        }
        for (const settlement::CaravanView& c : roads) {
            if (present.count(c.key) || fallenOnRoad_.count(c.key)) continue;
            const glm::vec3 p = c.position();
            if (sim::nearestParticipantDist2(who, p) > spawnDist() * spawnDist()) continue;
            const i32 bx = (i32)std::floor(p.x), bz = (i32)std::floor(p.z);
            if (!builtAt(world, p.x, p.z)) continue;
            // Земля — настоящая, по вокселям: сверху вниз от рельефа или
            // места над водой (standHeight), что выше, — мост над рекой
            // выше воды, береговой вал выше рельефа, долина ниже.
            i32 gy = std::max(world.generator().reliefHeight(bx, bz), world.generator().standHeight(bx, bz));
            for (i32 k = 0; k < 16 && gy > 1 && world.getVoxel(bx, gy - 1, bz) == world::AIR; ++k) --gy;
            if (world.getVoxel(bx, gy - 1, bz) == world::AIR) continue;
            if (spawnCaravan(world, reg, { (f32)bx + 0.5f, (f32)gy, (f32)bz + 0.5f }, c).valid())
                ++activeCount_;
        }

        // Переселенцы в пути (шаг 4.7) — так же, своим обликом.
        for (const settlement::MigrantView& m : walkers) {
            if (present.count(m.key) || fallenOnRoad_.count(m.key)) continue;
            const glm::vec3 p = m.position();
            if (sim::nearestParticipantDist2(who, p) > spawnDist() * spawnDist()) continue;
            const i32 bx = (i32)std::floor(p.x), bz = (i32)std::floor(p.z);
            if (!builtAt(world, p.x, p.z)) continue;
            i32 gy = std::max(world.generator().reliefHeight(bx, bz), world.generator().standHeight(bx, bz));
            for (i32 k = 0; k < 16 && gy > 1 && world.getVoxel(bx, gy - 1, bz) == world::AIR; ++k) --gy;
            if (world.getVoxel(bx, gy - 1, bz) == world::AIR) continue;
            if (spawnMigrant(world, reg, { (f32)bx + 0.5f, (f32)gy, (f32)bz + 0.5f }, m).valid())
                ++activeCount_;
        }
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
            if (sim::nearestParticipantDist2(who, tf->position) > despawnDist() * despawnDist())
                toRemove.push_back(e);
        }
        for (auto e : toRemove) {
            forgetOffers(reg, e);
            reg.destroy(e);
            if (activeCount_ > 0) --activeCount_;
        }
    }
}

} // namespace npc
