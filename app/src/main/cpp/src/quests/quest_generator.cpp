/**
 * @file quest_generator.cpp
 * @brief Квесты: шаблоны, процедурная генерация, журнал заданий.
 */
#include "quest_generator.h"
#include "quest.h"
#include "../world/block_types.h"
#include "../ecs/components.h"
#include "../progression/progression.h"
#include "../progression/resource_regen.h"
#include "../progression/abilities.h"
#include "../items/currency.h"
#include "../items/item_def.h"
#include "../items/inventory.h"
#include "../items/item_pickup.h"
#include "../world/biome.h"
#include "../world/flora.h"
#include "../items/gathering.h"
#include "../world/terrain.h"
#include "../map/known_map.h"
#include "../mobs/spawner.h"
#include "../settlement/settlement.h"
#include "../settlement/profession.h"
#include "../settlement/situation.h"
#include "../world/features.h"
#include "../content/random_streams.h"
#include "../sim/keyed_random.h"
#include "story.h"
#include "../core/log.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace quests {

namespace {

// Случайность поручения — по ключу (sim/keyed_random.h; ROADMAP 3.2.1,
// шаг 9), а не общим генератором: ключ поручения — от зерна мира,
// раздатчика и уровня (questKey), и каждое решение — своим номером
// `what` от него. Прежде здесь стоял свой xorshift, засеянный тем же
// числом, — результат был тот же при том же порядке вызовов, а теперь
// он от порядка не зависит вовсе.
u64 decide(u64 key, u64 what) { return sim::subKey(key, what); }

/// Ключ поручения: мир, раздатчик и уровень (QuestGenOptions::seed).
u64 questKey(const world::ChunkManager& world, const QuestGenOptions& o, u64 when = 0) {
    return sim::randomKey(world.seed(), content::RAND_QUEST_GEN, o.seed, when);
}

} // namespace

QuestDifficulty pickDifficulty(u32 playerLevel, u64 seed) {
    // Уровень 1-3  → Trivial / Easy
    // Уровень 4-8  → Easy / Normal
    // Уровень 9-20 → Normal / Hard
    // Уровень 21+  → Hard / Epic
    const u32 roll = sim::belowOf(decide(seed, 0xD1FF1C), 100);

    if (playerLevel <= 3) {
        return (roll < 60) ? QuestDifficulty::Trivial : QuestDifficulty::Easy;
    }
    if (playerLevel <= 8) {
        if (roll < 30) return QuestDifficulty::Trivial;
        if (roll < 80) return QuestDifficulty::Easy;
        return QuestDifficulty::Normal;
    }
    if (playerLevel <= 20) {
        if (roll < 20) return QuestDifficulty::Easy;
        if (roll < 65) return QuestDifficulty::Normal;
        if (roll < 90) return QuestDifficulty::Hard;
        return QuestDifficulty::Epic;
    }
    // 21+
    if (roll < 10) return QuestDifficulty::Normal;
    if (roll < 55) return QuestDifficulty::Hard;
    return QuestDifficulty::Epic;
}

QuestType pickType(const QuestGenOptions& o, u64 seed) {
    // Собираем список допустимых типов и выбираем взвешенно.
    struct Opt { QuestType t; u32 weight; };
    // Размер — по числу типов, а не число вручную: с добавлением
    // шестого типа список из пяти переполнялся бы молча, затирая
    // стек, и заметили бы это далеко от места.
    Opt list[(u8)QuestType::Count];
    u32 n = 0;

    // Kill — самый частый в деревнях (стражники)
    if (o.allowKill)    list[n++] = { QuestType::Kill,    5 };

    // Collect — очень частый у торговцев
    if (o.allowCollect) list[n++] = { QuestType::Collect, 4 };

    // Explore — средний
    if (o.allowExplore) list[n++] = { QuestType::Explore, 2 };
    // Вес три: подсказка к кладу должна попадаться, а не быть
    // редкостью, о которой игрок не узнает.
    if (o.allowTreasure) list[n++] = { QuestType::Treasure, 3 };

    if (o.allowDefend)  list[n++] = { QuestType::Defend,  1 };
    if (o.allowDeliver) list[n++] = { QuestType::Deliver, 1 };

    if (n == 0) return QuestType::Collect;

    u32 total = 0;
    for (u32 i = 0; i < n; ++i) total += list[i].weight;

    const u32 roll = sim::belowOf(decide(seed, 0xABCDEF), total);

    u32 acc = 0;
    for (u32 i = 0; i < n; ++i) {
        acc += list[i].weight;
        if (roll < acc) return list[i].t;
    }
    return list[0].t;
}

u16 pickMobId(world::ChunkManager& world,
              const glm::ivec3& giverPos,
              const QuestGenOptions& options, u64 seed)
{
    using namespace mobs;

    // Биом вокруг NPC
    world::BiomeId biome = world.generator().biomeAt(giverPos.x, giverPos.z);

    // Допустимые мобы по биому
    u16 pool[6] = {};
    u32 n = 0;

    auto addPool = [&](u16 id) {
        for (u32 i = 0; i < n; ++i) if (pool[i] == id) return;
        if (n < 6) pool[n++] = id;
    };

    switch (biome) {
        case world::Ocean:
            return MOB_NONE;
        case world::Beach:
            addPool(MOB_CHICKEN);
            addPool(MOB_SHEEP);
            break;
        case world::Plains:
            addPool(MOB_SHEEP);
            addPool(MOB_COW);
            addPool(MOB_WOLF);
            addPool(MOB_GOBLIN);
            break;
        case world::Forest:
            addPool(MOB_WOLF);
            addPool(MOB_GOBLIN);
            addPool(MOB_SKELETON);
            break;
        case world::Taiga:
            addPool(MOB_WOLF);
            addPool(MOB_SKELETON);
            break;
        case world::Desert:
            addPool(MOB_SKELETON);
            addPool(MOB_CHICKEN);
            break;
        case world::Savanna:
            addPool(MOB_GOBLIN);
            addPool(MOB_COW);
            break;
        case world::Tundra:
            addPool(MOB_SHEEP);
            addPool(MOB_WOLF);
            break;
        case world::Mountains:
            addPool(MOB_GOBLIN);
            break;
        case world::Swamp:
            addPool(MOB_SLIME);
            addPool(MOB_WOLF);
            addPool(MOB_WITCH);
            break;
        case world::Volcanic:
            addPool(MOB_SLIME);
            break;
        case world::Blight:
            addPool(MOB_SKELETON);
            addPool(MOB_GOBLIN);
            break;
        default:
            return MOB_SHEEP;
    }

    if (n == 0) return MOB_SHEEP;

    return pool[sim::belowOf(decide(seed, 0xBEEF), n)];
}

u16 pickBlockId(world::ChunkManager& world,
                const glm::ivec3& giverPos, u64 seed)
{
    using namespace world;

    BiomeId biome = world.generator().biomeAt(giverPos.x, giverPos.z);

    // Набор «доступных для сбора» блоков — те, что видны рядом.
    u16 pool[6] = {};
    u32 n = 0;
    auto addPool = [&](u16 id) {
        for (u32 i = 0; i < n; ++i) if (pool[i] == id) return;
        if (n < 6) pool[n++] = id;
    };

    // Что лежит на поверхности — по биому; руда — та, что здесь правда
    // лежит в жилах (world::oreCommonIn — та же таблица, что у
    // генератора; аудит связности, §3.1): золото просят в горах,
    // пустыне и у вулкана, железо — где его жилы.
    switch (biome) {
        case world::Ocean:
        case world::Beach:
            addPool(SAND);
            addPool(STONE);
            break;
        case world::Plains:
        case world::Forest:
        case world::Savanna:
            addPool(WOOD);
            addPool(DIRT);
            addPool(STONE);
            break;
        case world::Taiga:
        case world::Tundra:
            addPool(SNOW);
            addPool(WOOD);
            addPool(STONE);
            break;
        case world::Desert:
            addPool(SAND);
            addPool(STONE);
            break;
        case world::Mountains:
        case world::Volcanic:
            addPool(STONE);
            break;
        case world::Swamp:
        case world::Blight:
            addPool(WOOD);
            addPool(DIRT);
            break;
        default:
            addPool(STONE);
    }
    for (const u16 ore : { IRON_ORE, GOLD_ORE })
        if (world::oreCommonIn(biome, ore)) addPool(ore);

    if (n == 0) return STONE;

    return pool[sim::belowOf(decide(seed, 0xC0DE), n)];
}

u16 pickGatherItem(world::ChunkManager& world, const glm::ivec3& giverPos, u64 seed) {
    const world::BiomeId biome = world.generator().biomeAt(giverPos.x, giverPos.z);
    const world::FloraProfile& p = world::floraProfile(biome);
    u16 pool[6] = {};
    u32 n = 0;
    world::Berry berry = world::Berry::Red;
    if (world::berryOfBiome(biome, berry)) pool[n++] = items::berryItem(berry);
    // Цветы — где их поляны, а не редкие вкрапления.
    if (p.flowers >= 0.05f) {
        pool[n++] = items::ITEM_FLOWER_RED;
        pool[n++] = items::ITEM_FLOWER_YELLOW;
        pool[n++] = items::ITEM_FLOWER_WHITE;
    }
    if (p.grass >= 0.1f) pool[n++] = items::ITEM_FIBER;
    if (n == 0) return items::ITEM_NONE;
    return pool[sim::belowOf(decide(seed, 0x6A7E5ull), n)];
}

glm::ivec3 pickExploreLocation(world::ChunkManager& world,
                               const glm::ivec3& giverPos,
                               QuestDifficulty diff, u64 seed)
{
    // Радиус поиска зависит от сложности
    i32 minR = 40, maxR = 80;
    switch (diff) {
        case QuestDifficulty::Trivial: minR = 30; maxR = 60;  break;
        case QuestDifficulty::Easy:    minR = 60; maxR = 120; break;
        case QuestDifficulty::Normal:  minR = 100; maxR = 200; break;
        case QuestDifficulty::Hard:    minR = 180; maxR = 340; break;
        case QuestDifficulty::Epic:    minR = 300; maxR = 600; break;
        default: break;
    }

    // Угол
    f32 angle = sim::unitOf(decide(seed, 0xE7F10DE)) * 6.2831853f;
    i32 r = sim::betweenOf(decide(seed, 0xE7F10DF), minR, maxR);

    i32 dx = (i32)(std::cos(angle) * (f32)r);
    i32 dz = (i32)(std::sin(angle) * (f32)r);

    i32 tx = giverPos.x + dx;
    i32 tz = giverPos.z + dz;

    // Земля после рек: цель у реки — на дне долины, а не над ней.
    i32 ty = world.generator().groundHeight(tx, tz);

    return glm::ivec3{ tx, ty, tz };
}

namespace {

/// Разведка к месту закрыта, когда подошёл к нему на столько, блоков:
/// внутрь башни или руины заходить не нужно — место увидел. Деревню
/// видел, когда вошёл в неё, а не дошёл до колодца.
constexpr i32 EXPLORE_PLACE_RADIUS   = 16;
constexpr i32 EXPLORE_VILLAGE_RADIUS = 32;

/// Куда зовут на разведку — виды из решения автора: башня, руина,
/// логово, вход подземелья, соседняя деревня. Замка и дерева-подземелья
/// нет: «сходи и посмотри» не зовёт к стенам замка новичка.
constexpr u32 EXPLORE_KINDS =
    map::placeBit(map::PlaceKind::Watchtower) | map::placeBit(map::PlaceKind::Ruin) |
    map::placeBit(map::PlaceKind::Lair) | map::placeBit(map::PlaceKind::Dungeon) |
    map::placeBit(map::PlaceKind::Village);

/// Разведка — к настоящему месту (решение автора 21 октября 2026):
/// ближайшему из EXPLORE_KINDS (map::placesIn), которого участник не
/// знает, — на расстоянии по сложности, блоков. Случайная точка в кольце
/// держалась только на координатах, а их задание больше не называет.
/// false — подходящего места нет, и разведки житель не даёт.
bool pickExplorePlace(world::ChunkManager& world, const glm::ivec3& giverPos,
                      QuestDifficulty diff, const map::KnownMap* known, glm::ivec3& out,
                      i32& radius)
{
    i32 minR = map::DISCOVER_RADIUS, maxR = 200;
    switch (diff) {
        case QuestDifficulty::Trivial: minR = map::DISCOVER_RADIUS; maxR = 200; break;
        case QuestDifficulty::Easy:    minR = map::DISCOVER_RADIUS; maxR = 300; break;
        case QuestDifficulty::Normal:  minR = 150; maxR = 450; break;
        case QuestDifficulty::Hard:    minR = 300; maxR = 640; break;
        case QuestDifficulty::Epic:    minR = 450; maxR = 900; break;
        default: break;
    }
    map::Place p{};
    if (!map::nearestUntold(known, world.seed(), world.generator(), giverPos, p, minR, maxR,
                            EXPLORE_KINDS))
        return false;
    out = p.at;
    radius = p.kind == map::PlaceKind::Village ? EXPLORE_VILLAGE_RADIUS : EXPLORE_PLACE_RADIUS;
    return true;
}

} // namespace

bool pickDelivery(const settlement::Settlement& v, u64 giverKey, u64 seed, Errand& out) {
    // Соседу без ремесла со склада — еда, которой на складе больше всего.
    u16 food = items::ITEM_NONE;
    u32 foodHave = 0;
    for (const settlement::Stock& s : v.stock)
        if (items::items().isFood(s.itemId) && s.count > foodHave) { food = s.itemId; foodHave = s.count; }
    constexpr u32 FOOD_COUNT = 2;
    std::vector<Errand> cand;
    for (const settlement::Resident& r : v.residents) {
        if (!r.alive || r.key == giverKey) continue;
        Errand e;
        e.partnerKey = r.key;
        e.partnerJob = (u8)r.job;
        e.at = glm::ivec3(glm::floor(r.home));
        for (const settlement::Stock& in : settlement::professions().get(r.job).inputs) {
            const u32 n = std::clamp<u32>(in.count, 1u, 8u);
            if (in.itemId != items::ITEM_NONE && v.stockOf(in.itemId) >= n) {
                e.itemId = in.itemId;
                e.count  = n;
                break;
            }
        }
        if (e.itemId == items::ITEM_NONE && food != items::ITEM_NONE && foodHave >= FOOD_COUNT) {
            e.itemId = food;
            e.count  = FOOD_COUNT;
        }
        if (e.itemId != items::ITEM_NONE) cand.push_back(e);
    }
    if (cand.empty()) return false;
    out = cand[sim::belowOf(decide(seed, 0xDE11Eull), (u32)cand.size())];
    return true;
}

bool pickGuardedWorker(const settlement::Settlement& v, u64 giverKey, u64 seed, Errand& out) {
    std::vector<Errand> cand;
    for (const settlement::Resident& r : v.residents) {
        if (!r.alive || r.key == giverKey) continue;
        const settlement::ProfessionDef& d = settlement::professions().get(r.job);
        if (d.site == settlement::SiteKind::None || d.outputs.empty()) continue;
        const settlement::Site* site = v.siteOf(d.site);
        if (!site) continue;
        Errand e;
        e.partnerKey = r.key;
        e.partnerJob = (u8)r.job;
        e.at = glm::ivec3(glm::floor(site->at));
        cand.push_back(e);
    }
    if (cand.empty()) return false;
    out = cand[sim::belowOf(decide(seed, 0xDEFE4Dull), (u32)cand.size())];
    return true;
}

u16 pickDefendMob(world::ChunkManager& world, const glm::ivec3& at, u64 seed) {
    const auto& gen = world.generator();
    const i32 scx = (i32)std::floor((f32)at.x / (f32)world::SUPER_CHUNK_BLOCKS);
    const i32 scz = (i32)std::floor((f32)at.z / (f32)world::SUPER_CHUNK_BLOCKS);
    i64 best = 640LL * 640LL;
    world::LairKind kind = world::LairKind::None;
    for (i32 dz = -2; dz <= 2; ++dz)
        for (i32 dx = -2; dx <= 2; ++dx) {
            const world::LairSite l = world::lairAt(scx + dx, scz + dz, world.seed(), &gen);
            if (!l.exists) continue;
            const i64 ex = l.center.x - at.x, ez = l.center.z - at.z;
            const i64 d2 = ex * ex + ez * ez;
            if (d2 < best) { best = d2; kind = l.kind; }
        }
    if (kind != world::LairKind::None) {
        const u16 id = mobs::Spawner::lairMobId(kind);
        if (id != mobs::MOB_NONE) return id;
    }
    return mobs::mobIdForBiome(gen.biomeAt(at.x, at.z), true,
                               (u32)(decide(seed, 0x9ACCull) >> 32));
}

void finalizeQuest(Quest& q,
                   const QuestGenOptions& options,
                   world::ChunkManager& world)
{
    const auto& tmplDef = questTemplates().get(q.tmpl.type, q.tmpl.difficulty);
    const u64 key = questKey(world, options);

    // --- Количество ---
    i32 count = sim::betweenOf(decide(key, 0x0F1A1), tmplDef.minCount, tmplDef.maxCount);
    q.tmpl.requiredCount = count;

    // --- Время ---
    // Срока нет ни у одного (решение автора 18 октября 2026): срок
    // нигде не был виден и проваливал задание сразу после взятия. У
    // «защити» count — сколько держаться, когда стая уже вышла
    // (Quest::defendTimer), а не срок от взятия: до места ещё дойти.

    // --- Награды ---
    u32 diffVal = questDifficultyValue(q.tmpl.difficulty);
    u64 xp   = tmplDef.baseXP   * diffVal / 3;
    u32 gold = tmplDef.baseGold * diffVal / 3;

    // Бонус за репутацию с фракцией
    auto mods = factions::modifiersFor(options.repTier);
    xp   = (u64)((f32)xp   * mods.rewardMult);
    gold = (u32)((f32)gold * mods.rewardMult);

    q.rewards.xp              = xp;
    q.rewards.gold            = gold;
    // Репутация — у фракции раздатчика (SETL-001): задания торговца
    // поднимают «Торговцев», лекаря — «Магов». Искупление прощает одно
    // убийство.
    q.rewards.reputationDelta = options.redemption
        ? std::max<i32>(tmplDef.baseRep, factions::REP_REDEMPTION)
        : tmplDef.baseRep;
    q.rewards.reputationFaction = options.faction;

    // Предметы как награда — Phase 12 (инвентарь). Пока — блок.
    if (q.tmpl.difficulty >= QuestDifficulty::Hard) {
        q.rewards.itemBlockId = world::IRON_ORE;
        q.rewards.itemCount   = 1 + (u8)sim::belowOf(decide(key, 0x0F1A2), 3);
    }
}

namespace {

/// Причина уже в работе — поручение о ней предложено, взято или
/// выполнено и ждёт сдачи: одна причина — одно поручение (ROADMAP
/// 3.2.1, шаг 9). Отвеченное отсеивает выбор причины.
bool causeTaken(ecs::Registry& reg, const settlement::Settlement& v, QuestCause c, u64 key) {
    auto& pool = reg.pool<Quest>();
    for (usize i = 0; i < pool.size(); ++i) {
        const Quest* q = pool.get(pool.entityAt((u32)i));
        if (q && !q->isDone() && q->villageId == v.id && q->cause == c && q->causeKey == key)
            return true;
    }
    return false;
}

/// Свежее событие беды `type`, на которое не ответили и о котором нет
/// поручения; nullptr — такого нет. Свежее — то, что считает угрозой
/// situationOf: не старше SITUATION_RECENT_DAYS и не до освобождения.
/// Беда, которую устроил сам участник `owner` (источник события — он),
/// ему же поручением не становится: убийцу жителя не просят защитить
/// работника, грабителя каравана — очистить дорогу (аудит
/// AA-готовности, INTEG-011). Угрозой она остаётся.
const settlement::Event* openTrouble(ecs::Registry& reg, const settlement::Settlement& v,
                                     settlement::EventType type, QuestCause c, u64 owner) {
    const u64 today = settlement::dayOf(v.simulatedTo);
    const u64 since = today > settlement::SITUATION_RECENT_DAYS
                    ? today - settlement::SITUATION_RECENT_DAYS : 0;
    const settlement::Event* best = nullptr;
    for (const settlement::Event& e : v.journal) {
        if (e.type != type || e.day < since || (v.freed != 0 && e.day < v.freed)) continue;
        if (owner != 0 && e.source == owner) continue;
        if (settlement::answered(v, e.id) || causeTaken(reg, v, c, e.id)) continue;
        // Свежее; при равных сутках — больший номер: ответ один при любом
        // порядке журнала.
        if (!best || e.day > best->day || (e.day == best->day && e.id > best->id)) best = &e;
    }
    return best;
}

/// Сколько тварей перебить по беде — как в главе «нужда» (story.toml).
i32 troubleCount(const StoryChapter* need) {
    return need && need->needBeasts > 0 ? need->needBeasts : 4;
}

/// Поручение об угрозе деревни (situationOf): насилие — «защити»
/// работника, дороги — перебить тварей у середины дороги к соседу,
/// звери — тех, кто водится в логове по соседству.
bool threatErrand(ecs::Registry& reg, world::ChunkManager& world, const QuestGenOptions& o,
                  const settlement::Situation& sit, u64 key, Quest& q) {
    const settlement::Settlement& v = *o.village;
    const StoryChapter* need = storyNeedChapter();
    const auto& gen = world.generator();
    // Вид поручения — из тех, что раздатчику разрешены (QuestGenOptions):
    // кто не даёт «перебей», тот не зовёт ни на зверей, ни на дорогу.
    switch (sit.threat) {
        case settlement::Threat::Violence: {
            if (!o.allowDefend) return false;
            const settlement::Event* ev =
                openTrouble(reg, v, settlement::EventType::ResidentKilled, QuestCause::Violence, o.ownerId);
            Errand e;
            if (!ev || !pickGuardedWorker(v, o.giverKey, decide(key, 0xCA1), e)) return false;
            const u16 mob = pickDefendMob(world, e.at, decide(key, 0xCA2));
            if (mob == mobs::MOB_NONE) return false;
            q.tmpl.type           = QuestType::Defend;
            q.partnerKey          = e.partnerKey;
            q.partnerJob          = e.partnerJob;
            q.tmpl.targetLocation = e.at;
            q.tmpl.targetRadius   = DEFEND_RADIUS;
            q.tmpl.targetMobId    = mob;
            q.cause    = QuestCause::Violence;
            q.causeKey = ev->id;
            return true;
        }
        case settlement::Threat::Roads: {
            if (!o.allowKill) return false;
            const settlement::Event* ev =
                openTrouble(reg, v, settlement::EventType::CaravanLost, QuestCause::Roads, o.ownerId);
            if (!ev) return false;
            // Середина дороги к соседу, куда шёл караван (target).
            const world::VillageSite a = world::villageAt(v.sx, v.sz, world.seed(), &gen);
            const world::VillageSite b = world::villageAt(settlement::settlementX(ev->target),
                                                          settlement::settlementZ(ev->target),
                                                          world.seed(), &gen);
            if (!a.exists || !b.exists) return false;
            glm::ivec3 mid = (a.center + b.center) / 2;
            mid.y = gen.groundHeight(mid.x, mid.z);
            const u16 mob = pickDefendMob(world, mid, decide(key, 0xCA3));
            if (mob == mobs::MOB_NONE) return false;
            q.tmpl.type           = QuestType::Kill;
            q.tmpl.targetMobId    = mob;
            q.tmpl.targetLocation = mid;
            q.tmpl.requiredCount  = troubleCount(need);
            q.cause    = QuestCause::Roads;
            q.causeKey = ev->id;
            return true;
        }
        case settlement::Threat::Beasts: {
            if (!o.allowKill) return false;
            // Логово по соседству, на зверей которого ещё не отвечали, —
            // ближайшее к колодцу. Ключ — его ячейка.
            const u64 today = settlement::dayOf(v.simulatedTo);
            const u64 since = today > settlement::SITUATION_RECENT_DAYS
                            ? today - settlement::SITUATION_RECENT_DAYS : 0;
            const world::VillageSite home = world::villageAt(v.sx, v.sz, world.seed(), &gen);
            i64 best = -1;
            for (i32 dz = -1; dz <= 1; ++dz)
                for (i32 dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dz) continue;
                    const u64 cell = settlement::settlementId(v.sx + dx, v.sz + dz);
                    const world::LairSite l = world::lairAt(v.sx + dx, v.sz + dz, world.seed(), &gen);
                    const u16 mob = l.exists ? mobs::Spawner::lairMobId(l.kind) : mobs::MOB_NONE;
                    if (mob == mobs::MOB_NONE || settlement::answered(v, cell, since) ||
                        causeTaken(reg, v, QuestCause::Beasts, cell)) continue;
                    const i64 ex = l.center.x - home.center.x, ez = l.center.z - home.center.z;
                    const i64 d2 = ex * ex + ez * ez;
                    if (best >= 0 && d2 >= best) continue;
                    best = d2;
                    q.tmpl.type           = QuestType::Kill;
                    q.tmpl.targetMobId    = mob;
                    q.tmpl.targetLocation = l.center;
                    q.tmpl.requiredCount  = troubleCount(need);
                    q.cause    = QuestCause::Beasts;
                    q.causeKey = cell;
                }
            return best >= 0;
        }
        default:
            return false;
    }
}

/// Поручение о нужде деревни (situationOf): принести еду или товар —
/// только то, что участник может добыть сам (список главы «нужда»).
bool needErrand(ecs::Registry& reg, const QuestGenOptions& o, const settlement::Situation& sit,
                Quest& q) {
    const settlement::Settlement& v = *o.village;
    const StoryChapter* need = storyNeedChapter();
    if (!need || !o.allowCollect) return false;
    u16 ask = items::ITEM_NONE;
    if (sit.need == settlement::Need::Food) {
        // Еда — любая: жители едят то, чего больше. Просят ту, которой
        // меньше всего, — как глава «нужда».
        u32 least = ~0u;
        for (const u16 id : need->needItems)
            if (items::items().isFood(id) && v.stockOf(id) < least) { least = v.stockOf(id); ask = id; }
    } else if (sit.need == settlement::Need::Goods &&
               std::find(need->needItems.begin(), need->needItems.end(), sit.needItem) !=
                   need->needItems.end()) {
        ask = sit.needItem;
    }
    if (ask == items::ITEM_NONE || causeTaken(reg, v, QuestCause::Need, ask)) return false;
    q.tmpl.type          = QuestType::Collect;
    q.tmpl.targetItemId  = ask;
    q.tmpl.targetBlockId = 0;
    q.tmpl.requiredCount = std::max<i32>(1, need->needBase + need->needPerLevel *
                                                std::max<i32>(1, sit.needLevel));
    q.cause    = QuestCause::Need;
    q.causeKey = ask;
    return true;
}

/// Насколько вероятно, что раздатчик заговорит о беде, по её силе:
/// «заметно», «сильно», «беда». В беду — всегда; бросок — по ключу
/// раздатчика и суткам: назавтра он может заговорить о другом.
constexpr f32 CAUSE_CHANCE[4] = { 0.f, 0.35f, 0.65f, 1.f };

} // namespace

bool causeErrand(ecs::Registry& reg, world::ChunkManager& world, const QuestGenOptions& o,
                 Quest& q) {
    if (!o.village) return false;
    const settlement::Settlement& v = *o.village;
    const settlement::Situation sit = settlement::situationOf(v, &world.generator());
    const u8 threat = sit.threat != settlement::Threat::None ? sit.threatLevel : 0;
    const u8 needLvl = sit.need == settlement::Need::Food || sit.need == settlement::Need::Goods
                     ? std::max<u8>(1, sit.needLevel) : 0;
    if (threat == 0 && needLvl == 0) return false;   // без беды — нет поручения о ней

    // Сильнейшая беда — первой; при равной — угроза прежде нужды. Нет
    // для неё поручения (взято, не о чем, некого) — вторая.
    const u64 key = questKey(world, o);
    Quest c = q;
    u8 level = 0;
    const bool threatFirst = threat >= needLvl;
    for (int pass = 0; pass < 2 && level == 0; ++pass) {
        const bool threatTurn = (pass == 0) == threatFirst;
        c = q;
        if (threatTurn ? (threat && threatErrand(reg, world, o, sit, key, c))
                       : (needLvl && needErrand(reg, o, sit, c)))
            level = threatTurn ? threat : needLvl;
    }
    if (level == 0) return false;
    const u64 day = settlement::dayOf(v.simulatedTo);
    if (!sim::chanceOf(decide(questKey(world, o, day + 1), 0xCA5E), CAUSE_CHANCE[std::min<u8>(level, 3)]))
        return false;
    c.villageId = v.id;
    q = c;
    return true;
}

ecs::Entity generateQuest(ecs::Registry& reg,
                          world::ChunkManager& world,
                          const QuestGenOptions& options)
{
    const u64 key = questKey(world, options);

    Quest q{};
    q.id             = nextQuestId();
    q.tmpl.giverFaction = options.faction;
    q.giverId        = options.giverId;
    q.ownerId        = options.ownerId;
    q.state          = QuestState::Available;

    q.tmpl.difficulty = pickDifficulty(options.playerLevel, decide(key, 1));
    u32 deliverCount  = 0;

    // ---- Причина в мире (ROADMAP 3.2.1, шаг 9) ----
    //
    // Беда деревни раздатчика — нужда, звери, убитый житель, пропавший
    // караван — даёт поручение о ней; без беды, или когда о ней уже есть
    // поручение, — обычное: у него причины нет, и рассказ о ней не врёт.
    const bool caused = causeErrand(reg, world, options, q);
    const i32 causeCount = q.tmpl.requiredCount;
    if (!caused) q.tmpl.type = pickType(options, decide(key, 2));

    // --- Заполняем специфичные поля шаблона ---
    if (!caused) switch (q.tmpl.type) {
        case QuestType::Kill: {
            u16 mobId = pickMobId(world, options.giverPos, options, decide(key, 3));
            if (mobId == mobs::MOB_NONE) {
                // Fallback — сделать Collect
                q.tmpl.type = QuestType::Collect;
                q.tmpl.targetBlockId = pickBlockId(world, options.giverPos, decide(key, 4));
            } else {
                q.tmpl.targetMobId = mobId;
            }
            break;
        }
        case QuestType::Collect: {
            // Староста просит и собранное (ROADMAP 3.4.14) — в малых
            // поручениях: сотня ягод — уже не поручение, а каторга.
            if (options.allowGather && q.tmpl.difficulty <= QuestDifficulty::Easy &&
                sim::chanceOf(decide(key, 5), 0.5f))
                q.tmpl.targetItemId = pickGatherItem(world, options.giverPos, decide(key, 6));
            if (q.tmpl.targetItemId == items::ITEM_NONE)
                q.tmpl.targetBlockId = pickBlockId(world, options.giverPos, decide(key, 7));
            break;
        }
        case QuestType::Explore: {
            // Места по сложности нет — житель зовёт не на разведку, а
            // за делом поближе: врать про место, которого нет, нельзя.
            if (!pickExplorePlace(world, options.giverPos, q.tmpl.difficulty, options.known,
                                  q.tmpl.targetLocation, q.tmpl.targetRadius)) {
                q.tmpl.type = QuestType::Collect;
                q.tmpl.targetBlockId = pickBlockId(world, options.giverPos, decide(key, 8));
            }
            break;
        }
        case QuestType::Treasure: {
            // Цель — НАСТОЯЩИЙ тайник, а не точка в стороне. Если
            // поблизости клада нет, подсказке не о чем говорить, и
            // задание становится обычной разведкой: врать игроку про
            // клад, которого нет, хуже, чем не дать подсказку.
            const world::TreasureSite t = world::nearestTreasure(
                options.giverPos, world.seed(), &world.generator(), 900);
            if (t.exists) {
                q.tmpl.targetLocation = t.center;
                // Радиус меньше, чем у разведки: до камеры надо
                // именно ДОКОПАТЬСЯ, а не пройти мимо поверху.
                q.tmpl.targetRadius = 3;
            } else if (pickExplorePlace(world, options.giverPos, q.tmpl.difficulty,
                                        options.known, q.tmpl.targetLocation, q.tmpl.targetRadius)) {
                q.tmpl.type = QuestType::Explore;
            } else {
                q.tmpl.type = QuestType::Collect;
                q.tmpl.targetBlockId = pickBlockId(world, options.giverPos, decide(key, 9));
            }
            break;
        }
        // Дело к жителю своей деревни (решение автора 22 октября 2026).
        // Некому или нечего — обычное «принеси».
        case QuestType::Defend: {
            Errand e;
            u16 mob = mobs::MOB_NONE;
            if (options.village && pickGuardedWorker(*options.village, options.giverKey, decide(key, 10), e))
                mob = pickDefendMob(world, e.at, decide(key, 11));
            if (mob != mobs::MOB_NONE) {
                q.villageId  = options.village->id;
                q.partnerKey = e.partnerKey;
                q.partnerJob = e.partnerJob;
                q.tmpl.targetLocation = e.at;
                q.tmpl.targetRadius   = DEFEND_RADIUS;
                q.tmpl.targetMobId    = mob;
            } else {
                q.tmpl.type = QuestType::Collect;
                q.tmpl.targetBlockId = pickBlockId(world, options.giverPos, decide(key, 12));
            }
            break;
        }
        case QuestType::Deliver: {
            Errand e;
            if (options.village && pickDelivery(*options.village, options.giverKey, decide(key, 13), e)) {
                q.villageId  = options.village->id;
                q.partnerKey = e.partnerKey;
                q.partnerJob = e.partnerJob;
                q.tmpl.targetItemId   = e.itemId;
                q.tmpl.targetLocation = e.at;
                q.tmpl.targetRadius   = DELIVER_RADIUS;
                deliverCount = e.count;
            } else {
                q.tmpl.type = QuestType::Collect;
                q.tmpl.targetBlockId = pickBlockId(world, options.giverPos, decide(key, 14));
            }
            break;
        }
        default: break;
    }

    finalizeQuest(q, options, world);
    // Нести — сколько взято со склада, а не число шаблона.
    if (q.tmpl.type == QuestType::Deliver) q.tmpl.requiredCount = (i32)deliverCount;
    // Поручение о беде — столько, сколько просит беда (у «защити» — срок
    // шаблона: держаться, пока стая не уйдёт).
    if (caused && q.tmpl.type != QuestType::Defend) q.tmpl.requiredCount = causeCount;

    // --- Создаём ECS-сущность ---
    ecs::Entity e = reg.create();
    reg.add(e, q);
    reg.add(e, ecs::Kind{ ecs::EntityKind::Item }); // «неживая» сущность

    return e;
}

GrantedRewards grantRewards(ecs::Registry& reg, u32 playerEntity,
                            const Quest& q)
{
    GrantedRewards got{};

    // XP
    if (q.rewards.xp > 0) {
        auto* prog = reg.get<progression::Progression>(playerEntity);
        if (prog) {
            u32 gained = 0;
            prog->addXP(q.rewards.xp, gained);
            got.xp = q.rewards.xp;
        }
    }

    // Репутация
    if (q.rewards.reputationDelta != 0 &&
        q.rewards.reputationFaction != factions::FactionId::None)
    {
        auto* rep = reg.get<factions::Reputation>(playerEntity);
        if (rep) {
            rep->add(q.rewards.reputationFaction,
                     q.rewards.reputationDelta);
            got.reputation = q.rewards.reputationDelta;
        }
    }

    // ---- Способность ----
    //
    // Глава учит, а не только платит: рывок — за сторожевую башню
    // (решение автора 8 октября 2026). Полученная раньше — не в счёт.
    if (q.rewards.ability != 0) {
        if (auto* ab = reg.get<progression::Abilities>(playerEntity)) {
            if (ab->grant((progression::Ability)q.rewards.ability))
                got.ability = q.rewards.ability;
        }
    }

    // ---- Золото ----
    //
    // Здесь три итерации стоял комментарий «Phase 12 (инвентарь),
    // пока только XP и репутация». Кошелёк у игрока всё это время
    // был, им пользовались и торговля, и алтарь зачарования; журнал
    // заданий всё это время писал игроку «золото +120». Не доезжала
    // награда ровно в одном месте — в этом.
    if (q.rewards.gold > 0) {
        if (auto* wal = reg.get<items::Wallet>(playerEntity)) {
            wal->receive(q.rewards.gold);
            got.gold = q.rewards.gold;
        }
    }

    // ---- Предмет ----
    //
    // Не влезшее в сумку кладётся под ноги, а не пропадает: игрок
    // выполнил работу, и полная сумка — его забота, а не повод
    // отобрать обещанное. Тем же spawnPickup, каким выпадает лут.
    //
    // itemBlockId — номер БЛОКА, и в сумку он идёт только через
    // blockToItem. Напрямую нельзя: блок IRON_ORE — одиннадцатый, а
    // одиннадцатый предмет — железный СЛИТОК, и за квест выдавался
    // бы он. Ровно эта подмена пространств номеров уже ломала цель
    // «принеси N таких-то», см. syncCarriedProgress.
    const u16 rewardItem = items::items().blockToItem(q.rewards.itemBlockId);
    if (rewardItem != items::ITEM_NONE && q.rewards.itemCount > 0) {
        got.itemId = rewardItem;
        u16 left = q.rewards.itemCount;

        if (auto* inv = reg.get<items::Inventory>(playerEntity)) {
            const items::AddResult res = inv->addItem(got.itemId, left);
            got.itemsToBag = res.added;
            left = res.leftover;
        }

        if (left > 0) {
            if (auto* tf = reg.get<ecs::Transform>(playerEntity)) {
                items::ItemStack drop{};
                drop.itemId = got.itemId;
                drop.count  = left;
                items::spawnPickup(reg, tf->position + glm::vec3(0.f, 0.6f, 0.f),
                                   drop, glm::vec3(0.f, 2.5f, 0.f));
                got.itemsToGround = left;
            }
        }
    }

    return got;
}

} // namespace quests
