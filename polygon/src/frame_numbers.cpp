/**
 * @file frame_numbers.cpp
 * @brief Полигон: показанный кадр — числами.
 */
#include "frame_numbers.h"
#include "render/iso_png.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace polygon {

namespace {

/// Разница двух точек: сумма модулей по трём каналам, 0..765.
inline i32 diff3(const u8* a, const u8* b) {
    return std::abs((i32)a[0] - (i32)b[0]) + std::abs((i32)a[1] - (i32)b[1]) +
           std::abs((i32)a[2] - (i32)b[2]);
}

inline f32 luma(const u8* p) {
    return 0.299f * (f32)p[0] + 0.587f * (f32)p[1] + 0.114f * (f32)p[2];
}

/// Цвет заливки: допуск на округление при её записи.
inline bool isFill(const u8* p, const u8* fill) {
    return std::abs((i32)p[0] - (i32)fill[0]) <= 2 && std::abs((i32)p[1] - (i32)fill[1]) <= 2 &&
           std::abs((i32)p[2] - (i32)fill[2]) <= 2;
}

/// Дневное небо: синее намного сильнее красного и зелёного. Сине-серые
/// плитки площадки (98, 105, 120) и вода (129, 170, 209) — не оно,
/// небо — (122, 167, 235) в зените и (138, 181, 231) у горизонта.
inline bool isSky(const u8* p) {
    return (i32)p[2] > (i32)p[0] + 70 && (i32)p[2] > (i32)p[1] + 35 && luma(p) > 100.f;
}

/// Сколько точек подряд отличаются от соседа так, что это видно.
constexpr i32 DETAIL_STEP = 24;
/// Нижний предел мерки шва: в ровном кадре (небо) разница соседних
/// полос почти ноль, и деление на неё раздувало бы любой шум у края.
constexpr f32 SEAM_FLOOR = 2.f;

} // namespace

FrameNumbers frameNumbers(const vk::Context::FrameCapture& c) {
    FrameNumbers n;
    const u32 w = c.width, h = c.height;
    n.width = w;
    n.height = h;
    if (w < 4 || h < 4 || c.rgba.size() < (usize)w * h * 4) return n;
    const u8* img = c.rgba.data();
    auto px = [&](u32 x, u32 y) { return img + ((usize)y * w + x) * 4; };

    // ---- Всё по точкам: заливка, яркость, тёмное, подробность ----
    f64 lumaSum = 0.0;
    u64 dark = 0, detail = 0;
    for (u32 y = 0; y < h; ++y) {
        for (u32 x = 0; x < w; ++x) {
            const u8* p = px(x, y);
            const f32 l = luma(p);
            lumaSum += l;
            if (l < 8.f) ++dark;
            if (c.prefilled && isFill(p, c.fill)) ++n.unpainted;
            if (x + 1 < w && diff3(p, p + 4) > DETAIL_STEP) ++detail;
        }
    }
    const f64 total = (f64)w * h;
    n.meanLuma  = (f32)(lumaSum / total);
    n.darkShare = (f32)((f64)dark / total);
    n.detail    = (f32)((f64)detail / ((f64)(w - 1) * h));

    // ---- Кайма заливки у каждого края ----
    if (c.prefilled && n.unpainted) {
        auto colFill = [&](u32 x) {
            for (u32 y = 0; y < h; ++y) if (!isFill(px(x, y), c.fill)) return false;
            return true;
        };
        auto rowFill = [&](u32 y) {
            for (u32 x = 0; x < w; ++x) if (!isFill(px(x, y), c.fill)) return false;
            return true;
        };
        while (n.unpaintedEdge[FrameNumbers::Left] < w &&
               colFill(n.unpaintedEdge[FrameNumbers::Left])) ++n.unpaintedEdge[FrameNumbers::Left];
        while (n.unpaintedEdge[FrameNumbers::Right] < w &&
               colFill(w - 1 - n.unpaintedEdge[FrameNumbers::Right])) ++n.unpaintedEdge[FrameNumbers::Right];
        while (n.unpaintedEdge[FrameNumbers::Top] < h &&
               rowFill(n.unpaintedEdge[FrameNumbers::Top])) ++n.unpaintedEdge[FrameNumbers::Top];
        while (n.unpaintedEdge[FrameNumbers::Bottom] < h &&
               rowFill(h - 1 - n.unpaintedEdge[FrameNumbers::Bottom])) ++n.unpaintedEdge[FrameNumbers::Bottom];
    }

    // ---- Небо сверху и снизу ----
    {
        u64 top = 0, bottom = 0;
        const u32 topRows = std::max(1u, h / 8), bottomRows = std::max(1u, h / 4);
        for (u32 y = 0; y < topRows; ++y)
            for (u32 x = 0; x < w; ++x) top += isSky(px(x, y)) ? 1 : 0;
        for (u32 y = h - bottomRows; y < h; ++y)
            for (u32 x = 0; x < w; ++x) bottom += isSky(px(x, y)) ? 1 : 0;
        n.skyTop    = (f32)((f64)top / ((f64)topRows * w));
        n.skyBottom = (f32)((f64)bottom / ((f64)bottomRows * w));
    }

    // ---- Шов у края ----
    //
    // Крайний столбец против соседнего — к тому же между следующими
    // двумя парами у того же края. Растянутая сцена меняется от столбца
    // к столбцу ровно, и отношение около единицы; выборка за краем
    // занятой части картинки сцены даёт крайнюю полосу чужого цвета, и
    // отношение — в разы больше. Мерка по середине кадра этого не
    // видела: там свои края блоков, и полоса в одну точку тонула в них.
    {
        auto colDiff = [&](u32 x0, u32 x1) {
            f64 s = 0.0;
            for (u32 y = 0; y < h; ++y) s += diff3(px(x0, y), px(x1, y));
            return (f32)(s / h);
        };
        auto rowDiff = [&](u32 y0, u32 y1) {
            f64 s = 0.0;
            for (u32 x = 0; x < w; ++x) s += diff3(px(x, y0), px(x, y1));
            return (f32)(s / w);
        };
        auto ratio = [](f32 edge, f32 next1, f32 next2) {
            return edge / std::max(SEAM_FLOOR, 0.5f * (next1 + next2));
        };
        n.seam[FrameNumbers::Left]   = ratio(colDiff(0, 1), colDiff(1, 2), colDiff(2, 3));
        n.seam[FrameNumbers::Right]  = ratio(colDiff(w - 1, w - 2), colDiff(w - 2, w - 3),
                                             colDiff(w - 3, w - 4));
        n.seam[FrameNumbers::Top]    = ratio(rowDiff(0, 1), rowDiff(1, 2), rowDiff(2, 3));
        n.seam[FrameNumbers::Bottom] = ratio(rowDiff(h - 1, h - 2), rowDiff(h - 2, h - 3),
                                             rowDiff(h - 3, h - 4));
    }

    // ---- Сетка средних цветов ----
    {
        constexpr u32 GW = FrameNumbers::GRID_W, GH = FrameNumbers::GRID_H;
        n.grid.assign(GW * GH * 3, 0.f);
        for (u32 gy = 0; gy < GH; ++gy) {
            const u32 y0 = h * gy / GH, y1 = std::max(y0 + 1, h * (gy + 1) / GH);
            for (u32 gx = 0; gx < GW; ++gx) {
                const u32 x0 = w * gx / GW, x1 = std::max(x0 + 1, w * (gx + 1) / GW);
                f64 s[3] = {};
                for (u32 y = y0; y < y1; ++y)
                    for (u32 x = x0; x < x1; ++x) {
                        const u8* p = px(x, y);
                        s[0] += p[0]; s[1] += p[1]; s[2] += p[2];
                    }
                const f64 cnt = (f64)(y1 - y0) * (x1 - x0);
                for (u32 ch = 0; ch < 3; ++ch)
                    n.grid[(gy * GW + gx) * 3 + ch] = (f32)(s[ch] / cnt);
            }
        }
    }
    return n;
}

f32 gridDistance(const FrameNumbers& a, const FrameNumbers& b) {
    if (a.grid.empty() || a.grid.size() != b.grid.size()) return 255.f;
    f64 s = 0.0;
    for (usize i = 0; i < a.grid.size(); ++i) s += std::fabs(a.grid[i] - b.grid[i]);
    return (f32)(s / (f64)a.grid.size());
}

f32 gridWorstCell(const FrameNumbers& a, const FrameNumbers& b) {
    if (a.grid.empty() || a.grid.size() != b.grid.size()) return 255.f;
    f32 worst = 0.f;
    for (usize i = 0; i + 2 < a.grid.size(); i += 3) {
        const f32 d = (std::fabs(a.grid[i] - b.grid[i]) + std::fabs(a.grid[i + 1] - b.grid[i + 1]) +
                       std::fabs(a.grid[i + 2] - b.grid[i + 2])) / 3.f;
        worst = std::max(worst, d);
    }
    return worst;
}

std::string describe(const FrameNumbers& n) {
    char buf[320];
    std::snprintf(buf, sizeof(buf),
                  "%ux%u: незакрашено %u (кайма Л%u П%u В%u Н%u), яркость %.0f, тёмного %.1f%%, "
                  "неба сверху %.0f%% и снизу %.0f%%, подробность %.1f%%, шов Л%.1f П%.1f В%.1f Н%.1f",
                  n.width, n.height, n.unpainted,
                  n.unpaintedEdge[FrameNumbers::Left], n.unpaintedEdge[FrameNumbers::Right],
                  n.unpaintedEdge[FrameNumbers::Top], n.unpaintedEdge[FrameNumbers::Bottom],
                  (double)n.meanLuma, (double)n.darkShare * 100.0, (double)n.skyTop * 100.0,
                  (double)n.skyBottom * 100.0, (double)n.detail * 100.0,
                  (double)n.seam[FrameNumbers::Left], (double)n.seam[FrameNumbers::Right],
                  (double)n.seam[FrameNumbers::Top], (double)n.seam[FrameNumbers::Bottom]);
    return buf;
}

bool saveShot(const vk::Context::FrameCapture& c, const std::string& path) {
    if (c.width == 0 || c.height == 0) return false;
    std::vector<u8> rgb((usize)c.width * c.height * 3);
    for (usize i = 0, j = 0; j < rgb.size(); i += 4, j += 3) {
        rgb[j] = c.rgba[i];
        rgb[j + 1] = c.rgba[i + 1];
        rgb[j + 2] = c.rgba[i + 2];
    }
    return render::writePngFile(path.c_str(), rgb.data(), c.width, c.height);
}

} // namespace polygon
