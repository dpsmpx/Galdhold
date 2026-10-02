/**
 * @file shots.cpp
 * @brief Полигон: разбор снимка кадра в числа.
 */
#include "shots.h"
#include <cmath>
#include <cstdio>

namespace polygon {

namespace {
/// На сколько точка может отличаться от цвета очистки и всё ещё
/// считаться пустой. Цепочка показа бывает sRGB, и ровно того же числа
/// от неё ждать нельзя.
constexpr i32 TOLERANCE = 6;

f32 lumaOf(const u8* p) {
    return (0.2126f * (f32)p[0] + 0.7152f * (f32)p[1] + 0.0722f * (f32)p[2]) / 255.f;
}
} // namespace

ShotStats statsOf(const vk::Context::FrameShot& shot, u8 clearR, u8 clearG, u8 clearB) {
    ShotStats st;
    if (!shot.valid()) return st;
    st.width  = shot.width;
    st.height = shot.height;

    const u32 W = shot.width, H = shot.height;
    f64 sum = 0.0, sumTop = 0.0, sumBottom = 0.0;
    f64 tileSum[ShotStats::TILES * ShotStats::TILES] = {};
    u32 tileN[ShotStats::TILES * ShotStats::TILES] = {};
    u64 filled = 0;
    // FNV-1a по точкам: отпечаток плитки и рамки. Начальное значение —
    // не ноль, иначе пустая плитка не отличима от нетронутого поля.
    constexpr u64 FNV_BASE = 1469598103934665603ull;
    constexpr u64 FNV_MUL  = 1099511628211ull;
    for (u32 i = 0; i < ShotStats::TILES * ShotStats::TILES; ++i) st.tileHash[i] = FNV_BASE;
    for (u32 i = 0; i < ShotStats::SIDES; ++i) st.sideHash[i] = FNV_BASE;

    auto empty = [&](const u8* p) {
        return std::abs((i32)p[0] - (i32)clearR) <= TOLERANCE &&
               std::abs((i32)p[1] - (i32)clearG) <= TOLERANCE &&
               std::abs((i32)p[2] - (i32)clearB) <= TOLERANCE;
    };

    for (u32 y = 0; y < H; ++y) {
        const u32 ty = std::min(ShotStats::TILES - 1, y * ShotStats::TILES / H);
        for (u32 x = 0; x < W; ++x) {
            const u8* p = shot.rgba.data() + ((usize)y * W + x) * 4;
            const f32 l = lumaOf(p);
            sum += l;
            if (y * 2 < H) sumTop += l; else sumBottom += l;
            const u32 tx = std::min(ShotStats::TILES - 1, x * ShotStats::TILES / W);
            tileSum[ty * ShotStats::TILES + tx] += l;
            ++tileN[ty * ShotStats::TILES + tx];
            u64& th = st.tileHash[ty * ShotStats::TILES + tx];
            for (u32 k = 0; k < 3; ++k) { th ^= (u64)p[k]; th *= FNV_MUL; }
            auto side = [&](u32 which) {
                u64& sh = st.sideHash[which];
                for (u32 k = 0; k < 3; ++k) { sh ^= (u64)p[k]; sh *= FNV_MUL; }
            };
            if (y < ShotStats::EDGE)                 side(ShotStats::Top);
            if (y + ShotStats::EDGE >= H)            side(ShotStats::Bottom);
            if (x < ShotStats::EDGE)                 side(ShotStats::Left);
            if (x + ShotStats::EDGE >= W)            side(ShotStats::Right);
            if (!empty(p)) ++filled;
            else if (x < ShotStats::EDGE || y < ShotStats::EDGE ||
                     x + ShotStats::EDGE >= W || y + ShotStats::EDGE >= H)
                ++st.edgeHoles;
        }
    }

    // Рамка по краю — своим счётом: полоса в несколько точек в плитке
    // растворяется, а здесь видна.
    f64 edgeSum = 0.0;
    u32 edgeN = 0;
    for (u32 y = 0; y < H; ++y)
        for (u32 x = 0; x < W; ++x) {
            if (x >= ShotStats::EDGE && y >= ShotStats::EDGE &&
                x + ShotStats::EDGE < W && y + ShotStats::EDGE < H)
                continue;
            edgeSum += lumaOf(shot.rgba.data() + ((usize)y * W + x) * 4);
            ++edgeN;
        }
    st.edgeLuma = edgeN ? (f32)(edgeSum / (f64)edgeN) : 0.f;

    const f64 n = (f64)W * H;
    st.coverage   = (f32)((f64)filled / n);
    st.luma       = (f32)(sum / n);
    st.lumaTop    = (f32)(sumTop / (n / 2.0));
    st.lumaBottom = (f32)(sumBottom / (n / 2.0));
    for (u32 i = 0; i < ShotStats::TILES * ShotStats::TILES; ++i)
        st.tile[i] = tileN[i] ? (f32)(tileSum[i] / (f64)tileN[i]) : 0.f;
    return st;
}

f32 worstTile(const ShotStats& a, const ShotStats& b, u32* whichTile) {
    f32 worst = 0.f;
    u32 which = 0;
    for (u32 i = 0; i < ShotStats::TILES * ShotStats::TILES; ++i) {
        const f32 d = std::fabs(a.tile[i] - b.tile[i]);
        if (d > worst) { worst = d; which = i; }
    }
    if (whichTile) *whichTile = which;
    return worst;
}

const char* ShotStats::sideName(u32 side) {
    switch (side) {
        case Top:    return "верх";
        case Bottom: return "низ";
        case Left:   return "лево";
        case Right:  return "право";
        default:     return "?";
    }
}

u32 staleSides(const ShotStats& a, const ShotStats& b, u32* whichSide) {
    u32 same = 0;
    bool first = true;
    for (u32 i = 0; i < ShotStats::SIDES; ++i) {
        if (a.sideHash[i] != b.sideHash[i]) continue;
        ++same;
        if (first && whichSide) { *whichSide = i; first = false; }
    }
    return same;
}

u32 staleTiles(const ShotStats& a, const ShotStats& b, u32* whichTile) {
    u32 same = 0;
    bool first = true;
    for (u32 i = 0; i < ShotStats::TILES * ShotStats::TILES; ++i) {
        if (a.tileHash[i] != b.tileHash[i]) continue;
        ++same;
        if (first && whichTile) { *whichTile = i; first = false; }
    }
    return same;
}

std::string describe(const ShotStats& s) {
    char buf[200];
    std::snprintf(buf, sizeof(buf),
                  "%ux%u, не цветом очистки %.1f%% точек, пустых по краю %u, "
                  "яркость %.3f (верх %.3f, низ %.3f, рамка %.3f)",
                  s.width, s.height, (double)(s.coverage * 100.f), s.edgeHoles,
                  (double)s.luma, (double)s.lumaTop, (double)s.lumaBottom,
                  (double)s.edgeLuma);
    return buf;
}

} // namespace polygon
