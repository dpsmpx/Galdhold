/**
 * @file crafting_station.cpp
 * @brief Крафт: рецепты, станции, проверка требований.
 */
#include "crafting_station.h"
#include "../ecs/components.h"
#include "../world/chunk_manager.h"
#include "../core/log.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace crafting {

using namespace ecs;

namespace {

// Тот же хэш, что в features.cpp / npc_spawner.cpp.
u32 hashXZ(i32 x, i32 z, u64 seed) {
    u64 h = (u64)(u32)x * 0x9E3779B97F4A7C15ULL;
    h ^= (u64)(u32)z * 0xC4CEB9FE1A85EC53ULL;
    h ^= seed;
    h ^= h >> 33; h *= 0xFF51AFD7ED558CCDULL;
    h ^= h >> 33;
    return (u32)h;
}

// Возвращает true, если super-chunk — деревня.
bool isVillage(i32 sx, i32 sz, u64 worldSeed) {
    u32 h = hashXZ(sx, sz, worldSeed ^ 0x517);
    u32 sel = h & 0xFF;
    return sel < 51;   // см. features::structs::layoutFor
}

struct StationSpec {
    StationType type;
    glm::vec3   pos;
};

bool generateVillageStations(world::ChunkManager& world,
                             i32 sx, i32 sz, u64 worldSeed,
                             std::vector<StationSpec>& out)
{
    if (!isVillage(sx, sz, worldSeed)) return false;

    const u32 h = hashXZ(sx, sz, worldSeed ^ 0x517);
    const i32 baseX = sx * 256;
    const i32 baseZ = sz * 256;
    const i32 ox = (i32)((h >> 8) & 0x3F);
    const i32 oz = (i32)((h >> 14) & 0x3F);
    const i32 cx = baseX + ox + 32;
    const i32 cz = baseZ + oz + 32;

    out.clear();

    auto place = [&](StationType t, f32 dx, f32 dz) {
        StationSpec s;
        s.type = t;
        i32 px = cx + (i32)dx;
        i32 pz = cz + (i32)dz;
        i32 py = world.generator().surfaceHeight(px, pz);
        s.pos = { (f32)px + 0.5f, (f32)py + 0.2f, (f32)pz + 0.5f };
        out.push_back(s);
    };

    // Верстак — рядом с центром
    place(StationType::Workbench,  8.f,  8.f);

    // Наковальня — у кузнеца (который в (-5, -3))
    place(StationType::Anvil,     -7.f, -3.f);

    // Алхимический стол — у лекаря (который в (5, 5))
    place(StationType::Alchemy,    7.f,  5.f);

    // В больших деревнях — второй верстак
    if ((h >> 24) & 1) {
        place(StationType::Workbench, -8.f, 7.f);
    }
    return true;
}

} // namespace

void StationSpawner::update(ecs::Registry& reg,
                            world::ChunkManager& world,
                            sim::Participants who,
                            u64 worldSeed,
                            f32 dt)
{
    dt = std::clamp(dt, 0.f, 0.25f);
    spawnTimer_ += dt;
    despawnTimer_ += dt;

    // ---- Спавн ----
    if (spawnTimer_ >= 0.75f) {
        spawnTimer_ = 0.f;

        // Деревни вокруг всех участников, каждая по разу.
        for (const glm::ivec2 cell : sim::cellsAround(who, (f32)SUPER_BLOCKS, 2)) {
            const i32 sx = cell.x;
            const i32 sz = cell.y;

            // Уже заспавнены?
            bool anyExists = false;
            {
                auto& pool = reg.pool<CraftingStation>();
                for (usize i = 0; i < pool.size(); ++i) {
                    ecs::Entity e = pool.entityAt((u32)i);
                    auto* tf = reg.get<Transform>(e);
                    if (!tf) continue;
                    i32 nSx = (i32)std::floor(tf->position.x / (f32)SUPER_BLOCKS);
                    i32 nSz = (i32)std::floor(tf->position.z / (f32)SUPER_BLOCKS);
                    if (nSx == sx && nSz == sz) {
                        anyExists = true;
                        break;
                    }
                }
            }
            if (anyExists) continue;

            std::vector<StationSpec> specs;
            if (!generateVillageStations(world, sx, sz, worldSeed, specs)) continue;

            // Не спавним те, до которых далеко всем.
            if (specs.empty() ||
                sim::nearestParticipantDist2(who, specs[0].pos) > SPAWN_DIST * SPAWN_DIST)
                continue;

            for (const auto& spec : specs) {
                ecs::Entity e = reg.create();

                Transform tf;
                tf.position = spec.pos;
                reg.add(e, tf);

                CraftingStation st;
                st.type = spec.type;
                switch (st.type) {
                    case StationType::Workbench:
                        st.colorRGBA = 0xB08040FF;
                        break;
                    case StationType::Anvil:
                        st.colorRGBA = 0x404040FF;
                        break;
                    case StationType::Alchemy:
                        st.colorRGBA = 0x9040C0FF;
                        break;
                    default: break;
                }
                reg.add(e, st);

                Collider col;
                col.halfExtents = glm::vec3(st.sizeX * 0.5f,
                                            st.sizeY * 0.5f,
                                            st.sizeZ * 0.5f);
                reg.add(e, col);

                reg.add(e, Kind{ EntityKind::Structure });

                ++activeCount_;
            }
        }
    }

    // ---- Деспавн ----
    if (despawnTimer_ >= 2.0f) {
        despawnTimer_ = 0.f;

        std::vector<ecs::Entity> toRemove;
        auto& pool = reg.pool<CraftingStation>();
        for (usize i = 0; i < pool.size(); ++i) {
            ecs::Entity e = pool.entityAt((u32)i);
            auto* tf = reg.get<Transform>(e);
            if (!tf) continue;
            // Уходит то, что далеко от всех участников.
            if (sim::nearestParticipantDist2(who, tf->position) > DESPAWN_DIST * DESPAWN_DIST)
                toRemove.push_back(e);
        }
        for (auto e : toRemove) {
            reg.destroy(e);
            if (activeCount_ > 0) --activeCount_;
        }
    }
}

} // namespace crafting