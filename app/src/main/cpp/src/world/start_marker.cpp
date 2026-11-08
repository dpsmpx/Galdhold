/**
 * @file start_marker.cpp
 * @brief Мир: знак начала пути у точки появления (start_marker.h).
 */
// Знак — часть мира, и он одинаков на любой платформе (DECISIONS Р2):
// план целочисленный, а строгая плавающая точка — на случай, если
// когда-нибудь станет не так (core/det_math.h).
#include "../core/det_math.h"
STRICT_FP_BEGIN
#include "start_marker.h"
#include "block_types.h"
#include "features.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace world {

namespace {

/// Восемь сторон по кругу: восток, юго-восток, юг, … — соседние в
/// списке отличаются на 45°.
constexpr i32 DIR_X[8] = { 1, 1, 0, -1, -1, -1, 0, 1 };
constexpr i32 DIR_Z[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };

/// Соль хэша: поворот порядка сторон и основания межи.
constexpr u64 MARKER_SALT = 0x5EA1'0F'57A27ull;

/// Природная земля, на которую можно поставить знак. Не вода, не лёд
/// над водой, не листва кроны, не ствол, не постройка и не то, что
/// уже поставил кто-то: знак встаёт на землю, а не на чужое.
bool natural(u16 b) {
    return b == STONE || b == DIRT || b == GRASS || b == SAND || b == SNOW || b == GRAVEL ||
           b == DRY_GRASS;
}

i32 cheb(i32 dx, i32 dz) { return std::max(std::abs(dx), std::abs(dz)); }

/// Сторона к точке (dx, dz) — одна из восьми: угол делится на сектора
/// по 45°; tg 22,5° ≈ 5/12.
i32 dirToward(i32 dx, i32 dz) {
    const i32 ax = std::abs(dx), az = std::abs(dz);
    const i32 sx = dx >= 0 ? 1 : -1, sz = dz >= 0 ? 1 : -1;
    i32 vx = sx, vz = sz;
    if (az * 12 < ax * 5) vz = 0;
    else if (ax * 12 < az * 5) vx = 0;
    for (i32 k = 0; k < 8; ++k)
        if (DIR_X[k] == vx && DIR_Z[k] == vz) return k;
    return 0;
}

struct Planner {
    const TerrainGenerator& terrain;
    u64 seed;
    const MarkerVoxel& voxel;
    i32 fx, fy, fz;   ///< клетка ног

    /// Уровень ног в колонке рядом с `ref`: первый от него (0, +1, −1,
    /// +2, …) уровень, где под ногами природная земля, а ноги и голова
    /// в воздухе. Нет такого в ±reach — INT32_MIN.
    i32 level(i32 x, i32 z, i32 ref, i32 reach) const {
        for (i32 k = 0; k <= 2 * reach; ++k) {
            const i32 y = ref + ((k & 1) ? (k + 1) / 2 : -(k / 2));
            if (y < 2 || y + 4 >= CHUNK_SIZE_Y) continue;
            if (natural(voxel(x, y - 1, z)) && voxel(x, y, z) == AIR && voxel(x, y + 1, z) == AIR)
                return y;
        }
        return INT32_MIN;
    }

    /// Колонка свободна для знака: не у ног и не на постройке, дороге
    /// или в ячейке деревни.
    bool free(i32 x, i32 z) const {
        return cheb(x - fx, z - fz) >= 2 && !buildingNear(x, z, seed, &terrain);
    }

    void put(StartMarker& m, i32 x, i32 y, i32 z, u16 b) const {
        m.blocks.push_back({ x, y, z, b, voxel(x, y, z) });
    }

    /// Межа в колонке (x, z): столб в три блока, факел наверху и
    /// камень-два у подножия. Из дерева в лесу, тайге и на болоте, из
    /// камня — везде ещё.
    bool cairn(i32 x, i32 z, StartMarker& out) const {
        if (!free(x, z)) return false;
        const i32 y = level(x, z, fy, 3);
        if (y == INT32_MIN) return false;
        if (voxel(x, y + 2, z) != AIR || voxel(x, y + 3, z) != AIR) return false;

        const BiomeId b = terrain.biomeAt(x, z);
        const u16 mat = (b == Forest || b == Taiga || b == Swamp) ? WOOD : STONE;

        StartMarker m;
        m.kind = StartMarkerKind::Cairn;
        m.at = { x, y, z };
        for (i32 k = 0; k < 3; ++k) put(m, x, y + k, z, mat);
        put(m, x, y + 3, z, TORCH);

        // Подножие — по соседям столба, начиная со стороны от зерна:
        // у межей разных миров камень лежит по-разному.
        const u32 r = feat_util::hashXZ(x, z, seed ^ MARKER_SALT);
        u32 base = 0;
        for (u32 i = 0; i < 4 && base < 2; ++i) {
            const i32 k = (i32)(((r & 3u) + i) & 3u) * 2;   // только по осям
            const i32 nx = x + DIR_X[k], nz = z + DIR_Z[k];
            if (!free(nx, nz)) continue;
            if (!natural(voxel(nx, y - 1, nz)) || voxel(nx, y, nz) != AIR) continue;
            put(m, nx, y, nz, mat);
            ++base;
        }
        if (base == 0) return false;
        out = std::move(m);
        return true;
    }

    /// Полевой колодец с серединой в (cx, cz): кольцо камня 3×3 вровень
    /// с землёй, вода в середине на два блока, факел на дальнем от ног
    /// углу кольца. Земля под кольцом может гулять на блок: где ниже —
    /// подкладывается камень, где выше — земля становится кольцом.
    bool fieldWell(i32 d, StartMarker& out) const {
        const i32 cx = fx + DIR_X[d] * FIELD_WELL_DIST;
        const i32 cz = fz + DIR_Z[d] * FIELD_WELL_DIST;
        for (i32 dz = -1; dz <= 1; ++dz)
            for (i32 dx = -1; dx <= 1; ++dx)
                if (!free(cx + dx, cz + dz)) return false;

        const i32 g = level(cx, cz, fy, 2);
        if (g == INT32_MIN) return false;
        if (!natural(voxel(cx, g - 2, cz))) return false;   // под водой — не пустота

        // Возвращает колодец на клетку между ним и точкой появления.
        const i32 rx = fx + DIR_X[d] * 2, rz = fz + DIR_Z[d] * 2;
        const i32 ry = level(rx, rz, g, 2);
        if (ry == INT32_MIN) return false;

        StartMarker m;
        m.kind = StartMarkerKind::FieldWell;
        m.at = { cx, g, cz };
        m.respawn = { (f32)rx + 0.5f, (f32)ry, (f32)rz + 0.5f };
        for (i32 dz = -1; dz <= 1; ++dz)
            for (i32 dx = -1; dx <= 1; ++dx) {
                if (dx == 0 && dz == 0) continue;
                const i32 x = cx + dx, z = cz + dz;
                const i32 h = level(x, z, g, 1);
                if (h == INT32_MIN || voxel(x, g + 1, z) != AIR) return false;
                // Под кольцом — опора и стенка для воды середины: где
                // там воздух (ниже земли — пещера, свес), вода стоит
                // у пустоты; кладётся камень.
                if (h == g - 1 || !natural(voxel(x, g - 1, z))) put(m, x, g - 1, z, STONE);
                if (voxel(x, g, z) != STONE) put(m, x, g, z, STONE);
            }
        put(m, cx, g - 1, cz, WATER);
        put(m, cx, g, cz, WATER);

        // Факел — на углу кольца дальше всех от ног: виден из точки
        // появления поверх колодца и не слепит у самых ног.
        i32 tx = cx + 1, tz = cz + 1, best = -1;
        for (i32 k = 1; k < 8; k += 2) {
            const i32 x = cx + DIR_X[k], z = cz + DIR_Z[k];
            const i32 dd = (x - fx) * (x - fx) + (z - fz) * (z - fz);
            if (dd > best) { best = dd; tx = x; tz = z; }
        }
        put(m, tx, g + 1, tz, TORCH);
        out = std::move(m);
        return true;
    }
};

} // namespace

StartMarker startMarkerPlan(const TerrainGenerator& terrain, u64 worldSeed, const glm::vec3& spawn,
                            const SliceSite* village, const MarkerVoxel& voxel) {
    const Planner p{ terrain, worldSeed, voxel, (i32)std::floor(spawn.x), (i32)std::floor(spawn.y),
                     (i32)std::floor(spawn.z) };
    StartMarker out;

    // Стороны — по кругу от главной: к деревне, а без неё — от зерна.
    i32 first = (i32)(feat_util::hashXZ(p.fx, p.fz, worldSeed ^ MARKER_SALT) % 8u);
    if (village) first = dirToward(village->center.x - p.fx, village->center.z - p.fz);
    i32 order[8];
    order[0] = first;
    for (i32 i = 1; i < 8; ++i) {
        const i32 step = (i + 1) / 2;
        order[i] = (first + ((i & 1) ? step : 8 - step)) % 8;
    }

    if (!village) {
        // Колодец — сперва по осям: у диагонального середина дальше.
        for (i32 pass = 0; pass < 2; ++pass)
            for (const i32 d : order)
                if ((d & 1) == pass && p.fieldWell(d, out)) return out;
    }

    // Межа: ближе к главной стороне важнее, чем ближе к ногам.
    static constexpr i32 DIST[3] = { 3, CAIRN_DIST_MIN, CAIRN_DIST_MAX };
    for (const i32 d : order)
        for (const i32 r : DIST)
            if (p.cairn(p.fx + DIR_X[d] * r, p.fz + DIR_Z[d] * r, out)) return out;
    return out;
}

StartPoint startPointOf(const TerrainGenerator& terrain, u64 worldSeed, SpawnVoxelProbe& probe) {
    StartPoint out;
    out.spawn = spawnPositionOrFallback(terrain, worldSeed, 0, 0, [&probe](i32 x, i32 y, i32 z) {
        return probe.standable(x, y, z);
    });
    const SliceSite& village = slicePlan(worldSeed).at(SliceRole::StartVillage);
    out.marker = startMarkerPlan(terrain, worldSeed, out.spawn, village.exists ? &village : nullptr,
                                 [&probe](i32 x, i32 y, i32 z) { return probe.block(x, y, z); });
    return out;
}

const char* startMarkerKindName(StartMarkerKind k) {
    switch (k) {
        case StartMarkerKind::None:      return "none";
        case StartMarkerKind::Cairn:     return "cairn";
        case StartMarkerKind::FieldWell: return "field_well";
        default:                         return "?";
    }
}

ReturnPlace returnPlaceFor(const StartMarker& marker, const glm::vec3& respawn) {
    if (marker.kind == StartMarkerKind::None) return ReturnPlace::Well;
    // Та же мера «у начала пути», что у подсказки знака: по горизонтали,
    // в квадратах, в полтора раза дальше межи от начала.
    const f32 dx = (f32)marker.at.x + 0.5f - respawn.x;
    const f32 dz = (f32)marker.at.z + 0.5f - respawn.z;
    const f32 startDist = (f32)CAIRN_DIST_MAX * 1.5f;
    if (dx * dx + dz * dz > startDist * startDist) return ReturnPlace::Well;
    return marker.kind == StartMarkerKind::Cairn ? ReturnPlace::StartCairn : ReturnPlace::StartWell;
}

StartHint startHintFor(const StartMarker& marker, const glm::vec3& respawn, const glm::vec3& feet) {
    if (marker.kind == StartMarkerKind::None) return StartHint::None;
    // По горизонтали и в квадратах: генератор мира — без libm.
    auto near = [&marker](const glm::vec3& p, f32 dist) {
        const f32 dx = (f32)marker.at.x + 0.5f - p.x;
        const f32 dz = (f32)marker.at.z + 0.5f - p.z;
        return dx * dx + dz * dz <= dist * dist;
    };
    // Начало пути — в 2–4 блоках от знака по большей из осей: по
    // диагонали до 4√2 ≈ 5,7. Колодец деревни — в десятках блоков.
    const f32 startDist = (f32)CAIRN_DIST_MAX * 1.5f;
    if (!near(respawn, startDist) || !near(feet, START_HINT_DIST)) return StartHint::None;
    if (marker.kind == StartMarkerKind::Cairn) return StartHint::ReturnHere;
    // Полевой колодец тронут — точка возвращения у кольца, говорить
    // больше не о чем.
    const glm::vec3 d = respawn - marker.respawn;
    if (glm::dot(d, d) < 1.f) return StartHint::None;
    return StartHint::TouchWell;
}

} // namespace world
