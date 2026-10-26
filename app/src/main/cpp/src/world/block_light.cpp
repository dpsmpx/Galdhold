/**
 * @file block_light.cpp
 * @brief Мир: свет светильников в клетках вокруг чанка — для его сетки.
 */
// Сетка чанка одинакова на любой платформе, как и мир (DECISIONS Р2):
// строгая плавающая точка — до всех включений, без libm (core/det_math.h).
#include "../core/det_math.h"
STRICT_FP_BEGIN
#include "block_light.h"
#include "chunk.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <span>
#include <vector>

namespace world {

namespace {

/// Сосед чанка по сдвигу (dx, dz) в −1..1; (0, 0) — сам чанк.
const Chunk* chunkAt(const Chunk& c, const ChunkNeighbors& nb, i32 dx, i32 dz) {
    if (dx == 0 && dz == 0) return &c;
    if (dz == 0) return dx < 0 ? nb.nx : nb.px;
    if (dx == 0) return dz < 0 ? nb.nz : nb.pz;
    if (dx < 0) return dz < 0 ? nb.nxnz : nb.nxpz;
    return dz < 0 ? nb.pxnz : nb.pxpz;
}

/// Корень из линейной яркости канала sRGB, в байт.
u8 sqrtLinear(u32 srgb) {
    const f32 s = (f32)srgb / 255.f;
    const f32 lin = s <= 0.04045f ? s / 12.92f : dmath::pow((s + 0.055f) / 1.055f, 2.4f);
    const f32 r = std::sqrt(lin) * 255.f + 0.5f;
    return (u8)std::clamp(r, 0.f, 255.f);
}

/// Клетка в очереди заливки: x и z — 0..DIM−1 (6 бит), y — от низа поля.
inline u32 packCell(i32 x, i32 y, i32 z) { return (u32)x | ((u32)z << 6) | ((u32)y << 12); }

} // namespace

bool ChunkLight::compute(const Chunk& c, const ChunkNeighbors& nb, const u16* ownRaw,
                         std::span<const LightSeed> extra)
{
    constexpr i32 M = LIGHT_MARGIN;
    seeds_ = 0;
    height_ = 0;
    palette_.clear();
    sqrtLin_.clear();
    const BlockRegistry& reg = blocks();

    // ---- источники: светильники в чанке и соседях, затем не блоком ----
    static thread_local std::vector<LightSeed> seeds;
    seeds.clear();
    auto emits = [&](u16 id) { return id != AIR && id != UNKNOWN && blockLight(reg.get(id)) > 0; };

    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            const Chunk* k = chunkAt(c, nb, dx, dz);
            if (!k) continue;
            // Часть соседа, что лежит в поле, — в его координатах.
            const i32 x0 = std::max(0, -M - dx * CHUNK_SIZE), x1 = std::min(CHUNK_SIZE, CHUNK_SIZE + M - dx * CHUNK_SIZE);
            const i32 z0 = std::max(0, -M - dz * CHUNK_SIZE), z1 = std::min(CHUNK_SIZE, CHUNK_SIZE + M - dz * CHUNK_SIZE);
            if (x0 >= x1 || z0 >= z1) continue;
            const bool own = k == &c;
            const u16* raw = k->hasDraft() ? k->draftData() : (own ? ownRaw : nullptr);
            for (i32 y = 0; y < CHUNK_SIZE_Y; ++y) {
                // Палитра слоя — без перебора его вокселей: светильников
                // в мире мало, и почти ни в одном слое их нет.
                if (!k->hasDraft() && !k->voxels.layerMayHold(y, emits)) continue;
                for (i32 z = z0; z < z1; ++z)
                    for (i32 x = x0; x < x1; ++x) {
                        const i32 i = chunkIndex(x, y, z);
                        const u16 id = raw ? raw[i] : k->voxels.get(i);
                        if (!emits(id)) continue;
                        const BlockDef& d = reg.get(id);
                        seeds.push_back({ { x + dx * CHUNK_SIZE, y, z + dz * CHUNK_SIZE },
                                          blockLight(d), d.color });
                    }
            }
        }
    const glm::ivec3 origin{ c.coord.x * CHUNK_SIZE, 0, c.coord.z * CHUNK_SIZE };
    for (const LightSeed& s : extra) {
        if (s.level == 0) continue;
        const glm::ivec3 p = s.cell - origin;
        if (p.x < -M || p.x >= CHUNK_SIZE + M || p.z < -M || p.z >= CHUNK_SIZE + M ||
            p.y < 0 || p.y >= CHUNK_SIZE_Y)
            continue;
        seeds.push_back({ p, (u8)std::min<i32>(s.level, LIGHT_MAX), s.color });
    }
    if (seeds.empty()) return false;
    seeds_ = (u32)seeds.size();

    // ---- поле по высоте: от источников на полный путь света ----
    i32 lo = CHUNK_SIZE_Y, hi = -1;
    for (const LightSeed& s : seeds) { lo = std::min(lo, s.cell.y); hi = std::max(hi, s.cell.y); }
    y0_ = std::max(0, lo - LIGHT_MAX);
    height_ = std::min(CHUNK_SIZE_Y - 1, hi + LIGHT_MAX) - y0_ + 1;
    const usize cells = (usize)DIM * DIM * (usize)height_;
    level_.assign(cells, 0);
    color_.assign(cells, 0);
    pass_.resize(cells);

    // ---- что пропускает свет: воздух, вода, стекло, листва ----
    //
    // Соседа нет — его клетки свет не пропускают: светить в чанк, которого
    // ещё нет, незачем, а когда он встанет, этот чанк перестроится.
    static thread_local std::array<u8, BlockRegistry::MAX_BLOCKS> passOf;
    passOf.fill(0xFF);
    auto passes = [&](u16 id) -> u8 {
        if (id >= BlockRegistry::MAX_BLOCKS) return 0;
        u8& p = passOf[id];
        if (p == 0xFF) p = reg.get(id).blocksLight() ? 0 : 1;
        return p;
    };
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            const i32 x0 = std::max(0, -M - dx * CHUNK_SIZE), x1 = std::min(CHUNK_SIZE, CHUNK_SIZE + M - dx * CHUNK_SIZE);
            const i32 z0 = std::max(0, -M - dz * CHUNK_SIZE), z1 = std::min(CHUNK_SIZE, CHUNK_SIZE + M - dz * CHUNK_SIZE);
            if (x0 >= x1 || z0 >= z1) continue;
            const Chunk* k = chunkAt(c, nb, dx, dz);
            const u16* raw = !k ? nullptr : (k->hasDraft() ? k->draftData() : (k == &c ? ownRaw : nullptr));
            for (i32 y = y0_; y < y0_ + height_; ++y) {
                u16 uni = 0;
                const bool uniform = !k || (!k->hasDraft() && k->voxels.uniformLayer(y, uni));
                const u8 up = k ? passes(uni) : 0;
                for (i32 z = z0; z < z1; ++z) {
                    u8* row = &pass_[(usize)index(x0 + dx * CHUNK_SIZE, y, z + dz * CHUNK_SIZE)];
                    if (uniform) { std::memset(row, up, (usize)(x1 - x0)); continue; }
                    for (i32 x = x0; x < x1; ++x) {
                        const i32 i = chunkIndex(x, y, z);
                        row[x - x0] = passes(raw ? raw[i] : k->voxels.get(i));
                    }
                }
            }
        }

    // ---- заливка по уровням ----
    static thread_local std::array<std::vector<u32>, LIGHT_MAX + 1> bucket;
    for (auto& b : bucket) b.clear();
    for (const LightSeed& s : seeds) {
        u8 ci = 0;
        auto it = std::find(palette_.begin(), palette_.end(), s.color);
        if (it == palette_.end()) {
            if (palette_.size() >= 255) it = palette_.begin();   // цветов в поле не больше 255
            else {
                palette_.push_back(s.color);
                for (const i32 sh : { 24, 16, 8 }) sqrtLin_.push_back(sqrtLinear((s.color >> sh) & 0xFFu));
                it = palette_.end() - 1;
            }
        }
        ci = (u8)(it - palette_.begin());
        const i32 i = index(s.cell.x, s.cell.y, s.cell.z);
        if (s.level <= level_[(usize)i]) continue;
        level_[(usize)i] = s.level;
        color_[(usize)i] = ci;
        bucket[s.level].push_back(packCell(s.cell.x + M, s.cell.y - y0_, s.cell.z + M));
    }
    for (i32 l = LIGHT_MAX; l >= 2; --l) {
        auto& cur = bucket[(usize)l];
        // По индексу: следующий уровень пишется в другую корзину, эта
        // во время обхода не растёт.
        for (usize q = 0; q < cur.size(); ++q) {
            const u32 pc = cur[q];
            const i32 x = (i32)(pc & 63u), z = (i32)((pc >> 6) & 63u), y = (i32)(pc >> 12);
            const usize i = ((usize)y * DIM + (usize)z) * DIM + (usize)x;
            if (level_[i] != l) continue;   // клетку уже осветил кто-то сильнее
            const u8 next = (u8)(l - 1);
            const u8 col = color_[i];
            auto spread = [&](i32 nx, i32 ny, i32 nz) {
                if ((u32)nx >= (u32)DIM || (u32)nz >= (u32)DIM || (u32)ny >= (u32)height_) return;
                const usize j = ((usize)ny * DIM + (usize)nz) * DIM + (usize)nx;
                if (!pass_[j] || level_[j] >= next) return;
                level_[j] = next;
                color_[j] = col;
                bucket[next].push_back(packCell(nx, ny, nz));
            };
            spread(x - 1, y, z); spread(x + 1, y, z);
            spread(x, y, z - 1); spread(x, y, z + 1);
            spread(x, y - 1, z); spread(x, y + 1, z);
        }
    }
    return true;
}

u8 ChunkLight::level(i32 x, i32 y, i32 z) const {
    if (!lit() || !inside(x, y, z)) return 0;
    return level_[(usize)index(x, y, z)];
}

bool ChunkLight::passes(i32 x, i32 y, i32 z) const {
    if (!lit() || !inside(x, y, z)) return true;
    return pass_[(usize)index(x, y, z)] != 0;
}

CornerLight ChunkLight::cell(i32 x, i32 y, i32 z) const {
    if (!lit() || !inside(x, y, z)) return 0;
    const usize i = (usize)index(x, y, z);
    const u32 l = level_[i];
    if (l == 0) return 0;
    const u8* s = &sqrtLin_[(usize)color_[i] * 3];
    auto ch = [&](u32 k) { return (s[k] * l + LIGHT_MAX / 2) / LIGHT_MAX; };
    return ch(0) | (ch(1) << 8) | (ch(2) << 16);
}

CornerLight ChunkLight::standing(i32 x, i32 y, i32 z) const {
    if (!lit()) return 0;
    const i32 cells[6][3] = { { x, y, z }, { x - 1, y, z }, { x + 1, y, z },
                              { x, y, z - 1 }, { x, y, z + 1 }, { x, y + 1, z } };
    const i32* best = cells[0];
    u8 bestLevel = 0;
    for (const auto& p : cells) {
        const u8 l = level(p[0], p[1], p[2]);
        if (l > bestLevel) { bestLevel = l; best = p; }
    }
    return cell(best[0], best[1], best[2]);
}

void ChunkLight::face(const i32 n[3], i32 u, i32 v, CornerLight out[4]) const {
    if (!lit()) { out[0] = out[1] = out[2] = out[3] = 0; return; }
    // Девять клеток в плоскости перед гранью: (du, dv) от −1 до 1.
    u32 sum[9][3];
    bool ok[9];
    for (i32 dv = -1; dv <= 1; ++dv)
        for (i32 du = -1; du <= 1; ++du) {
            i32 p[3] = { n[0], n[1], n[2] };
            p[u] += du;
            p[v] += dv;
            const i32 k = (dv + 1) * 3 + (du + 1);
            // Сама клетка перед гранью считается всегда: грань видна,
            // значит, перед ней свет проходит.
            ok[k] = (du == 0 && dv == 0) || passes(p[0], p[1], p[2]);
            const u8 l = level(p[0], p[1], p[2]);
            if (!inside(p[0], p[1], p[2]) || l == 0) { sum[k][0] = sum[k][1] = sum[k][2] = 0; continue; }
            const u8* s = &sqrtLin_[(usize)color_[(usize)index(p[0], p[1], p[2])] * 3];
            sum[k][0] = s[0] * (u32)l; sum[k][1] = s[1] * (u32)l; sum[k][2] = s[2] * (u32)l;
        }
    // Угол — четыре клетки вокруг него: центр, по ребру u, по ребру v и
    // диагональ (как у открытости неба, chunk.cpp, faceSky). Диагональ —
    // только если открыто хотя бы одно ребро: между двумя стенами,
    // стоящими углом, свет не просачивается.
    auto corner = [&](i32 su, i32 sv) -> CornerLight {
        const i32 ks[4] = { 4, 4 + su, 4 + sv * 3, 4 + sv * 3 + su };
        const bool diag = ok[ks[1]] || ok[ks[2]];
        u32 r = 0, g = 0, b = 0, cnt = 0;
        for (i32 j = 0; j < 4; ++j) {
            const i32 k = ks[j];
            if (!ok[k] || (j == 3 && !diag)) continue;
            r += sum[k][0]; g += sum[k][1]; b += sum[k][2]; ++cnt;
        }
        const u32 den = cnt * (u32)LIGHT_MAX;
        return ((r + den / 2) / den) | (((g + den / 2) / den) << 8) | (((b + den / 2) / den) << 16);
    };
    out[0] = corner(-1, -1);
    out[1] = corner(+1, -1);
    out[2] = corner(+1, +1);
    out[3] = corner(-1, +1);
}

} // namespace world
