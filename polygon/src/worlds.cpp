/**
 * @file worlds.cpp
 * @brief Полигон: тестовые миры — площадка, полоса препятствий, холмы.
 */
#include "worlds.h"
#include "palette.h"
#include "world/chunk.h"
#include "world/noise.h"
#include <algorithm>
#include <cmath>

namespace polygon {

namespace {

using world::Chunk;
using world::CHUNK_SIZE;
using world::CHUNK_SIZE_Y;

/// Верхний твёрдый блок колонки, по которому считается surfaceY.
i16 topSolid(const Chunk& c, i32 x, i32 z) {
    for (i32 y = CHUNK_SIZE_Y - 1; y >= 0; --y) {
        const u16 b = c.atIndex(world::chunkIndex(x, y, z));
        if (b != world::AIR && b != palette().water) return (i16)y;
    }
    return 0;
}

void fillSurface(Chunk& c) {
    for (i32 x = 0; x < CHUNK_SIZE; ++x)
        for (i32 z = 0; z < CHUNK_SIZE; ++z)
            c.surfaceY[(usize)x * CHUNK_SIZE + z] = topSolid(c, x, z);
}

/// Коробка блоков в мировых координатах, обрезанная по чанку.
void box(Chunk& c, i32 x0, i32 y0, i32 z0, i32 x1, i32 y1, i32 z1, u16 b) {
    const i32 bx = c.coord.x * CHUNK_SIZE, bz = c.coord.z * CHUNK_SIZE;
    for (i32 wx = std::max(x0, bx); wx <= std::min(x1, bx + CHUNK_SIZE - 1); ++wx)
        for (i32 wz = std::max(z0, bz); wz <= std::min(z1, bz + CHUNK_SIZE - 1); ++wz)
            for (i32 y = std::max(y0, 0); y <= std::min(y1, CHUNK_SIZE_Y - 1); ++y)
                c.setUnlocked(wx - bx, y, wz - bz, b);
}

// ============================================================
// Площадка
// ============================================================
class PlazaSource : public world::WorldSource {
public:
    explicit PlazaSource(u64 seed) : seed_(seed) {}

    u64  seed() const override { return seed_; }
    i32  surfaceHeight(i32, i32) const override { return FLOOR_Y - 1; }
    u16  boundaryBlock() const override { return palette().bedrock; }

    void generate(Chunk& c) const override {
        floor(c);
        fillSurface(c);
    }

protected:
    /// Пол в шашку четыре на четыре, светильник на каждом перекрёстке
    /// шага 32 и метки старта участников: квадрат два на два с серединой
    /// в (MARK_X, 0).
    void floor(Chunk& c) const {
        const Palette& p = palette();
        const i32 bx = c.coord.x * CHUNK_SIZE, bz = c.coord.z * CHUNK_SIZE;
        for (i32 x = 0; x < CHUNK_SIZE; ++x)
            for (i32 z = 0; z < CHUNK_SIZE; ++z) {
                const i32 wx = bx + x, wz = bz + z;
                c.setUnlocked(x, 0, z, p.bedrock);
                for (i32 y = 1; y < FLOOR_Y - 1; ++y) c.setUnlocked(x, y, z, p.rock);
                const bool dark = (((wx >> 2) + (wz >> 2)) & 1) != 0;
                c.setUnlocked(x, FLOOR_Y - 1, z, dark ? p.tileDark : p.tileLight);
                if ((wx & 31) == 16 && (wz & 31) == 16) c.setUnlocked(x, FLOOR_Y, z, p.lamp);
            }
        box(c, RED_MARK_X - 1, FLOOR_Y - 1, -1, RED_MARK_X, FLOOR_Y - 1, 0, p.markRed);
        box(c, BLUE_MARK_X - 1, FLOOR_Y - 1, -1, BLUE_MARK_X, FLOOR_Y - 1, 0, p.markBlue);
    }

private:
    u64 seed_;
};

// ============================================================
// Полоса препятствий
// ============================================================
class CourseSource final : public PlazaSource {
public:
    using PlazaSource::PlazaSource;

    void generate(Chunk& c) const override {
        floor(c);
        const Palette& p = palette();
        const i32 F = FLOOR_Y;
        // Лестница вдоль +X: ступени по блоку — подъём шагом.
        for (i32 i = 0; i < 6; ++i)
            box(c, 8 + i, F, 0, 8 + i, F + i, 3, p.rock);
        // Площадка наверху лестницы и светильник на ней.
        box(c, 14, F, 0, 17, F + 5, 3, p.rock);
        box(c, 16, F + 6, 1, 16, F + 6, 1, p.lamp);
        // Яма в четыре блока: падение и выход прыжками по краю.
        box(c, -12, F - 4, -2, -8, F - 1, 2, world::AIR);
        box(c, -12, F - 5, -2, -8, F - 5, 2, p.tileDark);
        // Бассейн: вода в три блока, дно — плитка.
        box(c, -14, F - 4, 8, -5, F - 4, 15, p.tileLight);
        box(c, -14, F - 3, 8, -5, F - 1, 15, p.water);
        // Стены: из камня — поперёк пути, из стекла — сбоку от бассейна.
        box(c, -4, F, -8, 4, F + 2, -8, p.rock);
        box(c, -3, F, 8, -3, F + 3, 16, p.glass);
        fillSurface(c);
    }
};

// ============================================================
// Холмы
// ============================================================
class HillsSource final : public world::WorldSource {
public:
    explicit HillsSource(u64 seed) : seed_(seed), noise_(seed) {}

    u64  seed() const override { return seed_; }
    u16  boundaryBlock() const override { return palette().bedrock; }

    i32 surfaceHeight(i32 wx, i32 wz) const override {
        const f32 h = noise_.fbm3D((f32)wx * 0.012f, (f32)wz * 0.012f, 0.f, 4);
        return std::clamp(26 + (i32)std::lround(h * 16.f), 4, CHUNK_SIZE_Y - 8);
    }

    void generate(Chunk& c) const override {
        const Palette& p = palette();
        const i32 bx = c.coord.x * CHUNK_SIZE, bz = c.coord.z * CHUNK_SIZE;
        bool wet = false;
        for (i32 x = 0; x < CHUNK_SIZE; ++x)
            for (i32 z = 0; z < CHUNK_SIZE; ++z) {
                const i32 top = surfaceHeight(bx + x, bz + z);
                c.setUnlocked(x, 0, z, p.bedrock);
                for (i32 y = 1; y <= top; ++y) {
                    const u16 b = y == top ? (top < HILLS_SEA ? p.soil : p.turf)
                                : y > top - 4 ? p.soil : p.rock;
                    c.setUnlocked(x, y, z, b);
                }
                for (i32 y = top + 1; y <= HILLS_SEA; ++y) {
                    c.setUnlocked(x, y, z, p.water);
                    wet = true;
                }
                c.surfaceY[(usize)x * CHUNK_SIZE + z] = (i16)top;
            }
        c.seaLevel = wet ? (i16)HILLS_SEA : Chunk::NO_SEA;
    }

private:
    u64 seed_;
    world::SimplexNoise noise_;
};

} // namespace

const char* worldName(WorldKind k) {
    switch (k) {
        case WorldKind::Plaza:  return "plaza";
        case WorldKind::Course: return "course";
        case WorldKind::Hills:  return "hills";
        default:                return "?";
    }
}

WorldKind worldByName(std::string_view name) {
    for (u8 i = 0; i < (u8)WorldKind::Count; ++i)
        if (name == worldName((WorldKind)i)) return (WorldKind)i;
    return WorldKind::Count;
}

std::unique_ptr<world::WorldSource> makeWorld(WorldKind kind, u64 seed) {
    switch (kind) {
        case WorldKind::Plaza:  return std::make_unique<PlazaSource>(seed);
        case WorldKind::Course: return std::make_unique<CourseSource>(seed);
        case WorldKind::Hills:  return std::make_unique<HillsSource>(seed);
        default:                return nullptr;
    }
}

} // namespace polygon
