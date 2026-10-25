/**
 * @file logo_icon.cpp
 * @brief Значок игры из вектора логотипа (logo_icon.h).
 */
#include "logo_icon.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace ui {

namespace {

// Грани — те же, что в docs/brand/galdhold_logo.svg (сверку держит
// проверка testLogoIconFromVector): вершины, градиент и порядок.
const f32 POINTS[] = {
    // g-wall
    79.0f, 117.5f, 119.0f, 138.0f, 119.0f, 309.5f, 79.0f, 331.5f,
    // g-floor
    79.0f, 331.5f, 119.0f, 309.5f, 177.0f, 340.0f, 177.0f, 388.0f,
    // g-top
    24.5f, 69.0f, 117.5f, 27.0f, 271.0f, 99.0f, 191.5f, 140.0f, 90.0f, 91.5f, 80.5f, 96.5f,
    // g-bar-end
    271.0f, 99.0f, 271.0f, 131.5f, 191.5f, 174.5f, 191.5f, 140.0f,
    // g-bar-front
    80.5f, 96.5f, 90.0f, 91.5f, 191.5f, 140.0f, 191.5f, 174.5f, 79.0f, 117.5f,
    // g-front
    24.5f, 69.0f, 80.5f, 96.5f, 79.0f, 117.5f, 79.0f, 331.5f, 177.0f, 388.0f, 177.0f, 340.0f,
    177.5f, 305.5f, 144.0f, 287.0f, 144.0f, 240.0f, 225.5f, 281.5f, 226.0f, 499.0f, 24.0f, 384.5f,
    // h-side-up
    326.5f, 76.0f, 367.0f, 95.0f, 367.0f, 210.5f, 326.5f, 185.5f,
    // h-side-low
    326.5f, 291.0f, 367.0f, 269.0f, 367.0f, 433.0f, 326.5f, 411.0f,
    // h-bar-top
    234.0f, 234.5f, 326.5f, 185.5f, 367.0f, 210.5f, 276.0f, 259.0f,
    // h-arm-top
    144.0f, 240.0f, 191.0f, 213.5f, 234.0f, 234.5f, 276.0f, 259.0f, 225.5f, 281.5f,
    // h-front
    225.5f, 281.5f, 276.0f, 259.0f, 367.0f, 210.5f, 367.0f, 95.0f, 326.5f, 76.0f, 431.0f, 24.0f,
    431.0f, 392.0f, 367.0f, 433.0f, 367.0f, 269.0f, 276.0f, 319.0f, 276.0f, 468.5f, 226.0f, 499.0f,
};

const LogoFace FACES[] = {
    { 0, 4, 152.9f, 175.7f, 34.6f, 282.0f, 0x051120U, 0x071832U },    // g-wall
    { 4, 4, 172.9f, 329.2f, 89.8f, 360.3f, 0x0a1930U, 0x102443U },    // g-floor
    { 8, 6, 130.1f, 27.2f, 128.3f, 139.0f, 0x23385aU, 0x284066U },    // g-top
    { 14, 4, 238.1f, 162.2f, 224.6f, 111.3f, 0x0a1a32U, 0x0c1e38U },  // g-bar-end
    { 18, 5, 119.7f, 161.4f, 131.1f, 99.0f, 0x11233fU, 0x142845U },   // g-bar-front
    { 23, 12, 42.3f, 397.9f, 199.3f, 183.4f, 0x0d1e39U, 0x142846U },  // g-front
    { 35, 4, 327.5f, 196.6f, 365.1f, 89.6f, 0x80868cU, 0x979ba2U },   // h-side-up
    { 39, 4, 311.0f, 302.3f, 392.9f, 414.0f, 0x4e5359U, 0x7c8187U },  // h-side-low
    { 43, 4, 307.4f, 182.4f, 294.4f, 262.0f, 0xabadb2U, 0xdcdde0U },  // h-bar-top
    { 47, 5, 206.1f, 210.1f, 222.3f, 282.2f, 0x7c8086U, 0xc9cbd0U },  // h-arm-top
    { 52, 12, 353.0f, 483.7f, 299.3f, 39.9f, 0x777b82U, 0xd0d1d5U },  // h-front
};
constexpr u32 FACE_COUNT = (u32)(sizeof(FACES) / sizeof(FACES[0]));
static_assert(FACE_COUNT < 128, "номер грани — в байте со знаком");

/// Цвет грани в точке рисунка: градиент по проекции на его ось.
void faceColor(const LogoFace& f, f32 x, f32 y, f32 out[3]) {
    const f32 dx = f.x2 - f.x1, dy = f.y2 - f.y1;
    const f32 len2 = dx * dx + dy * dy;
    const f32 t = len2 > 0.f ? std::clamp(((x - f.x1) * dx + (y - f.y1) * dy) / len2, 0.f, 1.f) : 0.f;
    for (i32 c = 0; c < 3; ++c) {
        const f32 a = (f32)((f.from >> (16 - 8 * c)) & 0xFFu);
        const f32 b = (f32)((f.to >> (16 - 8 * c)) & 0xFFu);
        out[c] = a + (b - a) * t;
    }
}

} // namespace

const LogoFace* logoFaces(u32& count) {
    count = FACE_COUNT;
    return FACES;
}

const f32* logoPoints(u32& count) {
    count = (u32)(sizeof(POINTS) / sizeof(POINTS[0]));
    return POINTS;
}

void drawLogoIcon(i32 size, std::vector<u8>& rgba) {
    rgba.assign(size > 0 ? (usize)size * (usize)size * 4 : 0, 0);
    if (size <= 0) return;

    // Сглаживание — выборками 4 × 4 на пиксель; грани заливаются
    // строками выборок, поверх друг друга в порядке рисования, как у
    // рисунка. Общие рёбра соседних граней — те же вершины: правило
    // полуоткрытого отрезка отдаёт каждую выборку ровно одной грани, и
    // щелей между гранями нет.
    constexpr i32 SS = 4;
    const i32 n = size * SS;
    const f32 fn = (f32)n;
    // Поле — скруглённый квадрат во весь значок; монограмма — на
    // четыре пятых его высоты посередине.
    const f32 radius = 0.18f * fn;
    const f32 scale = 0.8f * fn / LOGO_H;
    const f32 ox = 0.5f * (fn - LOGO_W * scale), oy = 0.5f * (fn - LOGO_H * scale);

    std::vector<i8> row((usize)n);
    std::vector<f32> acc((usize)size * 4);
    std::vector<f32> xs;
    for (i32 py = 0; py < size; ++py) {
        std::fill(acc.begin(), acc.end(), 0.f);
        for (i32 sy = py * SS; sy < (py + 1) * SS; ++sy) {
            const f32 cy = (f32)sy + 0.5f;
            const f32 ly = (cy - oy) / scale;
            std::fill(row.begin(), row.end(), (i8)-1);
            for (u32 fi = 0; fi < FACE_COUNT; ++fi) {
                const LogoFace& f = FACES[fi];
                xs.clear();
                for (u32 k = 0; k < f.count; ++k) {
                    const f32* a = &POINTS[2 * (f.first + k)];
                    const f32* b = &POINTS[2 * (f.first + (k + 1) % f.count)];
                    if ((a[1] <= ly) == (b[1] <= ly)) continue;
                    xs.push_back(a[0] + (ly - a[1]) * (b[0] - a[0]) / (b[1] - a[1]));
                }
                std::sort(xs.begin(), xs.end());
                for (usize k = 0; k + 1 < xs.size(); k += 2) {
                    const i32 s0 = std::max(0, (i32)std::ceil(xs[k] * scale + ox - 0.5f));
                    const i32 s1 = std::min(n, (i32)std::ceil(xs[k + 1] * scale + ox - 0.5f));
                    for (i32 sx = s0; sx < s1; ++sx) row[(usize)sx] = (i8)fi;
                }
            }
            for (i32 sx = 0; sx < n; ++sx) {
                const f32 cx = (f32)sx + 0.5f;
                // Поле: углы скруглены по кругу `radius`.
                const f32 qx = std::max(std::max(radius - cx, cx - (fn - radius)), 0.f);
                const f32 qy = std::max(std::max(radius - cy, cy - (fn - radius)), 0.f);
                if (qx * qx + qy * qy > radius * radius) continue;
                f32 c[3] = { 255.f, 255.f, 255.f };
                if (row[(usize)sx] >= 0)
                    faceColor(FACES[row[(usize)sx]], (cx - ox) / scale, ly, c);
                f32* p = &acc[(usize)(sx / SS) * 4];
                p[0] += c[0];
                p[1] += c[1];
                p[2] += c[2];
                p[3] += 1.f;
            }
        }
        for (i32 px = 0; px < size; ++px) {
            const f32* p = &acc[(usize)px * 4];
            u8* o = &rgba[((usize)py * (usize)size + (usize)px) * 4];
            if (p[3] <= 0.f) continue;
            for (i32 c = 0; c < 3; ++c) o[c] = (u8)std::lround(p[c] / p[3]);
            o[3] = (u8)std::lround(255.f * p[3] / (f32)(SS * SS));
        }
    }
}

namespace {
void put16(std::vector<u8>& o, u32 v) { o.push_back((u8)v); o.push_back((u8)(v >> 8)); }
void put32(std::vector<u8>& o, u32 v) { put16(o, v & 0xFFFFu); put16(o, v >> 16); }
} // namespace

void encodeLogoIco(std::vector<u8>& out) {
    constexpr u32 COUNT = (u32)(sizeof(LOGO_ICO_SIZES) / sizeof(LOGO_ICO_SIZES[0]));
    constexpr u32 DIR = 6, ENTRY = 16, HEADER = 40;
    out.clear();
    // Каталог: зарезервировано, тип 1 — значок, число кадров.
    put16(out, 0);
    put16(out, 1);
    put16(out, COUNT);
    u32 offset = DIR + ENTRY * COUNT;
    for (i32 size : LOGO_ICO_SIZES) {
        const u32 maskRow = ((u32)size + 31u) / 32u * 4u;
        const u32 bytes = HEADER + (u32)size * (u32)size * 4u + maskRow * (u32)size;
        out.push_back((u8)(size >= 256 ? 0 : size));   // 0 — 256
        out.push_back((u8)(size >= 256 ? 0 : size));
        out.push_back(0);                               // палитры нет
        out.push_back(0);
        put16(out, 1);                                  // плоскости
        put16(out, 32);                                 // бит на пиксель
        put32(out, bytes);
        put32(out, offset);
        offset += bytes;
    }
    std::vector<u8> rgba;
    for (i32 size : LOGO_ICO_SIZES) {
        drawLogoIcon(size, rgba);
        const u32 s = (u32)size;
        const u32 maskRow = (s + 31u) / 32u * 4u;
        // BITMAPINFOHEADER: высота — двойная (цвет и маска).
        put32(out, HEADER);
        put32(out, s);
        put32(out, s * 2u);
        put16(out, 1);
        put16(out, 32);
        put32(out, 0);                                  // BI_RGB
        put32(out, s * s * 4u + maskRow * s);
        put32(out, 0); put32(out, 0); put32(out, 0); put32(out, 0);
        for (u32 y = s; y-- > 0;)                      // строки снизу вверх
            for (u32 x = 0; x < s; ++x) {
                const u8* p = &rgba[((usize)y * s + x) * 4];
                out.push_back(p[2]);
                out.push_back(p[1]);
                out.push_back(p[0]);
                out.push_back(p[3]);
            }
        for (u32 y = s; y-- > 0;) {
            std::vector<u8> row(maskRow, 0);
            for (u32 x = 0; x < s; ++x)
                if (rgba[((usize)y * s + x) * 4 + 3] == 0) row[x / 8] |= (u8)(0x80u >> (x % 8));
            out.insert(out.end(), row.begin(), row.end());
        }
    }
}

} // namespace ui
