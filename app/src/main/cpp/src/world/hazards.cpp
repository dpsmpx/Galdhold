/**
 * @file hazards.cpp
 * @brief Мир: ловушки в подземельях и замках, лава.
 */
#include "hazards.h"
#include "block_types.h"
#include "dungeon.h"
#include "features.h"
#include "slice.h"
#include "terrain.h"
#include "../core/log.h"
#include "../data/toml.h"
#include "../ecs/components.h"
#include "../combat/status_effects.h"
#include "../items/item_pickup.h"
#include "../items/loot_table.h"
#include "../items/item_def.h"
#include "../content/random_streams.h"
#include "../sim/keyed_random.h"
#include "cues.h"
#include <cmath>
#include <algorithm>
#include <initializer_list>
#include <utility>
#include <vector>

namespace hazards {

namespace {

constexpr i32 SUPER_BLOCKS = world::SUPER_CHUNK_BLOCKS;

/// Ключ ловушки: ячейка сетки и номер внутри неё. Один на всю
/// программу — спавнер по нему решает, не заведена ли она уже.
inline u64 trapKey(i32 sx, i32 sz, u32 idx) {
    return ((u64)(u32)sx << 40) ^ ((u64)(u32)sz << 16) ^ (u64)idx;
}

LavaRules& mutableLava() {
    static LavaRules r;
    return r;
}

WebRules& mutableWeb() {
    static WebRules r;
    return r;
}

/// Тело задевает блок `block` ногами или серединой.
bool bodyTouches(world::ChunkManager& world, const glm::vec3& feet, f32 halfHeight, u16 block) {
    const i32 x = (i32)std::floor(feet.x), z = (i32)std::floor(feet.z);
    return world.getVoxel(x, (i32)std::floor(feet.y + 0.05f), z) == block ||
           world.getVoxel(x, (i32)std::floor(feet.y + halfHeight), z) == block;
}

} // namespace

const LavaRules& lavaRules() { return mutableLava(); }
const WebRules& webRules() { return mutableWeb(); }

bool loadHazards(const platform::Assets& assets, data::Errors& err) {
    const usize before = err.count();
    data::Document doc;
    if (!doc.load(assets, "content/hazards.toml", err)) return false;
    data::Table root = doc.root();

    LavaRules r;
    data::Table lava = root.table("lava", err);
    if (lava.valid()) {
        r.damage   = lava.number("damage", err);
        r.interval = lava.number("interval", err);
        r.burnTime = lava.number("burn_time", err);
        r.burnDps  = lava.number("burn_dps", err);
        if (!(r.damage > 0.f))    lava.fail(err, "damage", "больше нуля: лава жжёт");
        if (!(r.interval >= 0.1f && r.interval <= 5.f))
            lava.fail(err, "interval", "от 0.1 до 5 секунд");
        if (!(r.burnTime >= 0.f)) lava.fail(err, "burn_time", "не меньше нуля");
        if (!(r.burnDps >= 0.f))  lava.fail(err, "burn_dps", "не меньше нуля");
        lava.finish(err);
    }
    WebRules w;
    data::Table web = root.table("cobweb", err);
    if (web.valid()) {
        w.alarm = web.number("alarm", err);
        if (!(w.alarm >= 4.f && w.alarm <= 24.f))
            web.fail(err, "alarm", "от 4 до 24 блоков: слышно в комнате, а не во всём подземелье");
        web.finish(err);
    }
    root.finish(err);

    const bool ok = err.count() == before;
    if (ok) mutableLava() = r, mutableWeb() = w;
    LOGI("Hazards: из %s — лава %.0f за %.1f с, горение %.0f/с на %.1f с%s",
         doc.name().c_str(), lavaRules().damage, lavaRules().interval,
         lavaRules().burnDps, lavaRules().burnTime, ok ? "" : ", с ошибками — прежние числа");
    return ok;
}

bool bodyInLava(world::ChunkManager& world, const glm::vec3& feet, f32 halfHeight) {
    return bodyTouches(world, feet, halfHeight, world::LAVA);
}

u32 tearWebs(world::ChunkManager& world, sim::Participants who, std::vector<WebTear>& out) {
    u32 torn = 0;
    for (const sim::ParticipantView& p : who) {
        if (!p.entity.valid()) continue;
        // Ноги, пояс и голова героя — три клетки столба над ступнями.
        const i32 x = (i32)std::floor(p.position.x), z = (i32)std::floor(p.position.z);
        const i32 y0 = (i32)std::floor(p.position.y + 0.05f);
        for (i32 y = y0; y <= y0 + 1; ++y) {
            if (world.getVoxel(x, y, z) != world::PROP_COBWEB) continue;
            world.setVoxel(x, y, z, world::AIR);
            out.push_back({ glm::vec3((f32)x + 0.5f, (f32)y + 0.5f, (f32)z + 0.5f), p.entity });
            ++torn;
        }
    }
    return torn;
}

u32 burnInLava(world::ChunkManager& world, ecs::Registry& reg, f32 dt) {
    const LavaRules& r = lavaRules();
    if (r.damage <= 0.f) return 0;

    // Сперва собрать, потом жечь: урон убивает, а смерть меняет реестр.
    std::vector<std::pair<ecs::Entity, glm::vec3>> burnt;
    auto& pool = reg.pool<combat::StatusEffects>();
    // Сущность — из пула, значит жива: её компоненты — прямо из их пулов
    // (PERF-001); ответ тот же.
    auto& transforms = reg.pool<ecs::Transform>();
    auto& health = reg.pool<ecs::Health>();
    auto& colliders = reg.pool<ecs::Collider>();
    for (usize i = 0; i < pool.size(); ++i) {
        const ecs::Entity e = pool.entityAt((u32)i);
        auto* se = pool.get(e);
        const auto* tf = transforms.get(e);
        const auto* hp = health.get(e);
        if (!se || !tf || !hp || hp->current <= 0.f) continue;
        if (se->lavaHurt > 0.f) se->lavaHurt -= dt;

        const auto* col = colliders.get(e);
        const f32 half = col ? col->halfExtents.y : 0.9f;
        if (!bodyInLava(world, tf->position, half)) continue;
        if (se->lavaHurt > 0.f) continue;
        se->lavaHurt = r.interval;
        burnt.emplace_back(e, tf->position + glm::vec3(0.f, half, 0.f));
    }

    for (const auto& [e, mid] : burnt) {
        combat::DamageInstance d{};
        d.amount       = r.damage;
        d.type         = combat::DamageType::Fire;
        d.burnTime     = r.burnTime;
        d.burnDps      = r.burnDps;
        d.targetEntity = (u32)e;
        d.sourceName   = "Lava";
        combat::applyDamage(reg, e, d);
        // Шипит при каждом ожоге: в лаве по колено её не всегда видно
        // из-за тела, а звук говорит, отчего уходит здоровье.
        world::sound(reg, world::Sound::SpellHit, mid, 0.f, (u32)((u8)combat::DamageType::Fire));
    }
    return (u32)burnt.size();
}

void trapPointsNear(const glm::vec3& around, u64 worldSeed,
                    const world::TerrainGenerator& terrain,
                    std::vector<TrapPoint>& out)
{
    out.clear();
    const i32 sc0x = (i32)std::floor(around.x / (f32)SUPER_BLOCKS);
    const i32 sc0z = (i32)std::floor(around.z / (f32)SUPER_BLOCKS);

    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            const i32 sx = sc0x + dx, sz = sc0z + dz;

            // ---- Подземелье: ловушки в ходах ----
            //
            // Из той же раскладки, по которой генератор кладёт ходы
            // (world::dungeonLayout): за два шага до проёма комнаты и
            // зала со стороны колодца и посреди хода ветви — в коридоре,
            // где её не видно, а не в комнате, где видно.
            const world::DungeonSite d = world::dungeonAt(sx, sz, worldSeed, terrain);
            if (d.exists) {
                const world::DungeonLayout L = world::dungeonLayout(d.center.x, d.center.z, d.seed);
                for (u32 i = 0; i < L.trapCount; ++i) {
                    TrapPoint p;
                    p.pos = L.traps[i];
                    p.key = trapKey(sx, sz, i + 1);
                    out.push_back(p);
                }
            }

            // ---- Замок: ловушки во дворе, на пути к донжону ----
            const world::CastleSite c = world::castleAt(sx, sz, worldSeed, &terrain);
            if (c.exists) {
                const i32 offs[4][2] = {
                    { 0, 22 }, { -6, 16 }, { 6, 16 }, { 0, 12 },
                };
                for (u32 i = 0; i < 4; ++i) {
                    TrapPoint p;
                    p.pos = { c.center.x + offs[i][0],
                              c.center.y,
                              c.center.z + offs[i][1] };
                    p.key = trapKey(sx, sz, 100 + i);
                    out.push_back(p);
                }
            }
        }
}

void TrapSpawner::update(world::ChunkManager& world, ecs::Registry& reg,
                         sim::Participants who, u64 worldSeed, f32 dt)
{
    // ---- Перезарядка и уборка ----
    {
        std::vector<ecs::Entity> gone;
        auto& pool = reg.pool<Trap>();
        for (usize i = 0; i < pool.size(); ++i) {
            const ecs::Entity e = pool.entityAt((u32)i);
            auto* t  = pool.get(e);
            auto* tf = reg.get<ecs::Transform>(e);
            if (!t || !tf) continue;
            if (!t->armed) {
                t->rearm -= dt;
                if (t->rearm <= 0.f) t->armed = true;
            }
            if (sim::nearestParticipantDist2(who, tf->position) > DESPAWN_DIST * DESPAWN_DIST)
                gone.push_back(e);
        }
        for (auto e : gone) {
            reg.destroy(e);
            if (activeCount_ > 0) --activeCount_;
        }
    }

    // Раз в секунду: ловушки не переезжают.
    timer_ += dt;
    if (timer_ < 1.0f) return;
    timer_ = 0.f;

    // Точки — вокруг каждого участника; общая точка двоих заводится
    // один раз: её узнает проверка «уже заведена».
    std::vector<TrapPoint> points, near;
    for (const sim::ParticipantView& pv : who) {
        trapPointsNear(pv.position, worldSeed, world.generator(), near);
        points.insert(points.end(), near.begin(), near.end());
    }

    for (const auto& p : points) {
        if (sim::nearestParticipantDist2(who, glm::vec3(p.pos)) > SPAWN_DIST * SPAWN_DIST)
            continue;

        // Уже заведена?
        bool exists = false;
        {
            auto& pool = reg.pool<TrapTag>();
            for (usize i = 0; i < pool.size() && !exists; ++i) {
                auto* tag = pool.get(pool.entityAt((u32)i));
                if (tag && tag->key == p.key) exists = true;
            }
        }
        if (exists) continue;

        // Пол под ловушкой должен быть твёрдым: ловушка, висящая в
        // воздухе, не ловушка.
        if (!world.findChunk(p.pos.x >> 5, p.pos.z >> 5)) continue;
        if (world.getVoxel(p.pos.x, p.pos.y - 1, p.pos.z) == world::AIR) continue;

        const ecs::Entity e = reg.create();
        ecs::Transform tf;
        tf.position = { (f32)p.pos.x + 0.5f, (f32)p.pos.y, (f32)p.pos.z + 0.5f };
        reg.add(e, tf);
        reg.add(e, Trap{});
        reg.add(e, TrapTag{ p.key });
        ++activeCount_;
    }
}

void TreasureKeeper::setOpenedKeys(std::vector<u64> keys) {
    opened_ = std::move(keys);
    std::sort(opened_.begin(), opened_.end());
}

glm::ivec3 TreasureKeeper::remainsSpot(world::ChunkManager& world, i32 x, i32 z) {
    // Первое сквозное место на твёрдом в столбце середины логова: кости
    // лежат на земле — вместо травинки или цветка, но не в воде и не на
    // кроне дерева над ней.
    auto& blocks = world::blocks();
    // Земля после рек (WGEN-002): у ручья, врезанного глубже двух
    // блоков, поиск по высоте до рек не находил опоры, и кости ложились
    // на дно мира.
    const i32 sh = world.generator().groundHeight(x, z);
    for (i32 y = std::max(1, sh - 2); y < sh + 6 && y < world::CHUNK_SIZE_Y - 1; ++y) {
        const world::BlockDef& here = blocks.get(world.getVoxel(x, y, z));
        if (here.isSolid || here.isLiquid()) continue;
        if (!blocks.get(world.getVoxel(x, y - 1, z)).isSolid) continue;
        return { x, y, z };
    }
    return { x, 0, z };
}

u32 TreasureKeeper::update(world::ChunkManager& world, ecs::Registry& reg,
                           sim::Participants who, u64 worldSeed,
                           std::vector<TreasureFind>* found)
{
    // Ячейки вокруг всех участников, без повторов: двое рядом видят одни
    // и те же клады, и раскладку подземелья считать дважды незачем.
    std::vector<glm::ivec2> cells;
    for (const sim::ParticipantView& p : who) {
        const i32 sx = (i32)std::floor(p.position.x / (f32)SUPER_BLOCKS);
        const i32 sz = (i32)std::floor(p.position.z / (f32)SUPER_BLOCKS);
        for (i32 dz = -1; dz <= 1; ++dz)
            for (i32 dx = -1; dx <= 1; ++dx) {
                const glm::ivec2 c{ sx + dx, sz + dz };
                if (std::find(cells.begin(), cells.end(), c) == cells.end()) cells.push_back(c);
            }
    }
    // Открывает ближайший из дошедших до места.
    auto finder = [&](const glm::vec3& at, f32 reach) -> const sim::ParticipantView* {
        const sim::ParticipantView* best = nullptr;
        f32 bestD = reach;
        for (const sim::ParticipantView& p : who) {
            const f32 d = glm::distance(at, p.position);
            if (d <= bestD) { best = &p; bestD = d; }
        }
        return best;
    };
    auto markOpened = [&](u64 key) {
        opened_.push_back(key);
        std::sort(opened_.begin(), opened_.end());
    };

    u32 spilled = 0;
    // Содержимое — из content/treasures.toml, бросок по ключу места: тот
    // же клад — то же содержимое. Не высыпалось ничего — место не
    // помечается и ждёт следующего такта.
    auto open = [&](u64 key, const glm::vec3& at, const sim::ParticipantView& by,
                    std::initializer_list<items::TreasurePlace> places) {
        std::vector<items::ItemStack> haul;
        const u64 rollKey = sim::randomKey(worldSeed, content::RAND_TREASURE, key, 0);
        u64 k = 0;
        for (items::TreasurePlace pl : places)
            items::treasureLoot(pl).roll(haul, 1.f, sim::subKey(rollKey, k++));
        u32 n = 0;
        for (const auto& st : haul) {
            const ecs::Entity pe = items::spawnPickup(reg, at + glm::vec3(0.f, 0.6f, 0.f), st,
                                                      glm::vec3(0.f, 2.f, 0.f));
            if (!pe.valid()) continue;
            // Клад — один раз на мир: высыпанное ждёт, пока его подберут,
            // а не истлевает за пять минут при полной сумке (фонарь
            // смотрителя — один на мир; проверяющий, 16 октября 2026).
            if (auto* pk = reg.get<items::ItemPickup>(pe)) pk->waits = true;
            ++n;
        }
        if (n == 0) return;
        markOpened(key);
        spilled += n;
        // Высыпанное слышно оттуда, где лежал клад (ROADMAP 3.3.8).
        world::sound(reg, world::Sound::Spill, at);
        if (found) found->push_back({ by.entity, n });
    };

    for (const glm::ivec2& c : cells) {
        // ---- Тайники в тупиках ветвей подземелья ----
        //
        // Из той же раскладки, по которой генератор их построил
        // (world::dungeonLayout, ROADMAP 3.2.10): дошедший до середины
        // тупика получает всё разом, как в камере под руиной, но меньше —
        // тупик стерегут ловушка и паутина, а не свод.
        if (const world::DungeonSite ds = world::dungeonAt(c.x, c.y, worldSeed, world.generator()); ds.exists) {
            const world::DungeonLayout L = world::dungeonLayout(ds.center.x, ds.center.z, ds.seed);
            for (u32 i = 0; i < L.cacheCount; ++i) {
                const glm::ivec3 cp = L.caches[i];
                const u64 key = (((u64)(u32)cp.x << 32) ^ (u32)cp.z) ^ (0xCA5Eull << 48);
                if (std::binary_search(opened_.begin(), opened_.end(), key)) continue;
                const glm::vec3 mid{ (f32)cp.x + 0.5f, (f32)cp.y, (f32)cp.z + 0.5f };
                if (const sim::ParticipantView* by = finder(mid, REACH))
                    open(key, mid, *by, { items::TreasurePlace::Cache });
            }
        }

        // ---- Останки охотника у логова среза ----
        //
        // Нож пропавшего охотника (ROADMAP 3.2.11) лежит на его костях
        // посреди логова среза (глава 4). Показываются, когда участник
        // подходит на глаз, а не вплотную, — их видно издали, за ними
        // идут; один раз на мир. Это не клад: в счёт высыпанного не идут.
        if (world::sliceRoleAt(c.x, c.y, worldSeed) == world::SliceRole::Lair) {
            const world::LairSite lair = world::lairAt(c.x, c.y, worldSeed, &world.generator());
            const u64 key = (((u64)(u32)lair.center.x << 32) ^ (u32)lair.center.z) ^ REMAINS_SALT;
            if (lair.exists && !std::binary_search(opened_.begin(), opened_.end(), key)) {
                const glm::ivec3 at = remainsSpot(world, lair.center.x, lair.center.z);
                const glm::vec3 mid{ (f32)at.x + 0.5f, (f32)at.y, (f32)at.z + 0.5f };
                if (at.y > 0 && finder(mid, REMAINS_SIGHT) &&
                    world.findChunk(at.x >> 5, at.z >> 5)) {
                    world.setVoxel(at.x, at.y, at.z, world::PROP_BONES);
                    items::ItemStack knife;
                    knife.itemId = items::ITEM_HUNTER_KNIFE;
                    knife.count  = 1;
                    const ecs::Entity e = items::spawnPickup(reg, mid + glm::vec3(0.f, 0.4f, 0.f), knife,
                                                             glm::vec3(0.f));
                    if (auto* pk = reg.get<items::ItemPickup>(e)) pk->waits = true;
                    markOpened(key);
                }
            }
        }

        // ---- Камера под руиной ----
        const world::TreasureSite t = world::treasureAt(c.x, c.y, worldSeed, &world.generator());
        if (!t.exists) continue;
        const u64 key = ((u64)(u32)t.center.x << 32) ^ (u32)t.center.z;
        if (std::binary_search(opened_.begin(), opened_.end(), key)) continue;
        const glm::vec3 mid{ (f32)t.center.x + 0.5f, (f32)t.center.y, (f32)t.center.z + 0.5f };
        const sim::ParticipantView* by = finder(mid, REACH);
        if (!by) continue;
        // Клад руины среза (глава 3) — сверх обычного: фонарь смотрителя.
        if (world::sliceRoleAt(c.x, c.y, worldSeed) == world::SliceRole::Ruin)
            open(key, mid, *by, { items::TreasurePlace::Ruin, items::TreasurePlace::SliceRuin });
        else
            open(key, mid, *by, { items::TreasurePlace::Ruin });
    }
    return spilled;
}

f32 tickTraps(ecs::Registry& reg, ecs::Entity victim,
              const glm::vec3& victimPos, f32 dt)
{
    (void)dt;
    if (!victim.valid()) return 0.f;
    f32 dealt = 0.f;

    auto& pool = reg.pool<Trap>();
    for (usize i = 0; i < pool.size(); ++i) {
        const ecs::Entity e = pool.entityAt((u32)i);
        auto* t  = pool.get(e);
        auto* tf = reg.get<ecs::Transform>(e);
        if (!t || !tf || !t->armed) continue;

        glm::vec3 d = tf->position - victimPos;
        // По высоте — полтора блока: ловушка бьёт того, кто на неё
        // наступил, а не того, кто прошёл этажом выше.
        if (std::fabs(d.y) > 1.5f) continue;
        d.y = 0.f;
        if (glm::length(d) > t->radius) continue;

        combat::DamageInstance dmg;
        dmg.amount       = t->damage;
        dmg.type         = combat::DamageType::Physical;
        dmg.targetEntity = (u32)victim;
        dmg.sourceName   = "trap";
        dealt += combat::applyDamage(reg, victim, dmg);

        // Взводится обратно, а не исчезает: вернувшись той же
        // дорогой, игрок должен вспомнить, где наступил.
        t->armed = false;
        t->rearm = 6.f;
        world::soundFor(reg, reg.stableId(victim), world::Sound::PlayerHurt);
    }
    return dealt;
}

} // namespace hazards
