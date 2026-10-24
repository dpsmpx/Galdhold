/**
 * @file chunk_manager.cpp
 * @brief Мир Galdhold: воксельный мир движка над рельефом игры.
 */
// Генерация мира одинакова бит в бит на любой платформе (DECISIONS Р2):
// строгая плавающая точка — до всех включений (core/det_math.h).
#include "../core/det_math.h"
STRICT_FP_BEGIN
#include "chunk_manager.h"
#include "features.h"
#include "flora.h"
#include "../debug/game_metrics.h"
#include "../physics/raycast.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

namespace world {

ChunkManager::ChunkManager(u64 seed, i32 viewDistance)
    : VoxelWorld(std::make_unique<TerrainSource>(seed), viewDistance) {}

bool ChunkManager::roofed(const glm::vec3& feet) const {
    const i32 x = (i32)std::floor(feet.x);
    const i32 z = (i32)std::floor(feet.z);
    for (i32 y = (i32)std::floor(feet.y) + 2; y < CHUNK_SIZE_Y; ++y) {
        const u16 b = getVoxel(x, y, z);
        if (b != AIR && !blocks().isTransparent(b)) return true;
    }
    return false;
}

bool ChunkManager::insideHallBuilding(const glm::vec3& feet) const {
    const i32 x = (i32)std::floor(feet.x);
    const i32 z = (i32)std::floor(feet.z);
    const TerrainGenerator& g = generator();
    // Ячейки, до которых достаёт замок от этой точки: ось дерева или
    // замка у края своей ячейки, а стоят уже по ту сторону — в соседней.
    constexpr i32 R = std::max(TREE_HALL_REACH, CASTLE_HALF);
    auto cellOf = [](i32 v) { return (i32)std::floor((f32)v / (f32)SUPER_CHUNK_BLOCKS); };
    for (i32 sz = cellOf(z - R); sz <= cellOf(z + R); ++sz)
        for (i32 sx = cellOf(x - R); sx <= cellOf(x + R); ++sx) {
            // Дерево — по кругу ствола на высоте ног (insideTreeTrunk), а
            // не по квадрату: под ветвью, пандусом и балконом снаружи
            // ствола — не зал. Земля у оси — от пола зала (center.y).
            if (const DungeonSite t = treeDungeonAt(sx, sz, seed(), &g); t.exists) {
                const i32 ground = t.center.y - treeDungeonLayout(t.seed).hallDy;
                if (insideTreeTrunk(t.seed, (i32)std::floor(feet.y) - ground, x - t.center.x, z - t.center.z))
                    return true;
            }
            if (const CastleSite c = castleAt(sx, sz, seed(), &g); c.exists)
                if (std::abs(x - c.center.x) <= CASTLE_HALF && std::abs(z - c.center.z) <= CASTLE_HALF)
                    return true;
        }
    return false;
}

bool ChunkManager::underground(const glm::vec3& feet) const {
    const i32 x = (i32)std::floor(feet.x);
    const i32 z = (i32)std::floor(feet.z);
    if ((i32)std::floor(feet.y) > generator().surfaceHeight(x, z) - UNDERGROUND_DEPTH) return false;
    return roofed(feet);
}

ChunkManager::~ChunkManager() = default;

bool plantBox(FloraKind kind, f32& half, f32& height) {
    // Мелочь стоит со сдвигом внутри своего блока, и коробка у неё —
    // почти во весь блок: иначе сдвинутый к краю цветок луч пропускал
    // бы.
    switch (kind) {
        case FloraKind::Bush:
        case FloraKind::BerryBush: half = 0.8f;  height = 1.0f; return true;
        case FloraKind::DryBush:   half = 0.65f; height = 0.9f; return true;
        case FloraKind::Fern:      half = 0.6f;  height = 0.6f; return true;
        case FloraKind::TallGrass: half = 0.4f;  height = 0.9f; return true;
        case FloraKind::Grass:
        case FloraKind::Flowers:   half = 0.4f;  height = 0.5f; return true;
        default:                   return false;
    }
}

bool ChunkManager::plantOnRay(const glm::vec3& origin, const glm::vec3& dir, f32 maxDist,
                              PlantWant want, PlantHit& hit) const {
    // Зовётся каждый такт (цель добычи, подсказка «Сорвать»), а в
    // чанке сотни записей: список не копируется. Под замком чанка —
    // только коробки; стоит ли растение (воксели, свои замки) — после,
    // у тех немногих, что задел луч, от ближнего.
    dbg::Scope scope(dbg::PlantRayMs);
    const glm::vec3 end = origin + dir * maxDist;
    const i32 cx0 = (i32)std::floor((std::min(origin.x, end.x) - 1.f) / (f32)CHUNK_SIZE);
    const i32 cx1 = (i32)std::floor((std::max(origin.x, end.x) + 1.f) / (f32)CHUNK_SIZE);
    const i32 cz0 = (i32)std::floor((std::min(origin.z, end.z) - 1.f) / (f32)CHUNK_SIZE);
    const i32 cz1 = (i32)std::floor((std::max(origin.z, end.z) + 1.f) / (f32)CHUNK_SIZE);
    struct Candidate {
        f32            t;
        FloraInstance  f;
        i32            bx, bz;
    };
    static thread_local std::vector<Candidate> cands;
    cands.clear();
    for (i32 cz = cz0; cz <= cz1; ++cz)
        for (i32 cx = cx0; cx <= cx1; ++cx) {
            const i32 bx = cx * CHUNK_SIZE, bz = cz * CHUNK_SIZE;
            forEachFlora({ cx, cz }, [&](const FloraInstance& f) {
                // Сорванного нет и для луча: не в кандидаты.
                if (f.variant == FLORA_GONE) return;
                f32 half = 0.f, height = 0.f;
                if (!plantBox(f.kind, half, height) || !want(f.kind, f.variant)) return;
                const glm::vec3 lo{ (f32)(bx + f.lx) + 0.5f - half, (f32)f.y,
                                    (f32)(bz + f.lz) + 0.5f - half };
                const glm::vec3 hi{ lo.x + 2.f * half, lo.y + height, lo.z + 2.f * half };
                const f32 t0 = physics::rayBox(origin, dir, lo, hi, maxDist);
                if (t0 >= 0.f) cands.push_back({ t0, f, bx, bz });
            });
        }
    // Равные — в порядке обхода: тот же ответ на том же мире.
    std::stable_sort(cands.begin(), cands.end(),
                     [](const Candidate& a, const Candidate& b) { return a.t < b.t; });
    for (const Candidate& c : cands) {
        // Сорванное, вскопанное и застроенное место растение уже не
        // держит.
        const auto voxel = [&](i32 x, i32 y, i32 z) { return getVoxel(c.bx + x, y, c.bz + z); };
        if (!floraStillStands(c.f, voxel)) continue;
        hit.cell    = { c.bx + c.f.lx, c.f.y, c.bz + c.f.lz };
        hit.dist    = c.t;
        hit.kind    = c.f.kind;
        hit.variant = c.f.variant;
        return true;
    }
    return false;
}

bool ChunkManager::bushOnRay(const glm::vec3& origin, const glm::vec3& dir, f32 maxDist,
                             glm::ivec3& cell, f32& dist) const {
    PlantHit hit;
    if (!plantOnRay(origin, dir, maxDist, &isBush, hit)) return false;
    cell = hit.cell;
    dist = hit.dist;
    return true;
}

void TerrainSource::generate(Chunk& c) const {
    const i32 cx = c.coord.x, cz = c.coord.z;
    // Колонки считаются один раз и переиспользуются фичами: без этого
    // высота и климат пересчитывались по четыре раза на колонку.
    static thread_local std::vector<TerrainGenerator::Column> columns;
    {
        dbg::Scope cols(dbg::GenColumnsMs);
        computeChunkColumns(gen_, cx, cz, columns);
    }

    generateChunkVoxels(c, gen_, columns.data(), seed_);

    // Высоты поверхности — из тех же колонок, что уже посчитаны.
    // Даром: колонки всё равно в руках, а спрашивающему высоту
    // иначе придётся пересчитывать шум по каждой точке. Индексация та
    // же, что у computeChunkColumns: x * CHUNK_SIZE + z.
    for (i32 x = 0; x < CHUNK_SIZE; ++x)
        for (i32 z = 0; z < CHUNK_SIZE; ++z)
            c.surfaceY[(usize)x * CHUNK_SIZE + z] =
                (i16)columns[(usize)x * CHUNK_SIZE + z].surface;
}

void TerrainSource::models(const Chunk& c, const ChunkNeighbors& nb,
                           std::vector<FloraInstance>& out) const {
    // Чтение через край — у соседей: факел у края чанка висит на их
    // стене (world::torchWall).
    auto voxel = [&](i32 x, i32 y, i32 z) -> u16 { return sampleVoxel(c, nb, x, y, z); };
    // Поставленные факелы — моделью предмета, первыми: они идут
    // классом деревьев, а записи лежат по классам.
    collectBlockModels(voxel, out);
    for (const FloraInstance& f : c.flora)
        if (floraStillStands(f, voxel)) out.push_back(f);
}

void TerrainSource::prefetch(const glm::vec3& focus, i32 viewDistance,
                             std::vector<std::function<void()>>& tasks) {
    const i32 pcx = (i32)std::floor(focus.x / (f32)CHUNK_SIZE);
    const i32 pcz = (i32)std::floor(focus.z / (f32)CHUNK_SIZE);
    if (pcx == hydroCheckedCx_ && pcz == hydroCheckedCz_) return;

    const i32 px = (i32)std::floor(focus.x);
    const i32 pz = (i32)std::floor(focus.z);
    const hydro::Hydrology& hy = gen_.hydrology();

    // Своя плитка строится генерацией ближних чанков. Пока её нет,
    // соседние не заказываем: они отняли бы потоки у тех, кого игрок
    // ждёт прямо сейчас.
    const i32 ptx = hydro::tileOfBlock(px), ptz = hydro::tileOfBlock(pz);
    if (!hy.tileReady(ptx, ptz)) return;
    hydroCheckedCx_ = pcx;
    hydroCheckedCz_ = pcz;

    // Запас в полкилометра сверх того, что нужно видимым чанкам
    // (hydro::PREFETCH_MARGIN).
    const i32 reach = viewDistance * CHUNK_SIZE + hydro::MAX_REACH + hydro::PREFETCH_MARGIN;
    const i32 tx0 = hydro::tileOfBlock(px - reach), tx1 = hydro::tileOfBlock(px + reach);
    const i32 tz0 = hydro::tileOfBlock(pz - reach), tz1 = hydro::tileOfBlock(pz + reach);

    // Список короткий: он растёт на плитку в две тысячи блоков пути, и
    // старые заказы сбрасываются — плитка могла выпасть из кэша.
    if (hydroRequested_.size() > 64) hydroRequested_.clear();

    for (i32 tz = tz0; tz <= tz1; ++tz)
        for (i32 tx = tx0; tx <= tx1; ++tx) {
            const std::pair<i32, i32> key{ tx, tz };
            if (std::find(hydroRequested_.begin(), hydroRequested_.end(), key) !=
                hydroRequested_.end()) continue;
            hydroRequested_.push_back(key);
            if (hy.tileReady(tx, tz)) continue;
            // Мир дожидается своих задач при разрушении, а источник
            // живёт ровно столько же, сколько мир.
            const hydro::Hydrology* h = &hy;
            tasks.push_back([h, tx, tz] {
                dbg::Scope tile(dbg::HydroTileMs);
                (void)h->tile(tx, tz);
            });
        }
}

} // namespace world
