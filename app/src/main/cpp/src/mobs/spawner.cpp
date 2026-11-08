/**
 * @file spawner.cpp
 * @brief Мобы: определения, конечный автомат ИИ, спавн, боссы.
 */
#include "spawner.h"
#include "../combat/guard.h"
#include "../physics/creature_motion.h"
#include "../entity/mob_rigs.h"
#include "mob_def.h"
#include "mob_ai.h"
#include "boss_profile.h"
#include "../ecs/components.h"
#include "../combat/components.h"
#include "../world/block_types.h"
#include "../core/log.h"
#include "../sim/entity_key.h"
#include "../content/random_streams.h"
#include "../content/identity.h"
#include "../world/dungeon.h"
#include "../world/particles.h"
#include "../world/slice.h"
#include "../world/cues.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace mobs {

using namespace ecs;

namespace {

/// Ключ чанка для случайности спавна: «чей выбор» — сам чанк.
u64 chunkKey(i32 cx, i32 cz) { return ((u64)(u32)cx << 32) | (u64)(u32)cz; }

/// key — решение «где в этом чанке» (sim/keyed_random.h): чанк и такт.
bool findSpawnSpot(world::ChunkManager& world,
                   i32 cx, i32 cz, u64 key,
                   i32& outX, i32& outY, i32& outZ)
{
    // Все двенадцать попыток бьют в один и тот же чанк, а каждая
    // проходит колонку сверху донизу по три чтения на шаг: до четырёх
    // с половиной тысяч чтений на вызов, и так шесть раз дважды в
    // секунду. Через getVoxel это больше миллисекунды в одном кадре.
    world::VoxelReader rd(world);
    for (u32 tries = 0; tries < 12; ++tries) {
        const u64 k = sim::subKey(key, tries);
        i32 x = cx * world::CHUNK_SIZE + (i32)sim::belowOf(sim::subKey(k, 0), world::CHUNK_SIZE);
        i32 z = cz * world::CHUNK_SIZE + (i32)sim::belowOf(sim::subKey(k, 1), world::CHUNK_SIZE);

        // Все годные места колонки, а не первое сверху: поверхность и
        // дно пещер под ней.
        //
        // Годное — только на земле (world::Footing::Ground). Первое
        // сверху «воздух над твёрдым» — это то кровля дома, то верх
        // невидимого ствола под кроной: там твари и рождались. Внутри
        // построек рождаются свои: в подземельях и замках — гарнизон
        // (updateGarrison), в деревнях — жители (npc::NpcSpawner).
        constexpr i32 MAX_SPOTS = 8;
        i32 spotY[MAX_SPOTS];
        i32 spots = 0;
        for (i32 y = world::CHUNK_SIZE_Y - 2; y > 1; --y) {
            const u16 b   = rd.at(x, y, z);
            const u16 bel = rd.at(x, y - 1, z);
            const u16 abv = rd.at(x, y + 1, z);
            if (b != world::AIR || abv != world::AIR) continue;
            if (world::footingOf(bel) != world::Footing::Ground) continue;
            if (spots < MAX_SPOTS) spotY[spots++] = y;
        }
        if (spots == 0) continue;

        // Чаще всего — поверхность: мир живёт наверху, и внутренности
        // не должны отнимать у него тварей. Но не всегда.
        const i32 pick = (sim::belowOf(sim::subKey(k, 2), 4) == 0u && spots > 1)
                       ? (i32)sim::belowOf(sim::subKey(k, 3), (u32)spots)
                       : 0;
        outX = x; outY = spotY[pick]; outZ = z;
        return true;
    }
    return false;
}

} // namespace

f32 Spawner::lightAt(world::ChunkManager& world, const world::DayCycle& day,
                     i32 x, i32 y, i32 z)
{
    // Небесный свет доходит до точки, если над ней нет непрозрачных
    // блоков. Полноценное запекание света чанк пока не считает,
    // поэтому проверяем колонку напрямую — дёшево и достаточно.
    world::VoxelReader rd(world);
    for (i32 yy = y + 1; yy < world::CHUNK_SIZE_Y; ++yy) {
        const u16 b = rd.at(x, yy, z);
        if (b == world::AIR) continue;
        if (world::blocks().isTransparent(b)) continue;
        return 0.05f;   // под перекрытием — пещерная темнота
    }
    return day.skyLight();
}

u16 mobIdForBiome(world::BiomeId biome, bool night, u32 rngVal) {
    f32 r = (f32)(rngVal & 0xFFFF) / 65536.f;

    switch (biome) {
        case world::Ocean:      return MOB_NONE;
        case world::Beach:      return (r < 0.5f) ? MOB_CHICKEN : MOB_SHEEP;
        // Днём мир не обязан быть пустым. Овца и корова остаются
        // самыми частыми, но между ними теперь попадается и то, от
        // чего приходится доставать оружие при солнце.
        case world::Plains:
            return night ? ((r < 0.6f) ? MOB_SKELETON : MOB_GOBLIN)
                         : ((r < 0.35f) ? MOB_SHEEP
                         :  (r < 0.65f) ? MOB_COW
                         :  (r < 0.85f) ? MOB_BOAR
                                        : MOB_BANDIT);
        case world::Forest:
            return night ? ((r < 0.4f) ? MOB_WOLF
                         : (r < 0.75f) ? MOB_SKELETON
                                       : MOB_GOBLIN)
                         : ((r < 0.35f) ? MOB_SHEEP
                         :  (r < 0.60f) ? MOB_COW
                         :  (r < 0.85f) ? MOB_BOAR
                                        : MOB_WOLF);
        case world::Taiga:
            return night ? ((r < 0.5f) ? MOB_WOLF : MOB_SKELETON)
                         : ((r < 0.40f) ? MOB_SHEEP
                         :  (r < 0.65f) ? MOB_COW
                                        : MOB_WOLF);
        case world::Desert:
            return night ? MOB_SKELETON
                         : ((r < 0.5f) ? MOB_CHICKEN
                         :  (r < 0.8f) ? MOB_NONE
                                       : MOB_BANDIT);
        case world::Savanna:
            return night ? MOB_GOBLIN
                         : ((r < 0.45f) ? MOB_COW
                         :  (r < 0.75f) ? MOB_BOAR
                                        : MOB_BANDIT);
        case world::Tundra:
            return (r < 0.6f) ? MOB_SHEEP : MOB_WOLF;
        // В горах пусто не бывает: разбойники держат перевалы, а ночью
        // к ним добавляются гоблины.
        case world::Mountains:
            return night ? MOB_GOBLIN
                         : ((r < 0.6f) ? MOB_NONE : MOB_BANDIT);
        // Болото: слизни, волки и ведьмы. Ведьма — не «ещё один
        // моб», а причина ходить на болото с опаской: травит ударом
        // и залечивается.
        case world::Swamp:
            return (r < 0.40f) ? MOB_SLIME
                 : (r < 0.70f) ? MOB_WOLF
                               : MOB_WITCH;
        case world::Volcanic:
            return MOB_SLIME;
        // Чёрный лес: только чудовища, и никакой скотины. Овца,
        // мирно пасущаяся среди сухостоя, зловещим это место быть
        // перестаёт.
        case world::Blight:
            return (r < 0.35f) ? MOB_SKELETON
                 : (r < 0.70f) ? MOB_GOBLIN
                 : (r < 0.90f) ? MOB_WOLF
                               : MOB_SLIME;
        default:
            return MOB_NONE;
    }
}

u16 Spawner::lairMobId(world::LairKind kind) {
    switch (kind) {
        case world::LairKind::Wolves:    return MOB_WOLF;
        case world::LairKind::Skeletons: return MOB_SKELETON;
        case world::LairKind::Goblins:   return MOB_GOBLIN;
        case world::LairKind::Slimes:    return MOB_SLIME;
        case world::LairKind::None:      break;
    }
    return MOB_NONE;
}

ecs::Entity spawnMob(world::ChunkManager& world,
                     ecs::Registry& reg,
                     u16 mobId,
                     const glm::vec3& pos,
                     u64 identity)
{
    const MobDef& def = mobRegistry().get(mobId);
    if (def.maxHealth <= 0.f) return {};

    // ---- Место должно вмещать тварь ЦЕЛИКОМ ----
    //
    // Место искали по двум блокам воздуха над твёрдым — и это всё,
    // что проверялось, для кого угодно. Каменный страж ростом в три
    // с половиной блока и шириной в два с половиной рождался внутри
    // потолка зала, а босса в подземелье ставили вовсе без проверки
    // свободного места: только «пол под ногами не воздух». Дальше
    // спасательный подъём выдавливал его вверх сквозь этажи, и самый
    // опасный противник игры встречал игрока, стоя на крыше.
    physics::CreatureBody body;
    body.halfWidth = def.bodyRadius;
    body.height    = def.bodyHeight;

    glm::vec3 at = pos;
    if (!physics::settle(world, at, body)) return {};

    ecs::Entity e = reg.create();

    ecs::Transform tf;
    tf.position = at;
    reg.add(e, tf);

    reg.add(e, ecs::Velocity{});
    // Поворот — состояние сущности, а не вычисление в рендере.
    reg.add(e, ecs::Facing{});
    // Длина шага — свойство модели, а не состояния: берём из
    // оснастки вида, где она выведена из длины ног.
    reg.add(e, ecs::Gait{ 0.f, rigFor(mobId).strideLength });
    reg.add(e, ecs::Locomotion{});
    // Сила по месту (LOOP-006): от удаления от начала пути и Чёрного
    // леса, одна при любых настройках (Р23). У мирных и хозяев залов —
    // 1: их встреча выверена. Нет начала пути (проверки) — 1.
    f32 power = 1.f;
    if (def.hostile && !def.isBoss)
        if (const DangerOrigin* origin = reg.service<DangerOrigin>())
            power = dangerPower(mobRegistry().danger(),
                                glm::length(glm::vec2(at.x, at.z) - origin->start),
                                world.generator().biomeAt((i32)std::floor(at.x),
                                                          (i32)std::floor(at.z)) == world::Blight);
    reg.add(e, ecs::Health{ def.maxHealth * power, def.maxHealth * power, 0.f, 0.f });
    reg.add(e, ecs::Collider{
        glm::vec3(def.bodyRadius, def.bodyHeight * 0.5f, def.bodyRadius)
    });
    reg.add(e, ecs::Kind{
        def.hostile ? ecs::EntityKind::Mob : ecs::EntityKind::NPC
    });
    if (def.hostile) reg.add(e, ecs::EnemyTag{});
    reg.add(e, ecs::AIAgent{});
    MobTag tag{ mobId, pickArchetype(def, identity) };
    tag.power = power;
    reg.add(e, tag);

    MobAI ai;
    ai.homePos = at;
    ai.moveParams.bodyHeight  = def.bodyHeight;
    ai.moveParams.bodyRadius  = def.bodyRadius;
    ai.moveParams.allowFall   = true;
    ai.moveParams.allowWater  = def.canSwim;
    ai.moveParams.allowJump   = true;
    reg.add(e, ai);

    // --- Боевые компоненты (Phase 8) ---
    combat::Combatant cmb;
    cmb.faction = def.hostile ? combat::Faction::Hostile
                              : combat::Faction::Passive;
    cmb.radius  = def.bodyRadius;
    cmb.height  = def.bodyHeight;
    if (def.hostile) {
        cmb.resistance.physical = 0.05f;
    }
    reg.add(e, cmb);

    reg.add(e, combat::StatusEffects{});

    // Фехтовальщик держит защиту спереди — тем же компонентом, что
    // игрок и стража; держит её меч вида (доля удара — из реестра
    // оружия), а питает выносливость. Отбивать не умеет: парирование —
    // ответ игрока, а не твари.
    if (def.style.role == CombatRole::Fencer) {
        combat::GuardState g;
        g.parryKnown = false;
        reg.add(e, g);
        reg.add(e, combat::EquippedWeapon{ def.weaponId });
        reg.add(e, ecs::Stamina{ def.style.guardStamina, def.style.guardStamina,
                                 def.style.guardRegen });
    }

    return e;
}

void Spawner::updateGarrison(world::ChunkManager& world, ecs::Registry& reg,
                             sim::Participants who, u64 worldSeed, f32 dt)
{
    garrisonTimer_ += dt;
    if (garrisonTimer_ < 2.0f) return;
    garrisonTimer_ = 0.f;

    auto& blocks = world::blocks();
    world::VoxelReader rd(world);

    // Супер-чанки вокруг всех участников, каждый по разу.
    for (const glm::ivec2 cell : sim::cellsAround(who, (f32)world::SUPER_CHUNK_BLOCKS, 1)) {
        const i32 cx = cell.x, cz = cell.y;
        const u64 key = ((u64)(u32)cx << 32) | (u32)cz;
        if (garrisonPlaced_.count(key)) continue;

        // Подземелье под землёй — по комнатам его раскладки
        // (world::dungeonLayout, ROADMAP 3.2.10): кто в комнате живёт,
        // решает её назначение. Ключ — ячейка и номер комнаты: комната,
        // чей чанк ещё не готов, ждёт своей очереди, а не пропадает.
        if (const world::DungeonSite ds = world::dungeonAt(cx, cz, worldSeed, world.generator()); ds.exists) {
            const world::DungeonLayout L = world::dungeonLayout(ds.center.x, ds.center.z, ds.seed);
            for (u32 i = 0; i < L.roomCount; ++i) {
                const world::DungeonRoom& r = L.rooms[i];
                const u64 roomKey = key ^ ((u64)(i + 1) << 56);
                if (garrisonPlaced_.count(roomKey)) continue;
                u16 kinds[2] = { MOB_NONE, MOB_NONE };
                switch (r.use) {
                    case world::DungeonRoomUse::Guard:     kinds[0] = MOB_SKELETON; kinds[1] = MOB_BANDIT; break;
                    case world::DungeonRoomUse::Crypt:     kinds[0] = MOB_SKELETON; break;
                    case world::DungeonRoomUse::Prison:    kinds[0] = MOB_GOBLIN; break;
                    case world::DungeonRoomUse::Storage:   kinds[0] = MOB_GOBLIN; break;
                    case world::DungeonRoomUse::Shrine:    kinds[0] = MOB_WITCH; break;
                    case world::DungeonRoomUse::Collapsed: kinds[0] = MOB_SLIME; break;
                    default: break;
                }
                const glm::vec3 mid{ (f32)r.c.x + 0.5f, (f32)L.floorY, (f32)r.c.y + 0.5f };
                if (sim::nearestParticipantDist2(who, mid) > GARRISON_ROOM_RADIUS * GARRISON_ROOM_RADIUS)
                    continue;
                // Чанк в карте бывает и до генерации: место в нём «не
                // твёрдое», и комната ждёт, а не помечается пустой.
                const auto chunk = world.findChunk(r.c.x >> 5, r.c.y >> 5);
                if (!chunk || !chunk->generated.load(std::memory_order_acquire)) continue;
                u32 wanted = 0, stood = 0, fallen = 0;
                for (u32 n = 0; n < 2; ++n) {
                    if (kinds[n] == MOB_NONE) continue;
                    // Павший на этом сиденье не встаёт: место помнит
                    // убитых (решение автора 22 октября 2026).
                    if (seatSlain(roomKey, n)) { ++fallen; continue; }
                    // Не на оси хода: в стороне от середины, по диагонали.
                    const i32 wx = r.c.x + (n ? 1 : -1), wz = r.c.y + (n ? -1 : 1);
                    const i32 y = L.floorY;
                    if (!blocks.isSolid(rd.at(wx, y - 1, wz)) || rd.at(wx, y, wz) != world::AIR ||
                        rd.at(wx, y + 1, wz) != world::AIR)
                        continue;
                    const glm::vec3 pos{ (f32)wx + 0.5f, (f32)y, (f32)wz + 0.5f };
                    const u64 who64 = sim::mix64(((u64)ds.seed << 20) ^ ((u64)i << 4) ^ n);
                    ++wanted;
                    if (const ecs::Entity g = spawnMob(world, reg, kinds[n], pos,
                                                       content::creatureIdentity(worldSeed, who64));
                        g.valid()) {
                        ++mobCount_;
                        ++stood;
                        roomOf_[entityKey(g)] = { roomKey, (u8)n };
                    }
                }
                // Пустая по назначению комната (тайник) — сразу; иначе —
                // только если гарнизон встал, а не потерялся. Все сиденья
                // павшие — комната вычищена и стоит пустой.
                if (stood > 0 || fallen > 0 || (kinds[0] == MOB_NONE && kinds[1] == MOB_NONE) ||
                    (wanted == 0 && kinds[0] != MOB_NONE))
                    garrisonPlaced_.insert(roomKey);
            }
            continue;
        }

        // Где стоит постройка и как высоко её внутренность.
        glm::ivec3 at{0};
        i32 top = 0;
        const world::DungeonSite tree =
            world::treeDungeonAt(cx, cz, worldSeed, &world.generator());
        if (tree.exists) {
            at = tree.center;
            top = tree.center.y;
        } else {
            const world::CastleSite castle =
                world::castleAt(cx, cz, worldSeed, &world.generator());
            if (!castle.exists) continue;
            at = castle.center;
            top = castle.center.y + 30;
        }

        // Как у комнат подземелья: поставленный дальше круга деспавна
        // гарнизон уходил бы раньше встречи, а ячейка оставалась
        // помеченной навсегда (проверяющий #186).
        if (sim::nearestParticipantDist2(who, glm::vec3(at)) >
            GARRISON_ROOM_RADIUS * GARRISON_ROOM_RADIUS)
            continue;
        if (!world.findChunk(at.x >> 5, at.z >> 5)) continue;

        const i32 ground = world.generator().reliefHeight(at.x, at.z);

        // Места ищем ПО ВОКСЕЛЯМ, а не по числам постройки:
        // этажи дерева и залы замка — это и есть «воздух над
        // твёрдым», и второй раз выписывать их раскладку значило
        // бы завести копию, которая однажды разойдётся.
        // Сиденье — номер пробы k: место по нему всегда то же, и павший
        // на нём занимает свою долю гарнизона, а не уступает её следующей
        // пробе (иначе на возвращении встал бы полный гарнизон).
        u32 placed = 0, stood = 0;
        for (i32 k = 0; k < 40 && placed < GARRISON_PER_SITE; ++k) {
            const u32 h = world::feat_util::hashXZ(cx * 61 + k, cz * 37 + k,
                                                   worldSeed ^ 0x9A881u);
            const i32 ox = (i32)(h % 9u) - 4;
            const i32 oz = (i32)((h >> 8) % 9u) - 4;
            const i32 y  = ground + 2 + (i32)((h >> 16) %
                                             (u32)std::max(4, top - ground));

            const i32 wx = at.x + ox, wz = at.z + oz;
            if (!blocks.isSolid(rd.at(wx, y - 1, wz))) continue;
            if (rd.at(wx, y, wz)     != world::AIR) continue;
            if (rd.at(wx, y + 1, wz) != world::AIR) continue;

            // Внутри — значит под крышей: если прямо над головой
            // открытое небо, это двор, а не зал.
            bool roofed = false;
            for (i32 up = y + 2; up < world::CHUNK_SIZE_Y && !roofed; ++up)
                if (blocks.isSolid(rd.at(wx, up, wz))) roofed = true;
            if (!roofed) continue;

            if (seatSlain(key, (u32)k)) { ++placed; continue; }

            static const u16 KIND[3] = { MOB_SKELETON, MOB_GOBLIN, MOB_BANDIT };
            const u16 id = KIND[(h >> 24) % 3u];
            const glm::vec3 pos{ (f32)wx + 0.5f, (f32)y, (f32)wz + 0.5f };
            if (const ecs::Entity g = spawnMob(world, reg, id, pos,
                                               content::creatureIdentity(worldSeed, sim::mix64(((u64)h << 8) ^ k)));
                g.valid()) {
                ++placed;
                ++stood;
                ++mobCount_;
                roomOf_[entityKey(g)] = { key, (u8)k };
            }
        }

        if (placed > 0) {
            garrisonPlaced_.insert(key);
            LOGI("Гарнизон подземелья (%d, %d): %u тварей, павших прежде %u", at.x, at.z, stood,
                 placed - stood);
        }
    }
}

void Spawner::updateBosses(world::ChunkManager& world, ecs::Registry& reg,
                           sim::Participants who, u64 worldSeed, f32 dt)
{
    bossTimer_ += dt;
    if (bossTimer_ < 3.0f) return;
    bossTimer_ = 0.f;

    // Супер-чанк каждого участника и восемь соседних: подземелье
    // большое, его центр может лежать в соседней ячейке.
    for (const glm::ivec2 cell : sim::cellsAround(who, (f32)world::SUPER_CHUNK_BLOCKS, 1)) {
        const i32 cx = cell.x, cz = cell.y;
        const u64 key = siteKey(cx, cz);
        if (bossAlive_.count(key) || bossDefeated(key)) continue;

        // Подземелья трёх видов, и обходятся они одним кодом:
        // различаются только тем, где стоит зал.
        //
        // Замок до сих пор в этот список не входил: донжон в
        // семьдесят блоков по стороне стоял пустым, и самое
        // заметное строение в мире было единственным, где никого
        // не было.
        world::DungeonSite site = world::dungeonAt(cx, cz, worldSeed, world.generator());
        // Зал подземелья под землёй — из раскладки (world::dungeonLayout):
        // босс знает свои колонны.
        const bool laidOut = site.exists;
        // Место встречи — от середины: пол зала, зал ствола, двор замка;
        // и два блока запаса, чтобы край не дёргал хозяина туда-обратно.
        constexpr f32 LEASH_SPARE = 2.f;
        f32 leash = (f32)world::DUNGEON_HALL_HALF + LEASH_SPARE;
        if (!site.exists) {
            site = world::treeDungeonAt(cx, cz, worldSeed, &world.generator());
            leash = (f32)world::ChunkManager::TREE_HALL_REACH + LEASH_SPARE;
        }
        if (!site.exists) {
            leash = (f32)world::CASTLE_HALF + LEASH_SPARE;
            const world::CastleSite castle =
                world::castleAt(cx, cz, worldSeed, &world.generator());
            if (castle.exists) {
                site.exists = true;
                // На уровне двора: донжон строится от него вверх.
                site.center = castle.center;
                site.seed = world::feat_util::hashXZ(cx, cz, worldSeed ^ 0xCA57u);
            }
        }
        if (!site.exists) continue;

        // Ждём, пока чанк с залом действительно загрузится:
        // иначе босс провалится сквозь несуществующий пол.
        const glm::vec3 pos{ (f32)site.center.x + 0.5f,
                             (f32)site.center.y + 1.f,
                             (f32)site.center.z + 0.5f };
        if (sim::nearestParticipantDist2(who, pos) > 160.f * 160.f) continue;
        if (!world.findChunk(site.center.x >> 5, site.center.z >> 5)) continue;

        // Пол под залом должен быть твёрдым.
        if (world.getVoxel(site.center.x, site.center.y - 1, site.center.z)
            == world::AIR) continue;

        const u16 bossId = bossForDungeon(site.seed, site.slice);
        if (const ecs::Entity boss = spawnMob(world, reg, bossId, pos); boss.valid()) {
            BossFight bf;
            bf.hall     = { site.center.x, site.center.z };
            bf.floorY   = site.center.y;
            bf.siteSeed = site.seed;
            bf.layout   = laidOut;
            bf.leash    = leash;
            // Профиль встречи — по ключу места и беде ближней деревни.
            const u8 wrath = wrathAt(bf.hall);
            applyBossProfile(bf, content::encounterIdentity(worldSeed, key), wrath);
            reg.add(boss, bf);
            bossAlive_[key] = boss;
            ++mobCount_;
            {
                const BossFight* placed = reg.get<BossFight>(boss);
                LOGI("Босс %s размещён в подземелье (%d, %d), профиль %d%s",
                     mobRegistry().get(bossId).name, site.center.x, site.center.z,
                     placed ? placed->profile : -1, placed && placed->wrath ? ", злой" : "");
            }
        }
    }
}

void Spawner::updateAmbushes(world::ChunkManager& world, ecs::Registry& reg,
                             const glm::vec3& playerPos, u64 worldSeed)
{
    // Четверо: трое — это стычка, шестеро — это уже бой, которого
    // игрок первого уровня не переживёт нигде.
    constexpr u32 AMBUSH_SIZE = 4;
    constexpr f32 TRIGGER     = 14.f;

    const i32 sc0x = (i32)std::floor(playerPos.x / 256.f);
    const i32 sc0z = (i32)std::floor(playerPos.z / 256.f);

    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            const i32 sx = sc0x + dx, sz = sc0z + dz;
            const world::VillageSite a = world::villageAt(
                sx, sz, worldSeed, &world.generator());
            if (!a.exists) continue;

            // Те же отрезки, что кладёт applyRoads: на восток и на юг.
            const world::VillageSite ends[2] = {
                world::villageAt(sx + 1, sz, worldSeed, &world.generator()),
                world::villageAt(sx, sz + 1, worldSeed, &world.generator()),
            };
            for (u32 side = 0; side < 2; ++side) {
                const world::VillageSite& b = ends[side];
                if (!b.exists) continue;

                const u64 key = ((u64)(u32)sx << 40) ^ ((u64)(u32)sz << 16) ^ side;
                if (std::find(sprung_.begin(), sprung_.end(), key) != sprung_.end())
                    continue;

                // Место засады — не ровно середина: середину видно
                // с обоих концов, а засаду ставят там, где дорога
                // уже отошла от деревни.
                const u32 h = (u32)(key * 0x9E3779B1u);
                const f32 t = 0.35f + (f32)(h & 0xFF) / 255.f * 0.30f;
                const glm::vec2 A{ (f32)a.center.x, (f32)a.center.z };
                const glm::vec2 B{ (f32)b.center.x, (f32)b.center.z };
                const glm::vec2 P = A + (B - A) * t;

                const f32 ddx = P.x - playerPos.x, ddz = P.y - playerPos.z;
                if (ddx * ddx + ddz * ddz > TRIGGER * TRIGGER) continue;

                // Сработала — выставляем разом и вокруг.
                u32 placed = 0;
                for (u32 i = 0; i < AMBUSH_SIZE; ++i) {
                    const f32 ang = (f32)i / (f32)AMBUSH_SIZE * 6.28318f;
                    const i32 bx = (i32)(playerPos.x + std::cos(ang) * 7.f);
                    const i32 bz = (i32)(playerPos.z + std::sin(ang) * 7.f);
                    if (!world.findChunk(bx >> 5, bz >> 5)) continue;
                    // Земля после рек; над водой засаде не стоять (место
                    // над зеркалом выше дна).
                    const i32 gy = world.generator().groundHeight(bx, bz);
                    if (world.generator().standHeight(bx, bz) > gy ||
                        world.getVoxel(bx, gy - 1, bz) == world::AIR) continue;

                    const u16 id = ((h >> (i * 2)) & 1) ? MOB_GOBLIN : MOB_SKELETON;
                    const glm::vec3 at{ (f32)bx + 0.5f, (f32)gy, (f32)bz + 0.5f };
                    if (spawnMob(world, reg, id, at,
                                 content::creatureIdentity(worldSeed, sim::mix64(key ^ ((u64)i << 56)))).valid()) {
                        ++mobCount_;
                        ++placed;
                    }
                }
                // Засада считается сработавшей, только если из неё
                // кто-то вышел: иначе она сгорела бы впустую на
                // незагруженных чанках.
                if (placed > 0) sprung_.push_back(key);
            }
        }
}

bool Spawner::bossDefeated(u64 key) const {
    return std::binary_search(bossDefeated_.begin(), bossDefeated_.end(), key);
}

u64 Spawner::raidKey(const glm::ivec3& center) {
    // Своё пространство ключей: с засадами (супер-чанк и сторона дороги)
    // нападение не совпадёт.
    return sim::mix64(0x5241494445ull ^ ((u64)(u32)center.x << 32) ^ (u32)center.z);
}

bool Spawner::raidHappened(u64 worldSeed) const {
    if (!raid_.empty()) return true;
    const world::SliceSite& v = world::slicePlan(worldSeed).at(world::SliceRole::StartVillage);
    if (!v.exists) return false;
    return std::find(sprung_.begin(), sprung_.end(), raidKey(v.center)) != sprung_.end();
}

u32 Spawner::raidAlive(ecs::Registry& reg) const {
    u32 n = 0;
    for (ecs::Entity e : raid_) {
        if (!reg.alive(e)) continue;
        const auto* h = reg.get<ecs::Health>(e);
        if (h && h->current > 0.f) ++n;
    }
    return n;
}

void Spawner::watchRaid(ecs::Registry& reg) {
    if (raid_.empty()) return;
    // Павший — у кого кончилось здоровье: тело лежит ещё полторы
    // секунды (mobs::updateMobs), и каждый такт его видно. Пропавший
    // из реестра, не павши, ушёл: деспавн вдали от всех участников,
    // упал за мир. Ушедший нападения не отбивает.
    std::erase_if(raid_, [&](ecs::Entity e) {
        if (!reg.alive(e)) { ++raidLeft_; return true; }
        const auto* h = reg.get<ecs::Health>(e);
        const auto* a = reg.get<ecs::AIAgent>(e);
        return (h && h->current <= 0.f) || (a && a->state == ecs::AIAgent::Dead);
    });
    if (!raid_.empty()) return;
    if (raidLeft_ > 0) {
        // Ушла хоть одна, не павши, — не отбито: ключ цел, и при
        // следующем подходе деревня снова в беде, всей стаей. Отбито —
        // только когда пали все (решение автора 12 октября 2026): иначе
        // победой считалась бы стая, которой дали уйти.
        LOGI("Деревня в беде: ушло тварей %u — нападение не отбито", raidLeft_);
        raidLeft_ = 0;
        return;
    }
    sprung_.push_back(raidSite_);
    raidEnded_ = true;
    LOGI("Деревня в беде: нападение отбито");
}

void Spawner::updateRaid(world::ChunkManager& world, ecs::Registry& reg,
                         sim::Participants who, u64 worldSeed)
{
    // Идёт — ждём, пока стража и участники перебьют тварей; досмотр —
    // watchRaid, каждый такт.
    if (!raid_.empty()) return;
    const world::SliceSite& v = world::slicePlan(worldSeed).at(world::SliceRole::StartVillage);
    if (!v.exists) return;
    const u64 key = raidKey(v.center);
    if (std::find(sprung_.begin(), sprung_.end(), key) != sprung_.end()) return;

    const glm::vec2 c{ (f32)v.center.x + 0.5f, (f32)v.center.z + 0.5f };
    for (const sim::ParticipantView& p : who) {
        const glm::vec2 d{ p.position.x - c.x, p.position.z - c.y };
        const f32 dist = glm::length(d);
        if (dist > RAID_TRIGGER || dist < RAID_EDGE + 4.f) continue;

        // Твари — у околицы, между участником и деревней: он видит, на
        // кого они идут, и стража выходит им навстречу.
        const glm::vec2 at2 = c + d / dist * RAID_EDGE;
        const i32 bx = (i32)std::floor(at2.x), bz = (i32)std::floor(at2.y);
        if (!world.findChunk(bx >> 5, bz >> 5)) return;
        // Где встанут (standHeight): земля после рек, над водой — на её
        // зеркале, а не на дне.
        const i32 gy = world.generator().standHeight(bx, bz);
        std::vector<ecs::Entity> placed;
        const u32 n = spawnGroup(world, reg, MOB_WOLF,
                                 glm::vec3((f32)bx + 0.5f, (f32)gy, (f32)bz + 0.5f),
                                 sim::mix64(key ^ worldSeed), RAID_SIZE,
                                 maxMobsTotal() > mobCount_ ? maxMobsTotal() - mobCount_ : 0u,
                                 who, 6.f, &placed);
        // Нападение считается начатым, только если из него кто-то
        // вышел: как и у засады.
        if (n == 0) return;
        mobCount_ += n;
        raid_ = std::move(placed);
        // Ключ сгорает, когда нападение отбито (watchRaid), а не здесь:
        // ушедшие не павшими твари его не отбивают, и сохранение посреди
        // нападения его не уносит.
        raidSite_ = key;
        raidLeft_ = 0;
        LOGI("Деревня в беде: у околицы (%d, %d) — тварей %u", bx, bz, n);
        return;
    }
}

std::vector<u64> Spawner::sprungKeys() const {
    std::vector<u64> keys = sprung_;
    std::sort(keys.begin(), keys.end());
    return keys;
}

void Spawner::setSprungKeys(std::vector<u64> keys) {
    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    sprung_ = std::move(keys);
    raid_.clear();
    raidLeft_ = 0;
    raidEnded_  = false;
}

namespace {
/// Жив ли тварь гарнизона: есть в реестре, не пала, здоровье не на нуле.
/// Тело павшего лежит ещё полторы секунды — оно уже не живой.
bool garrisonLiving(const ecs::Registry& reg, u64 entityKey) {
    auto& r = const_cast<ecs::Registry&>(reg);
    const ecs::Entity e{ (u32)(entityKey & 0xFFFFFFFFu), (u32)(entityKey >> 32) };
    if (!r.alive(e)) return false;
    if (const auto* a = r.get<ecs::AIAgent>(e); a && a->state == ecs::AIAgent::Dead) return false;
    const auto* hp = r.get<ecs::Health>(e);
    return !hp || hp->current > 0.f;
}
} // namespace

std::vector<u64> Spawner::clearedGarrisons(const ecs::Registry& reg) const {
    std::vector<u64> out;
    for (const u64 place : garrisonPlaced_) {
        const bool someone = std::any_of(roomOf_.begin(), roomOf_.end(), [&](const auto& kv) {
            return kv.second.place == place && garrisonLiving(reg, kv.first);
        });
        if (!someone) out.push_back(place);
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::pair<u64, u64>> Spawner::slainGarrisonSeats(const ecs::Registry& reg) const {
    std::unordered_map<u64, u64> all = slainSeats_;
    // Павшие, ещё не записанные (тело лежит, обход не дошёл), — тоже.
    for (const auto& kv : roomOf_)
        if (!garrisonLiving(reg, kv.first)) all[kv.second.place] |= 1ull << kv.second.seat;
    std::vector<std::pair<u64, u64>> out;
    for (const auto& kv : all)
        if (kv.second) out.push_back(kv);
    std::sort(out.begin(), out.end());
    return out;
}

void Spawner::recordFallen(const ecs::Registry& reg) {
    std::erase_if(roomOf_, [&](const auto& kv) {
        if (garrisonLiving(reg, kv.first)) return false;
        slainSeats_[kv.second.place] |= 1ull << kv.second.seat;
        return true;
    });
}

void Spawner::setGarrisons(std::vector<u64> cleared, const std::vector<std::pair<u64, u64>>& slain) {
    // Загрузка — в новый сеанс: у свежего спавнера гарнизонов нет. Живой
    // гарнизон здесь — загрузка поверх живого мира, которой у игры нет
    // (Engine::doLoad); сказать в журнал, а не сверять молча.
    if (!roomOf_.empty())
        LOGE("гарнизоны: сохранение ложится на спавнер с живым гарнизоном (%zu) — "
             "загрузка идёт не новым сеансом", roomOf_.size());
    garrisonPlaced_.clear();
    garrisonPlaced_.insert(cleared.begin(), cleared.end());
    slainSeats_.clear();
    for (const auto& [place, mask] : slain)
        if (mask) slainSeats_[place] = mask;
}

void Spawner::setDefeatedBosses(std::vector<u64> keys) {
    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    bossDefeated_ = std::move(keys);
}

void Spawner::watchBosses(world::ChunkManager& world, ecs::Registry& reg) {
    // Каждый кадр: смерть длится полторы секунды до удаления тела, и
    // таймер расстановки (раз в три секунды) её бы пропускал.
    for (auto it = bossAlive_.begin(); it != bossAlive_.end();) {
        const ecs::Entity e = it->second;
        const auto* agent = reg.alive(e) ? reg.get<ecs::AIAgent>(e) : nullptr;
        if (agent && agent->state == ecs::AIAgent::Dead) {
            const auto pos = std::lower_bound(bossDefeated_.begin(), bossDefeated_.end(), it->first);
            if (pos == bossDefeated_.end() || *pos != it->first)
                bossDefeated_.insert(pos, it->first);
            // След в мире (ROADMAP 3.2.10): лава канав зала остывает —
            // правкой мира, как колонна под тараном, и остаётся
            // остывшей после загрузки.
            if (const auto* bf = reg.get<BossFight>(e)) {
                if (bf->layout) {
                    const world::DungeonLayout L = world::dungeonLayout(bf->hall.x, bf->hall.y, bf->siteSeed);
                    glm::ivec2 trench[world::DUNGEON_TRENCH_CELLS];
                    const u32 n = world::dungeonHallTrench(L, trench);
                    u32 cooled = 0;
                    for (u32 k = 0; k < n; ++k) {
                        const glm::ivec2 c = trench[k];
                        if (world.getVoxel(c.x, L.floorY - 1, c.y) != world::LAVA) continue;
                        world.setVoxel(c.x, L.floorY - 1, c.y, world::BASALT);
                        ++cooled;
                    }
                    LOGI("Зал (%d, %d): хозяин пал, лава канав остыла (%u)", bf->hall.x, bf->hall.y, cooled);
                }
                SlainBoss sb;
                sb.hall = bf->hall;
                sb.siteKey = it->first;
                if (const auto* se = reg.get<combat::StatusEffects>(e); se && se->lastAttacker != 0)
                    sb.by = reg.stableId(reg.fromId(se->lastAttacker));
                slain_.push_back(sb);
            }
            it = bossAlive_.erase(it);
        } else if (!agent) {
            it = bossAlive_.erase(it);
        } else {
            ++it;
        }
    }
}

u32 spawnGroup(world::ChunkManager& world,
               ecs::Registry& reg,
               u16 mobId,
               const glm::vec3& pos,
               u64 groupIdentity,
               u32 count,
               u32 room,
               sim::Participants who,
               f32 minDist,
               std::vector<ecs::Entity>* placedOut,
               const std::function<bool(const glm::vec3&)>& admit)
{
    count = std::min({ count, (u32)GROUP_MAX, room });
    if (count == 0) return 0;
    if (count == 1) {
        if (admit && !admit(pos)) return 0;
        const ecs::Entity e = spawnMob(world, reg, mobId, pos, groupIdentity);
        if (e.valid() && placedOut) placedOut->push_back(e);
        return e.valid() ? 1u : 0u;
    }

    u32 placed = 0;
    for (u32 i = 0; i < count; ++i) {
        // Первая — в точке, остальные — на кольце в два-три блока:
        // стая стоит вместе, но не в одной клетке.
        glm::vec3 at = pos;
        if (i > 0) {
            const u64 k = content::aspectOf(groupIdentity, content::RAND_ID_GROUP_SPOT, i);
            const f32 ang = sim::rangeOf(sim::subKey(k, 0), 0.f, 6.28318f);
            const f32 r   = sim::rangeOf(sim::subKey(k, 1), 2.f, 3.f);
            at += glm::vec3(std::cos(ang) * r, 0.f, std::sin(ang) * r);
        }
        if (i > 0 && minDist > 0.f &&
            sim::nearestParticipantDist2(who, glm::vec3(at.x, 0.f, at.z)) < minDist * minDist)
            continue;
        if (admit && !admit(at)) continue;
        const u64 identity = i == 0 ? groupIdentity
                                    : content::identityKey(groupIdentity, content::ID_CREATURE, i);
        const ecs::Entity e = spawnMob(world, reg, mobId, at, identity);
        if (!e.valid()) continue;
        if (placedOut) placedOut->push_back(e);
        if (auto* tag = reg.get<MobTag>(e)) {
            tag->group  = groupIdentity;
            tag->member = (u8)i;
            tag->role   = groupRoleFor(groupIdentity, i);
        }
        ++placed;
    }
    return placed;
}

void Spawner::raiseBossHelpers(world::ChunkManager& world, ecs::Registry& reg, u64 worldSeed) {
    for (const auto& [key, boss] : bossAlive_) {
        auto* bf = reg.get<BossFight>(boss);
        if (!bf || bf->helpersDue == 0 || bf->helperMob == MOB_NONE) continue;
        // Встают у колонн по углам зала — из костей у их подножия.
        constexpr i32 R = world::DUNGEON_HALL_RING;
        constexpr i32 SPOT[4][2] = { { R, 0 }, { -R, 0 }, { 0, R }, { 0, -R } };
        world::VoxelReader rd(world);
        const auto& blocks = world::blocks();
        u32 raised = 0;
        for (u32 k = 0; k < 4 && raised < bf->helpersDue; ++k) {
            const i32 x = bf->hall.x + SPOT[k][0], z = bf->hall.y + SPOT[k][1], y = bf->floorY;
            if (!blocks.isSolid(rd.at(x, y - 1, z)) || rd.at(x, y, z) != world::AIR ||
                rd.at(x, y + 1, z) != world::AIR)
                continue;
            const glm::vec3 pos{ (f32)x + 0.5f, (f32)y, (f32)z + 0.5f };
            const u64 who64 = sim::mix64(key ^ ((u64)(k + 1) << 52));
            if (const ecs::Entity h = spawnMob(world, reg, bf->helperMob, pos,
                                               content::creatureIdentity(worldSeed, who64));
                h.valid()) {
                // Помощники — часть встречи, а встреча выверена: сила 1,
                // как у хозяина, где бы ни стоял зал (LOOP-006).
                if (auto* t = reg.get<MobTag>(h)) t->power = 1.f;
                if (auto* hh = reg.get<ecs::Health>(h)) {
                    const f32 full = mobRegistry().get(bf->helperMob).maxHealth;
                    *hh = ecs::Health{ full, full, 0.f, 0.f };
                }
                world::burst(reg, world::blockBreakBurstOf({ x, y, z }, world::GRAVEL));
                ++raised;
                ++mobCount_;
            }
        }
        LOGI("Хозяин зала поднял помощников: %u", raised);
        bf->helpersDue = 0;
    }
}

void Spawner::vacate(u64 key, bool rest) {
    const auto it = homeOf_.find(key);
    if (it == homeOf_.end()) return;
    // Счёт чанка мог быть уже забыт (никого рядом): тогда и отдыхать
    // нечему.
    if (const auto pl = places_.find(it->second.chunk); pl != places_.end()) {
        Places& p = pl->second;
        const u8 k = it->second.kind;
        if (p.alive[k] > 0) --p.alive[k];
        if (rest && p.resting[k] < 255) ++p.resting[k];
    }
    homeOf_.erase(it);
}

void Spawner::watchPlaces(ecs::Registry& reg, const world::DayCycle& day) {
    // Павшая тварь — место отдыхает: тело ещё лежит, но живых в чанке
    // уже на одну меньше.
    std::vector<u64> gone;
    for (const auto& kv : homeOf_) {
        const ecs::Entity e{ (u32)(kv.first & 0xFFFFFFFFu), (u32)(kv.first >> 32) };
        if (!reg.alive(e) || reg.has<combat::Slain>(e)) gone.push_back(kv.first);
    }
    for (const u64 k : gone) vacate(k, true);
    // Смена дня и ночи — отдохнувшие места свободны.
    const i8 night = day.isNight() ? 1 : 0;
    if (nightWas_ >= 0 && night != nightWas_)
        for (auto& kv : places_) kv.second.resting[0] = kv.second.resting[1] = 0;
    nightWas_ = night;
}

void Spawner::update(world::ChunkManager& world,
                     ecs::Registry& reg,
                     sim::Participants who,
                     const world::DayCycle& day,
                     u64 worldSeed,
                     f32 dt)
{
    watchPlaces(reg, day);
    watchBosses(world, reg);
    raiseBossHelpers(world, reg, worldSeed);
    watchRaid(reg);
    updateBosses(world, reg, who, worldSeed, dt);
    updateGarrison(world, reg, who, worldSeed, dt);

    mobCount_ = (u32)reg.pool<MobTag>().size();

    spawnTimer_ += dt;
    if (spawnTimer_ >= 0.5f && mobCount_ < maxMobsTotal() && !who.empty()) {
        spawnTimer_ = 0.f;
        const bool night = day.isNight();

        // Вокруг кого на этот раз: участники по очереди. Предел тварей
        // общий, и так ни один участник не остаётся в пустом мире,
        // пока рядом с другим набирается толпа.
        const sim::ParticipantView& around = who[spawnTurn_++ % who.size()];
        const glm::vec3 playerPos = around.position;
        // Куда ставить — решение участника, вокруг которого ставим;
        // где в чанке и кого — решение самого чанка. Всё в этом такте.
        const u64 chunkPick = sim::randomKey(worldSeed, content::RAND_SPAWN_CHUNK,
                                             reg.stableId(around.entity), reg.sim().tick);
        const i32 pcx = (i32)std::floor(playerPos.x / world::CHUNK_SIZE);
        const i32 pcz = (i32)std::floor(playerPos.z / world::CHUNK_SIZE);

        for (u32 attempt = 0; attempt < 6; ++attempt) {
            const u64 ak = sim::subKey(chunkPick, attempt);
            const i32 dx = (i32)sim::belowOf(sim::subKey(ak, 0), 2 * SPAWN_PICK_CHUNKS + 1) - SPAWN_PICK_CHUNKS;
            const i32 dz = (i32)sim::belowOf(sim::subKey(ak, 1), 2 * SPAWN_PICK_CHUNKS + 1) - SPAWN_PICK_CHUNKS;
            const i32 cx = pcx + dx;
            const i32 cz = pcz + dz;

            world::ChunkCoord ck{ cx, cz };
            // Предел на чанк здесь общий; логово поднимает его ниже,
            // когда уже известно, что точка в него попала, а род места —
            // когда известна тварь.
            if (const auto pl = places_.find(ck); pl != places_.end() &&
                pl->second.taken(0) >= perChunkCap(true) && pl->second.taken(1) >= perChunkCap(true))
                continue;

            i32 sx = 0, sy = 0, sz = 0;
            if (!findSpawnSpot(world, cx, cz,
                               sim::randomKey(worldSeed, content::RAND_SPAWN_SPOT,
                                              chunkKey(cx, cz), reg.sim().tick, attempt),
                               sx, sy, sz)) continue;

            // Не дальше круга от того, вокруг кого ставим, и не ближе
            // края ни к одному участнику: у другого на глазах тварь
            // из воздуха не появляется.
            const f32 ddx = (f32)sx - playerPos.x;
            const f32 ddz = (f32)sz - playerPos.z;
            const f32 dd  = std::sqrt(ddx * ddx + ddz * ddz);
            if (dd > spawnRadius()) continue;
            if (sim::nearestParticipantDist2(who, glm::vec3((f32)sx, 0.f, (f32)sz))
                < SPAWN_RADIUS_MIN * SPAWN_RADIUS_MIN) continue;

            // Освещённость точки: при ярком свете враждебные мобы
            // не появляются даже ночью в закрытом помещении наоборот.
            const f32 light = lightAt(world, day, sx, sy, sz);
            const bool dark = light < 0.35f;

            // Логово: область, где таблица биома не действует вовсе.
            //
            // Обычный спавн ровен — волк и скелет встречаются везде
            // поровну, и идти куда-то за кем-то конкретным незачем. В
            // логове водится ровно один вид, и водится он днём тоже:
            // иначе логово днём — это просто поле.
            const world::LairSite lair = world::lairCovering(
                sx, sz, worldSeed, &world.generator());

            // Чёрный лес — такая же земля без дневной передышки, как
            // логово: нечисть там водится и при солнце.
            const bool blight =
                world.generator().biomeAt(sx, sz) == world::Blight;

            const u64 kindKey = sim::randomKey(worldSeed, content::RAND_SPAWN_KIND,
                                               chunkKey(cx, cz), reg.sim().tick, attempt);
            const u32 rv = (u32)kindKey;
            const u16 id = lair.exists
                ? lairMobId(lair.kind)
                : mobIdForBiome(world.generator().biomeAt(sx, sz),
                                night || dark, rv);
            if (id == MOB_NONE) continue;

            const MobDef& def = mobRegistry().get(id);
            if (def.isBoss) continue;   // боссов ставит только updateBosses
            // Дневные твари ставятся и при солнце: они не нежить,
            // и прятаться от света им незачем.
            if (def.hostile && !def.dayActive &&
                !dark && !night && !lair.exists && !blight) continue;

            // Густота: в логове зверья больше, чем в чистом поле, —
            // иначе «область, где водится волк» ничем не отличается
            // от поля, по которому изредка пробегает волк.
            // Мирные и враждебные — каждые в свои места (COMBAT-001).
            const u8 kind = def.hostile ? 1 : 0;
            const u32 cap = perChunkCap(lair.exists || blight);
            if (places_[ck].taken(kind) >= cap) continue;

            const glm::vec3 pos { (f32)sx + 0.5f, (f32)sy, (f32)sz + 0.5f };
            // Особь — по ключу решения о её появлении: тот же чанк, тот
            // же такт, та же попытка — та же особь с тем же архетипом.
            // Стайный вид появляется группой (шаг 5): размер — по ключу
            // группы, в пределах чанка и общего предела.
            const u64 groupId = content::creatureIdentity(worldSeed, kindKey);
            const u32 size = def.packMax > 1
                ? (u32)sim::betweenOf(content::aspectOf(groupId, content::RAND_ID_GROUP_SIZE),
                                      def.packMin, def.packMax)
                : 1u;
            const u32 room = std::min(cap - places_[ck].taken(kind), maxMobsTotal() - mobCount_);
            std::vector<ecs::Entity> placed;
            // Член стаи у края встаёт в соседнем чанке — и в счёт его
            // предела: прежде место считалось только у чанка первой
            // особи, и полный соседний чанк получал сверх предела.
            std::unordered_map<world::ChunkCoord, u32, world::ChunkCoordHash> mine;
            auto admit = [&](const glm::vec3& at) {
                const world::ChunkCoord c{ (i32)std::floor(at.x / world::CHUNK_SIZE),
                                           (i32)std::floor(at.z / world::CHUNK_SIZE) };
                u32& n = mine[c];
                if (places_[c].taken(kind) + n >= cap) return false;
                ++n;
                return true;
            };
            if (const u32 n = spawnGroup(world, reg, id, pos, groupId, size, room,
                                         who, SPAWN_RADIUS_MIN, &placed, admit); n > 0) {
                // Каждый — в счёт своего чанка: член стаи у края стоит
                // уже в соседнем. Чанк появления — дом твари: её место
                // там, куда бы она ни ушла.
                for (const ecs::Entity m : placed)
                    if (const auto* mtf = reg.get<ecs::Transform>(m)) {
                        const world::ChunkCoord c{
                            (i32)std::floor(mtf->position.x / world::CHUNK_SIZE),
                            (i32)std::floor(mtf->position.z / world::CHUNK_SIZE) };
                        ++places_[c].alive[kind];
                        homeOf_[entityKey(m)] = Home{ c, kind };
                    }
                mobCount_ += n;
                break;
            }
        }
    }

    // ---- Засады ----
    //
    // Раз в полсекунды: чаще незачем, а реже — и игрок успеет
    // пройти место засады насквозь.
    ambushTimer_ += dt;
    if (ambushTimer_ >= 0.5f) {
        ambushTimer_ = 0.f;
        for (const sim::ParticipantView& p : who)
            updateAmbushes(world, reg, p.position, worldSeed);
        updateRaid(world, reg, who, worldSeed);
    }

    despawnTimer_ += dt;
    if (despawnTimer_ >= 2.0f) {
        despawnTimer_ = 0.f;

        // Павшие гарнизона — в память места до деспавна: тело, оставшееся
        // далеко позади, — павший, а не ушедший.
        recordFallen(reg);

        std::vector<ecs::Entity> toRemove;
        auto& pool = reg.pool<MobAI>();
        // Босс живёт в своём подземелье независимо от того, где игрок:
        // уходить и возвращаться, чтобы сбросить бой, нельзя.
        for (usize i = 0; i < pool.size(); ++i) {
            const ecs::Entity e = pool.entityAt((u32)i);
            if (const auto* t = reg.get<MobTag>(e); t && mobRegistry().get(t->id).isBoss) continue;
            auto* tf = reg.get<ecs::Transform>(e);
            if (!tf) continue;

            // Уходит тот, кто далеко от всех участников. Гарнизон — по
            // своему кругу, без тумблера «Шире живой мир»: иначе тумблер
            // решал бы, останутся ли недобитые в замке до возвращения
            // (DECISIONS.md, Р23; проверяющий, 16 октября 2026).
            const f32 r = roomOf_.count(entityKey(e)) ? DESPAWN_RADIUS : despawnRadius();
            if (sim::nearestParticipantDist2(who, tf->position) > r * r)
                toRemove.push_back(e);
        }
        for (auto e : toRemove) {
            // Гарнизон комнаты или постройки ушёл, а не пал: место
            // поставит его снова, когда участник вернётся, — но только
            // когда ушёл последний живой из него, иначе второй гарнизон
            // встал бы поверх оставшихся.
            if (const auto it = roomOf_.find(entityKey(e)); it != roomOf_.end()) {
                const u64 place = it->second.place;
                roomOf_.erase(it);
                const bool others = std::any_of(roomOf_.begin(), roomOf_.end(), [&](const auto& kv) {
                    return kv.second.place == place &&
                           reg.alive(ecs::Entity{ (u32)(kv.first & 0xFFFFFFFFu), (u32)(kv.first >> 32) });
                });
                if (!others) garrisonPlaced_.erase(place);
            }
            // Ушедшая тварь обычного появления освобождает место сразу
            // (COMBAT-001, уточнение автора): с «Шире живой мир» она жила
            // бы дальше, без него вернувшийся застал бы на её месте новую
            // — число тварей вокруг от тумблера не зависит (Р23). За
            // свежими после боя не вернуться: места павших отдыхают.
            vacate(entityKey(e), false);
            reg.destroy(e);
        }
        // Павших из гарнизона — в память места: их комната помечена и
        // остаётся, а на возвращении они не встанут.
        recordFallen(reg);

        // Счёт по чанкам забывается там, где нет никого: дальше десяти
        // чанков от всех участников. Отдыхающие места — нет: перебитое
        // ждёт смены дня и ночи, как бы далеко ни ушёл участник, а ту
        // запись и так обнуляет каждая смена (проверяющий, 31 октября
        // 2026).
        std::erase_if(places_, [&](auto& kv) {
            if (kv.second.resting[0] > 0 || kv.second.resting[1] > 0) return false;
            const glm::vec3 c{ ((f32)kv.first.x + 0.5f) * (f32)world::CHUNK_SIZE, 0.f,
                               ((f32)kv.first.z + 0.5f) * (f32)world::CHUNK_SIZE };
            const f32 far = (f32)COUNT_FORGET_CHUNKS * (f32)world::CHUNK_SIZE;
            return sim::nearestParticipantDist2(who, c) > far * far;
        });
    }
}

} // namespace mobs
