/**
 * @file scene.cpp
 * @brief Презентация: сцена — отдельный мир и площадки показа.
 */
#include "scene.h"
#include "../world/chunk.h"
#include "../world/chunk_manager.h"
#include "../world/block_types.h"
#include "../world/features.h"
#include "../world/hydrology.h"
#include "../world/terrain.h"
#include "../items/item_def.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace present {

const u16 BENCH_ITEMS[] = {
    items::ITEM_FLINT_PICKAXE, items::ITEM_STONE_PICKAXE, items::ITEM_IRON_PICKAXE,
    items::ITEM_STONE_AXE,     items::ITEM_IRON_SHOVEL,   items::ITEM_IRON_SWORD,
    items::ITEM_HUNTING_BOW,   items::ITEM_FIRE_STAFF,    items::ITEM_POTION_HEALTH_SMALL,
    items::ITEM_POTION_MANA_SMALL, items::ITEM_APPLE,     items::ITEM_BREAD,
    items::ITEM_GOLD_INGOT,
};
const u32 BENCH_COUNT = (u32)(sizeof(BENCH_ITEMS) / sizeof(BENCH_ITEMS[0]));

// ============================================================
// Место стола предметов
// ============================================================

BenchSite findBenchSite(const world::TerrainGenerator& terrain) {
    using namespace world;
    // Свободно ли место стола с левым концом (x0, z): ни постройки, ни
    // дороги во всём прямоугольнике с запасом (buildingNear — тот же
    // вопрос, каким растения обходят постройки), земля ровная — в
    // блоке от высоты у левого конца, — и сухая.
    auto fits = [&](i32 x0, i32 z, i32& y) {
        const i32 g = terrain.surfaceHeight(x0, z);
        if (g < TerrainGenerator::SEA_LEVEL + 2) return false;
        for (i32 dz = -BENCH_FREE_BACK; dz <= BENCH_FREE_FRONT; ++dz)
            for (i32 dx = -BENCH_FREE_X; dx < BenchSite::BENCH_LEN + BENCH_FREE_X; ++dx) {
                const i32 x = x0 + dx, zz = z + dz;
                if (buildingNear(x, zz, SCENE_SEED, &terrain)) return false;
                const i32 h = terrain.surfaceHeight(x, zz);
                if (std::abs(h - g) > 1) return false;
                if (terrain.hydrology().column(x, zz, terrain.naturalSurfaceHeight(x, zz)).waterTop >= 0)
                    return false;
            }
        y = g;
        return true;
    };
    // Ближе всего к BENCH_PREFER: кольцами, внутри кольца — по порядку.
    BenchSite site;
    constexpr i32 REACH = 40;
    for (i32 r = 0; r <= REACH && !site.found; ++r)
        for (i32 dz = -r; dz <= r && !site.found; ++dz)
            for (i32 dx = -r; dx <= r && !site.found; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                i32 y = 0;
                if (fits(BENCH_PREFER.x + dx, BENCH_PREFER.y + dz, y)) {
                    site.x0 = BENCH_PREFER.x + dx;
                    site.z = BENCH_PREFER.y + dz;
                    // Столешница — на земле: первый воздух над верхним блоком.
                    site.y = y;
                    site.found = true;
                }
            }
    if (!site.found) {
        // Мир ролика переделали так, что места нет: стол — на прежнем
        // месте, а проверка ролика скажет, что над ним не пусто.
        site.x0 = BENCH_PREFER.x;
        site.z = BENCH_PREFER.y;
        site.y = terrain.surfaceHeight(site.x0, site.z);
    }
    return site;
}

const BenchSite& benchSite() {
    static const BenchSite site = [] {
        const world::TerrainGenerator terrain(SCENE_SEED);
        return findBenchSite(terrain);
    }();
    return site;
}

// ============================================================
// Правки мира
// ============================================================

Edits buildEdits() {
    using namespace world;
    Edits e;

    // ---- Скала с рудой ----
    //
    // Слоями, сужаясь кверху, с руд­ными гнёздами на грани к герою.
    // Под каждым столбцом скала досыпается камнем до земли: луг здесь
    // гуляет на блок, и без досыпки край скалы висел бы в воздухе.
    auto put = [&](i32 x, i32 y, i32 z, u16 b) { e.blocks.push_back({ x, y, z, b, Edit::Mode::At }); };
    auto rock = [&](i32 x, i32 z, i32 top) {
        e.blocks.push_back({ x, top, z, STONE, Edit::Mode::FillTo });
    };
    for (i32 z = ROCK_Z0; z <= ROCK_Z1; ++z)
        for (i32 x = ROCK_X0; x <= ROCK_X1; ++x) {
            const bool edgeX = x == ROCK_X0 || x == ROCK_X1;
            const bool back  = z == ROCK_Z1;
            i32 top = ROCK_BASE + 2;
            if (edgeX) top = ROCK_BASE + 1;
            if (!edgeX && z >= ROCK_Z0 + 1 && z <= ROCK_Z1 - 1) top = ROCK_BASE + 3;
            if (x == MINE_BLOCK.x && z == 2) top = ROCK_BASE + 4;
            if (edgeX && back) continue;   // скруглённые задние углы
            rock(x, z, top);
        }
    // Руда: железо на уровне груди (его и добывают), железо и золото
    // пониже и сбоку — чтобы жила читалась жилой, а не одним блоком.
    put(MINE_BLOCK.x, MINE_BLOCK.y, MINE_BLOCK.z, IRON_ORE);
    put(MINE_BLOCK.x - 1, ROCK_BASE + 1, ROCK_Z0, IRON_ORE);
    put(MINE_BLOCK.x + 1, ROCK_BASE + 1, ROCK_Z0, GOLD_ORE);
    put(MINE_BLOCK.x, ROCK_BASE + 3, ROCK_Z0 + 1, IRON_ORE);
    // Осыпь щебня у подножия: оттуда кремень.
    for (const glm::ivec2 g2 : { glm::ivec2{ ROCK_X0 - 1, 1 }, glm::ivec2{ ROCK_X1 + 1, 2 },
                                 glm::ivec2{ ROCK_X0 - 1, 3 }, glm::ivec2{ ROCK_X1 + 1, 0 } })
        e.blocks.push_back({ g2.x, 0, g2.y, GRAVEL, Edit::Mode::Top });

    // ---- Стол предметов ----
    //
    // Низкий стол — доски прямо на земле. Предметы на него выкладывает
    // герой — бросает из сумки, как игрок (autopilot.h); брошенное
    // тормозит и в воздухе и летит от силы полтора блока, и столешницу
    // выше груди оно не перелетело бы — билось бы о край и падало под
    // ноги, откуда герой его и подбирал.
    const BenchSite& bench = benchSite();
    for (i32 x = bench.x0; x <= bench.x1(); ++x) put(x, bench.y, bench.z, PLANK);

    // ---- Расчистки ----
    //
    // Площадки на лугу: дерево посреди стада или за спиной героя
    // закрывало бы кадр. Деревня и лес не расчищаются — их и
    // показывают.
    e.clearings.push_back({ -1, -9, 16, 7 });     // скала
    e.clearings.push_back({ 24, -7, 35, 4 });     // ремесло
    e.clearings.push_back({ bench.x0 - BENCH_FREE_X, bench.z - BENCH_FREE_BACK,   // стол предметов
                            bench.x1() + BENCH_FREE_X, bench.z + BENCH_FREE_FRONT });
    e.clearings.push_back({ 54, -16, 82, 6 });    // луг со стадом
    e.clearings.push_back({ 66, 5, 80, 17 });     // поединок
    return e;
}

void applyEdits(const Edits& e, const world::ChunkCoord& coord, world::Chunk& chunk) {
    using namespace world;
    const i32 bx = coord.x * CHUNK_SIZE, bz = coord.z * CHUNK_SIZE;
    // Правки — в черновик генерации (Chunk::draft): сцену кладёт
    // источник правок, пока чанк ещё не сжат в слои.
    Chunk::Draft& vox = chunk.draft();

    for (const Clearing& c : e.clearings) {
        const i32 x0 = std::max(c.x0, bx), x1 = std::min(c.x1, bx + CHUNK_SIZE - 1);
        const i32 z0 = std::max(c.z0, bz), z1 = std::min(c.z1, bz + CHUNK_SIZE - 1);
        for (i32 z = z0; z <= z1; ++z)
            for (i32 x = x0; x <= x1; ++x)
                for (i32 y = 1; y < CHUNK_SIZE_Y; ++y) {
                    u16& v = vox[chunkIndex(x - bx, y, z - bz)];
                    if (v == TRUNK || v == CACTUS_CORE) v = AIR;
                }
    }
    const auto& reg = blocks();
    for (const Edit& ed : e.blocks) {
        if (ed.x < bx || ed.x >= bx + CHUNK_SIZE || ed.z < bz || ed.z >= bz + CHUNK_SIZE) continue;
        const i32 lx = ed.x - bx, lz = ed.z - bz;
        if (ed.mode == Edit::Mode::At) {
            if (ed.y <= 0 || ed.y >= CHUNK_SIZE_Y) continue;
            vox[chunkIndex(lx, ed.y, lz)] = ed.block;
            continue;
        }
        // Верх столбца — по самим вокселям: первый твёрдый сверху.
        i32 top = CHUNK_SIZE_Y - 1;
        while (top > 0 && !reg.isSolid(vox[chunkIndex(lx, top, lz)])) --top;
        if (ed.mode == Edit::Mode::Top) {
            if (top > 0) vox[chunkIndex(lx, top, lz)] = ed.block;
        } else {
            for (i32 y = top + 1; y <= ed.y && y < CHUNK_SIZE_Y; ++y)
                vox[chunkIndex(lx, y, lz)] = ed.block;
        }
    }
}

} // namespace present
