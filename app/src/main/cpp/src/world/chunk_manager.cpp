/**
 * @file chunk_manager.cpp
 * @brief Мир Galdhold: воксельный мир движка над рельефом игры.
 */
// Генерация мира одинакова бит в бит на любой платформе (DECISIONS Р2):
// строгая плавающая точка — до всех включений (core/det_math.h).
#include "../core/det_math.h"
STRICT_FP_BEGIN
#include "chunk_manager.h"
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

bool isBush(FloraKind kind, u8) {
    return kind == FloraKind::Bush || kind == FloraKind::DryBush || kind == FloraKind::BerryBush;
}

bool ChunkManager::plantOnRay(const glm::vec3& origin, const glm::vec3& dir, f32 maxDist,
                              PlantWant want, PlantHit& hit) const {
    const glm::vec3 end = origin + dir * maxDist;
    const i32 cx0 = (i32)std::floor((std::min(origin.x, end.x) - 1.f) / (f32)CHUNK_SIZE);
    const i32 cx1 = (i32)std::floor((std::max(origin.x, end.x) + 1.f) / (f32)CHUNK_SIZE);
    const i32 cz0 = (i32)std::floor((std::min(origin.z, end.z) - 1.f) / (f32)CHUNK_SIZE);
    const i32 cz1 = (i32)std::floor((std::max(origin.z, end.z) + 1.f) / (f32)CHUNK_SIZE);
    bool found = false;
    f32 best = maxDist;
    // Копия списка: варианты записей правит сбор (editFlora), а
    // проверка ниже читает воксели и сама берёт замки чанков.
    static thread_local std::vector<FloraInstance> flora;
    for (i32 cz = cz0; cz <= cz1; ++cz)
        for (i32 cx = cx0; cx <= cx1; ++cx) {
            if (!floraOf({ cx, cz }, flora)) continue;
            const i32 bx = cx * CHUNK_SIZE, bz = cz * CHUNK_SIZE;
            for (const FloraInstance& f : flora) {
                f32 half = 0.f, height = 0.f;
                if (!plantBox(f.kind, half, height) || !want(f.kind, f.variant)) continue;
                const glm::vec3 lo{ (f32)(bx + f.lx) + 0.5f - half, (f32)f.y,
                                    (f32)(bz + f.lz) + 0.5f - half };
                const glm::vec3 hi{ lo.x + 2.f * half, lo.y + height, lo.z + 2.f * half };
                const f32 t0 = physics::rayBox(origin, dir, lo, hi, best);
                if (t0 < 0.f) continue;
                // Сорванное, вскопанное и застроенное место растение уже
                // не держит.
                const auto voxel = [&](i32 x, i32 y, i32 z) { return getVoxel(bx + x, y, bz + z); };
                if (!floraStillStands(f, voxel)) continue;
                found = true;
                best = t0;
                hit.cell = { bx + f.lx, f.y, bz + f.lz };
                hit.dist = t0;
                hit.kind = f.kind;
                hit.variant = f.variant;
            }
        }
    return found;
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

    // Запас в полкилометра сверх того, что нужно видимым чанкам: на
    // телефоне плитка — доли секунды, игрок за это время проходит
    // несколько блоков.
    constexpr i32 PREFETCH_MARGIN = 512;
    const i32 reach = viewDistance * CHUNK_SIZE + hydro::MAX_REACH + PREFETCH_MARGIN;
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
