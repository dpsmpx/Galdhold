/**
 * @file part_models.cpp
 * @brief Облик существ: воксельные модели частей скелета и меток.
 */
#include "part_models.h"
#include <algorithm>
#include <cmath>

namespace entity {

namespace {

using render::VoxelModel;

// ---- Цвет: 0xRRGGBBAA, как у блоков, предметов и оснастки ----

u32 shade(u32 c, f32 k) {
    auto ch = [&](u32 s) {
        const f32 v = (f32)((c >> s) & 0xFFu) * k;
        return (u32)std::clamp(v, 0.f, 255.f) << s;
    };
    return ch(24) | ch(16) | ch(8) | 0xFFu;
}

u32 mix(u32 a, u32 b, f32 t) {
    auto ch = [&](u32 s) {
        const f32 va = (f32)((a >> s) & 0xFFu), vb = (f32)((b >> s) & 0xFFu);
        return (u32)std::clamp(va + (vb - va) * t, 0.f, 255.f) << s;
    };
    return ch(24) | ch(16) | ch(8) | 0xFFu;
}

f32 luma(u32 c) {
    return 0.30f * (f32)((c >> 24) & 0xFFu) + 0.59f * (f32)((c >> 16) & 0xFFu) +
           0.11f * (f32)((c >> 8) & 0xFFu);
}

u32 hash3(i32 x, i32 y, i32 z, u32 seed) {
    u32 h = seed * 0x9E3779B1u;
    h ^= (u32)x * 374761393u;
    h ^= (u32)y * 668265263u;
    h ^= (u32)z * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
f32 rnd(i32 x, i32 y, i32 z, u32 seed) {
    return (f32)(hash3(x, y, z, seed) & 0xFFFFu) / 65535.f;
}

constexpr u32 WHITE_EYE = 0xF2F0EAFFu;
constexpr u32 SOCKET    = 0x16140FFFu;
constexpr u32 PINK      = 0xE6A2A0FFu;

/// Холст части: коробка из вокселей и кисти по её граням.
///
/// «Перед» — грань +Z. Узор ложится на ПЕРВЫЙ сплошной воксель со
/// стороны зрителя, а не на крайний слой коробки: у комка углы
/// срезаны, и лицо обязано лечь на то, что осталось.
struct Canvas {
    VoxelModel& m;
    i32 nx, ny, nz;
    i32 cx;   ///< левый из двух средних столбцов (или средний)

    Canvas(VoxelModel& model) : m(model), nx(model.sx), ny(model.sy), nz(model.sz),
                                cx((model.sx - 1) / 2) {}

    bool in(i32 x, i32 y, i32 z) const { return m.inside(x, y, z); }

    void fill(u32 c) {
        for (u32& v : m.cells) v = c;
    }
    void put(i32 x, i32 y, i32 z, u32 c) {
        if (in(x, y, z) && m.solid(x, y, z)) m.set(x, y, z, c);
    }
    void erase(i32 x, i32 y, i32 z) { m.set(x, y, z, 0u); }

    /// Ряды по высоте целиком: пояс, копыта, сапоги.
    void rows(i32 y0, i32 y1, u32 c) {
        for (i32 y = std::max(0, y0); y <= std::min(ny - 1, y1); ++y)
            for (i32 z = 0; z < nz; ++z)
                for (i32 x = 0; x < nx; ++x) put(x, y, z, c);
    }
    /// Передний воксель столбца (x, y), −1 — столбец пуст.
    i32 frontZ(i32 x, i32 y) const {
        for (i32 z = nz - 1; z >= 0; --z)
            if (m.solid(x, y, z)) return z;
        return -1;
    }
    /// Прямоугольник на лицевой грани.
    void front(i32 x0, i32 x1, i32 y0, i32 y1, u32 c) {
        for (i32 y = y0; y <= y1; ++y)
            for (i32 x = x0; x <= x1; ++x) {
                if (x < 0 || y < 0 || x >= nx || y >= ny) continue;
                const i32 z = frontZ(x, y);
                if (z >= 0) m.set(x, y, z, c);
            }
    }
    /// То же, симметрично относительно середины: пара глаз, ноздрей.
    void frontPair(i32 x0, i32 x1, i32 y0, i32 y1, u32 c) {
        front(x0, x1, y0, y1, c);
        front(nx - 1 - x1, nx - 1 - x0, y0, y1, c);
    }
    /// Прямоугольник на обеих боковых гранях (±X): глаза зверя.
    void sides(i32 z0, i32 z1, i32 y0, i32 y1, u32 c) {
        for (i32 y = y0; y <= y1; ++y)
            for (i32 z = z0; z <= z1; ++z) {
                put(0, y, z, c);
                put(nx - 1, y, z, c);
            }
    }
};

/// Узор, общий для левой и правой частей: одна модель на обе ноги.
u32 seedOf(const Part& p) {
    u32 kind = 0;
    switch (p.role) {
        case PartRole::UpperLegFL: case PartRole::UpperLegFR:
        case PartRole::UpperLegBL: case PartRole::UpperLegBR: kind = 1; break;
        case PartRole::LowerLegFL: case PartRole::LowerLegFR:
        case PartRole::LowerLegBL: case PartRole::LowerLegBR: kind = 2; break;
        case PartRole::UpperArmL: case PartRole::UpperArmR:   kind = 3; break;
        case PartRole::LowerArmL: case PartRole::LowerArmR:   kind = 4; break;
        default: kind = 10u + (u32)p.role; break;
    }
    return p.color * 0x85EBCA6Bu ^ kind * 0xC2B2AE35u;
}

bool isLowerLeg(PartRole r) {
    return r == PartRole::LowerLegFL || r == PartRole::LowerLegFR ||
           r == PartRole::LowerLegBL || r == PartRole::LowerLegBR;
}
bool isLowerArm(PartRole r) { return r == PartRole::LowerArmL || r == PartRole::LowerArmR; }

// ============================================================
// Голова
// ============================================================

/// Лицо человека: глаза с белками, нос, рот, волосы.
/// Ширина переносицы: между глазами обязано остаться лицо.
///
/// Глаза ставились долей ширины головы от края, и на голове в
/// двенадцать вокселей зрачки сходились вплотную — выходил один глаз
/// во весь лоб. Теперь их разводит переносица от середины, и чётность
/// её ширины совпадает с чётностью головы: лицо симметрично.
i32 bridge(i32 nx) {
    const i32 g = nx >= 12 ? 2 : 1;
    return (nx - g) % 2 == 0 ? g : g + 1;
}

void humanFace(Canvas& c, const Look& lk, u32 skin) {
    const bool glow = luma(lk.eye) > 150.f;
    const i32 eh = c.ny >= 12 ? 2 : 1;
    const i32 ew = c.nx >= 12 ? 2 : 1;
    const i32 ey = (i32)std::lround((f32)c.ny * 0.50f);
    // Внутренний край левого зрачка — у переносицы.
    const i32 in1 = (c.nx - bridge(c.nx)) / 2 - 1;
    const i32 in0 = in1 - ew + 1;

    // Глаз — белок снаружи и зрачок ближе к носу: так взгляд
    // смотрит вперёд, а не в стороны. У светящихся белков нет.
    if (!glow) c.frontPair(in0 - 1, in0 - 1, ey, ey + eh - 1, WHITE_EYE);
    c.frontPair(in0, in1, ey, ey + eh - 1, lk.eye);

    // Нос — одна ступенька тени, рот — полоса темнее кожи.
    const i32 mid0 = c.cx, mid1 = c.nx - 1 - c.cx;
    c.front(mid0, mid1, ey - 2, ey - 2, shade(skin, 0.84f));
    const i32 mw = std::max(1, c.nx / 6);
    const i32 my = std::max(1, (i32)std::lround((f32)c.ny * 0.22f));
    c.front(mid0 - mw + 1, mid1 + mw - 1, my, my, shade(skin, 0.58f));

    if (!lk.hair) return;

    // Волосы: макушка, затылок, виски над ушами и чёлка через воксель.
    const i32 ht = std::max(2, c.ny / 7);
    c.rows(c.ny - ht, c.ny - 1, lk.hair);
    for (i32 y = (i32)((f32)c.ny * 0.30f); y < c.ny; ++y)
        for (i32 x = 0; x < c.nx; ++x) {
            c.put(x, y, 0, lk.hair);
            c.put(x, y, 1, lk.hair);
        }
    for (i32 y = ey + eh; y < c.ny; ++y)
        for (i32 z = 0; z < c.nz - 2; ++z) {
            c.put(0, y, z, lk.hair);
            c.put(c.nx - 1, y, z, lk.hair);
        }
    for (i32 x = 0; x < c.nx; x += 2)
        c.front(x, x, c.ny - ht - 1, c.ny - ht - 1, lk.hair);
}

/// Череп: пустые глазницы, провал носа, оскал. Светлый «зрачок» —
/// огонь в глазнице: у босса взгляд виден издалека и в темноте.
void skullFace(Canvas& c, const Look& lk, u32 bone) {
    const bool glow = luma(lk.eye) > 150.f;
    const i32 sh = c.ny >= 12 ? 3 : 2;
    const i32 sw = c.nx >= 12 ? 3 : 2;
    const i32 ey = (i32)std::lround((f32)c.ny * 0.46f);
    const i32 in1 = (c.nx - bridge(c.nx)) / 2 - 1;
    const i32 ex = in1 - sw + 1;
    c.frontPair(ex, in1, ey, ey + sh - 1, SOCKET);
    if (glow) c.frontPair(ex + sw / 2, ex + sw / 2, ey + sh / 2 - (sh > 2 ? 0 : 1),
                          ey + sh / 2, lk.eye);

    c.front(c.cx, c.nx - 1 - c.cx, ey - 2, ey - 1, SOCKET);

    const i32 ty = std::max(1, (i32)std::lround((f32)c.ny * 0.18f));
    const i32 tw = std::max(2, c.nx / 4);
    for (i32 x = c.cx - tw + 1; x <= c.nx - 1 - c.cx + tw - 1; ++x)
        c.front(x, x, ty, ty, (x % 2) ? shade(bone, 1.08f) : SOCKET);
    c.front(c.cx - tw + 1, c.nx - 1 - c.cx + tw - 1, ty - 1, ty - 1, shade(bone, 0.62f));
}

/// Глаза зверя и птицы — по бокам, ближе к морде.
void sideEyes(Canvas& c, const Look& lk) {
    const i32 es = (c.ny >= 10 && c.nz >= 10) ? 2 : 1;
    const i32 ey = (i32)std::lround((f32)c.ny * 0.56f);
    const i32 ez = c.nz - 1 - std::max(1, (i32)std::lround((f32)c.nz * 0.22f));
    c.sides(ez - es + 1, ez, ey, ey + es - 1, lk.eye);
    // Блик: без него тёмный глаз на тёмной шерсти не виден вовсе.
    if (es > 1 && luma(lk.eye) < 150.f) c.sides(ez, ez, ey + es - 1, ey + es - 1, WHITE_EYE);
}

void paintHead(Canvas& c, const Rig& rig, const Part& p) {
    const Look& lk = rig.look;
    switch (lk.face) {
        case Face::Human: humanFace(c, lk, p.color); break;
        case Face::Skull: skullFace(c, lk, p.color); break;
        case Face::Beast:
        case Face::Bird:  sideEyes(c, lk); break;
        default: break;
    }
    if (lk.face == Face::Bird && lk.mark) {
        // Гребешок по темени, от лба к затылку.
        const i32 x0 = c.nx >= 6 ? c.cx - 1 : c.cx;
        for (i32 y = c.ny - 2; y < c.ny; ++y)
            for (i32 z = (i32)((f32)c.nz * 0.25f); z <= (i32)((f32)c.nz * 0.85f); ++z)
                for (i32 x = x0; x <= c.nx - 1 - x0; ++x) c.put(x, y, z, lk.mark);
    }
    if (lk.coat == Coat::Wool && lk.mark) {
        // Шапка руна на темени.
        for (i32 y = c.ny - 2; y < c.ny; ++y)
            for (i32 z = 0; z < (i32)((f32)c.nz * 0.6f); ++z)
                for (i32 x = 0; x < c.nx; ++x) c.put(x, y, z, lk.mark);
    }
}

// ============================================================
// Туловище
// ============================================================

/// Пятна ячейками по нескольку вокселей: соседние воксели одного
/// цвета сливаются в одну грань, и туловище не рассыпается на сотни
/// квадов, как рассыпалось бы от вокселя к вокселю.
template<typename F>
void cells(Canvas& c, i32 cell, u32 seed, F&& paint) {
    for (i32 y = 0; y < c.ny; ++y)
        for (i32 z = 0; z < c.nz; ++z)
            for (i32 x = 0; x < c.nx; ++x) {
                if (!c.m.solid(x, y, z)) continue;
                paint(x, y, z, rnd(x / cell, y / cell, z / cell, seed));
            }
}

bool onSurface(const Canvas& c, i32 x, i32 y, i32 z) {
    return x == 0 || y == 0 || z == 0 || x == c.nx - 1 || y == c.ny - 1 || z == c.nz - 1;
}
i32 boundaries(const Canvas& c, i32 x, i32 y, i32 z) {
    return (x == 0 || x == c.nx - 1) + (y == 0 || y == c.ny - 1) + (z == 0 || z == c.nz - 1);
}

/// Комок: скруглённый куб с лицом и бликом на макушке.
void blobBody(Canvas& c, const Look& lk, u32 color, u32 seed) {
    const f32 r = std::max(2.f, (f32)std::min({ c.nx, c.ny, c.nz }) * 0.26f);
    for (i32 y = 0; y < c.ny; ++y)
        for (i32 z = 0; z < c.nz; ++z)
            for (i32 x = 0; x < c.nx; ++x) {
                const glm::vec3 q{ (f32)x + 0.5f, (f32)y + 0.5f, (f32)z + 0.5f };
                const glm::vec3 lo{ r }, hi{ (f32)c.nx - r, (f32)c.ny - r, (f32)c.nz - r };
                const glm::vec3 d = q - glm::clamp(q, lo, hi);
                if (glm::dot(d, d) > r * r) c.erase(x, y, z);
            }
    if (lk.mark) {
        cells(c, 3, seed, [&](i32 x, i32 y, i32 z, f32 v) {
            if (y >= c.ny - 3 && v < 0.35f) c.put(x, y, z, lk.mark);
        });
    }
    const i32 ew = std::max(2, c.nx / 9), eh = std::max(2, c.ny / 7);
    const i32 ey = (i32)std::lround((f32)c.ny * 0.52f);
    const i32 ex = (i32)std::lround((f32)c.nx * 0.24f);
    c.frontPair(ex, ex + ew - 1, ey, ey + eh - 1, lk.eye);
    const i32 my = (i32)std::lround((f32)c.ny * 0.30f);
    c.front(c.cx - c.nx / 7, c.nx - 1 - c.cx + c.nx / 7, my, my, shade(color, 0.5f));
}

void paintTorso(Canvas& c, const Rig& rig, const Part& p, u32 seed) {
    const Look& lk = rig.look;
    if (lk.face == Face::Blob) { blobBody(c, lk, p.color, seed); return; }

    switch (lk.coat) {
        case Coat::Belted: {
            const i32 bh = std::max(1, c.ny / 9);
            const i32 by = std::max(0, c.ny / 12);
            if (lk.mark) {
                c.rows(by, by + bh - 1, lk.mark);
                c.front(c.cx, c.nx - 1 - c.cx, by, by + bh - 1, mix(lk.mark, 0xD8B040FFu, 0.7f));
            }
            // Ворот: вырез уголком, кожа под ним.
            if (lk.hands) {
                c.front(c.cx - 1, c.nx - c.cx, c.ny - 1, c.ny - 1, lk.hands);
                c.front(c.cx, c.nx - 1 - c.cx, c.ny - 2, c.ny - 2, lk.hands);
            }
            break;
        }
        case Coat::Ribs: {
            // Рёбра — тёмные щели через два ряда, грудина посередине.
            const u32 gap = lk.mark ? lk.mark : shade(p.color, 0.5f);
            const i32 y0 = (i32)((f32)c.ny * 0.35f), y1 = (i32)((f32)c.ny * 0.92f);
            for (i32 y = y0; y < y1; ++y) {
                if ((y - y0) % 3 != 2) continue;
                for (i32 x = 1; x < c.nx - 1; ++x) {
                    if (x == c.cx || x == c.nx - 1 - c.cx) continue;
                    c.put(x, y, c.nz - 1, gap);
                    c.put(x, y, 0, gap);
                }
                for (i32 z = 1; z < c.nz - 1; ++z) {
                    c.put(0, y, z, gap);
                    c.put(c.nx - 1, y, z, gap);
                }
            }
            break;
        }
        case Coat::Stone: {
            // Глыбы крупными ячейками: страж втрое выше человека, и
            // мелкая крапчатость стоила бы ему полутора тысяч граней.
            cells(c, 5, seed, [&](i32 x, i32 y, i32 z, f32 v) {
                const f32 k = v < 0.33f ? 0.88f : (v > 0.7f ? 1.1f : 1.f);
                c.put(x, y, z, shade(p.color, k));
            });
            // Трещины — редкие тёмные воксели на поверхности.
            for (i32 y = 0; y < c.ny; ++y)
                for (i32 z = 0; z < c.nz; ++z)
                    for (i32 x = 0; x < c.nx; ++x)
                        if (onSurface(c, x, y, z) && rnd(x, y, z, seed ^ 0xC4A1u) < 0.02f)
                            c.put(x, y, z, lk.mark ? lk.mark : shade(p.color, 0.6f));
            // Сердце камня — тем же светом, что глаза.
            if (luma(lk.eye) > 150.f) {
                const i32 s = std::max(2, c.nx / 10);
                const i32 hy = (i32)((f32)c.ny * 0.55f);
                c.front(c.cx - s + 1, c.nx - 1 - c.cx + s - 1, hy - s + 1, hy + s - 1, lk.eye);
            }
            break;
        }
        case Coat::Wool: {
            if (lk.mark)
                cells(c, 3, seed, [&](i32 x, i32 y, i32 z, f32 v) {
                    if (v < 0.45f) c.put(x, y, z, lk.mark);
                });
            // Края руна неровные: угол срезан всегда, ребро — клочьями.
            for (i32 y = 0; y < c.ny; ++y)
                for (i32 z = 0; z < c.nz; ++z)
                    for (i32 x = 0; x < c.nx; ++x) {
                        const i32 b = boundaries(c, x, y, z);
                        if (b >= 3 || (b == 2 && rnd(x, y, z, seed ^ 0x3001u) < 0.45f))
                            c.erase(x, y, z);
                    }
            break;
        }
        case Coat::Patched: {
            if (lk.mark)
                cells(c, 5, seed, [&](i32 x, i32 y, i32 z, f32 v) {
                    if (v < 0.38f) c.put(x, y, z, lk.mark);
                });
            break;
        }
        case Coat::Ridge: {
            // Тёмный хребет по всей длине, светлое брюхо.
            const i32 w = std::max(1, c.nx / 6);
            if (lk.mark)
                for (i32 y = c.ny - 2; y < c.ny; ++y)
                    for (i32 z = 0; z < c.nz; ++z)
                        for (i32 x = c.cx - w + 1; x <= c.nx - 1 - c.cx + w - 1; ++x)
                            c.put(x, y, z, lk.mark);
            c.rows(0, std::max(0, c.ny / 6 - 1), shade(p.color, 1.22f));
            break;
        }
        case Coat::Plain:
            break;
    }
}

// ============================================================
// Остальное: морда, уши, рога, хвост, ноги, руки
// ============================================================

void paintSnout(Canvas& c, const Rig& rig, const Part& p) {
    const Look& lk = rig.look;
    if (lk.face == Face::Bird) {
        // Клюв: кончик темнее, щель рта по бокам.
        const i32 tip = std::max(1, c.nz / 3);
        for (i32 z = c.nz - tip; z < c.nz; ++z)
            for (i32 y = 0; y < c.ny; ++y)
                for (i32 x = 0; x < c.nx; ++x) c.put(x, y, z, shade(p.color, 0.82f));
        if (c.ny >= 3)
            for (i32 z = 0; z < c.nz; ++z) {
                c.put(0, c.ny / 2, z, shade(p.color, 0.6f));
                c.put(c.nx - 1, c.ny / 2, z, shade(p.color, 0.6f));
            }
        return;
    }
    const u32 face = lk.nose ? lk.nose : p.color;
    c.front(0, c.nx - 1, 0, c.ny - 1, face);
    const i32 ny0 = (i32)std::lround((f32)c.ny * 0.55f);
    const i32 nx0 = std::max(0, (i32)std::lround((f32)c.nx * 0.22f));
    const i32 nw = c.nx >= 8 ? 2 : 1;
    c.frontPair(nx0, nx0 + nw - 1, ny0, ny0 + (c.ny >= 8 ? 1 : 0), shade(face, 0.35f));
    if (c.ny >= 4)
        c.front(1, c.nx - 2, std::max(0, c.ny / 5), std::max(0, c.ny / 5), shade(p.color, 0.55f));
}

void paintEar(Canvas& c, const Part& p) {
    const i32 x0 = c.nx >= 3 ? 1 : 0, x1 = c.nx >= 3 ? c.nx - 2 : c.nx - 1;
    const i32 y0 = c.ny >= 3 ? 1 : 0, y1 = c.ny >= 3 ? c.ny - 2 : c.ny - 1;
    c.front(x0, x1, y0, y1, mix(p.color, PINK, 0.45f));
}

void paintHorn(Canvas& c, const Part& p) {
    // Рог растёт наружу вдоль ±X — светлый кончик на внешнем конце.
    const i32 t = std::max(1, c.nx / 3);
    const bool outward = p.boxOffset.x > 0.f;
    for (i32 x = 0; x < c.nx; ++x) {
        const bool tip = outward ? (x >= c.nx - t) : (x < t);
        if (!tip) continue;
        for (i32 y = 0; y < c.ny; ++y)
            for (i32 z = 0; z < c.nz; ++z) c.put(x, y, z, mix(p.color, 0xFFFFFFFFu, 0.35f));
    }
}

void paintTail(Canvas& c, const Look& lk) {
    if (!lk.tailTip) return;
    // Хвост тянется назад, вдоль −Z: кончик у самого заднего края.
    const i32 t = std::max(1, c.nz / 3);
    for (i32 z = 0; z < t; ++z)
        for (i32 y = 0; y < c.ny; ++y)
            for (i32 x = 0; x < c.nx; ++x) c.put(x, y, z, lk.tailTip);
}

void paintFoot(Canvas& c, const Look& lk, u32 leg) {
    switch (lk.feet) {
        case Feet::Boots: {
            const u32 fc = lk.feetColor ? lk.feetColor : shade(leg, 0.5f);
            const i32 h = std::max(2, (i32)std::lround((f32)c.ny * 0.32f));
            c.rows(0, h - 1, fc);
            c.rows(h - 1, h - 1, shade(fc, 1.3f));   // отворот голенища
            break;
        }
        case Feet::Hooves: {
            const u32 fc = lk.feetColor ? lk.feetColor : shade(leg, 0.4f);
            const i32 h = std::max(1, (i32)std::lround((f32)c.ny * 0.16f));
            c.rows(0, h - 1, fc);
            // Раздвоенное копыто: щель спереди посередине.
            c.front(c.cx, c.nx - 1 - c.cx, 0, h - 1, shade(fc, 0.6f));
            break;
        }
        case Feet::Paws: {
            const u32 fc = lk.feetColor ? lk.feetColor : shade(leg, 0.75f);
            const i32 h = std::max(1, (i32)std::lround((f32)c.ny * 0.14f));
            c.rows(0, h - 1, fc);
            for (i32 x = 0; x < c.nx; x += 2) c.front(x, x, 0, 0, shade(fc, 0.5f));  // когти
            break;
        }
        case Feet::Talons:
            c.rows(0, 0, lk.feetColor ? lk.feetColor : shade(leg, 0.85f));
            break;
        case Feet::Plain:
            break;
    }
}

void paintHand(Canvas& c, const Look& lk, u32 sleeve) {
    if (!lk.hands) return;
    const i32 h = std::max(2, (i32)std::lround((f32)c.ny * 0.24f));
    c.rows(0, h - 1, lk.hands);
    c.rows(h, h, shade(sleeve, 0.78f));   // обшлаг
}

} // namespace

render::VoxelModel partModel(const Rig& rig, u8 partIndex) {
    VoxelModel m;
    m.voxelSize = render::MODEL_VOXEL;
    if (partIndex >= rig.count) return m;
    const Part& p = rig.parts[partIndex];
    if (!p.visible) return m;

    const glm::ivec3 n = voxelDims(p, render::MODEL_VOXEL);
    m.resize(n.x, n.y, n.z);
    Canvas c(m);
    const u32 base = p.color | 0xFFu;
    c.fill(base);
    const u32 seed = seedOf(p);

    switch (p.role) {
        case PartRole::Head:  paintHead(c, rig, p); break;
        case PartRole::Torso: paintTorso(c, rig, p, seed); break;
        case PartRole::Snout: paintSnout(c, rig, p); break;
        case PartRole::Ear:   paintEar(c, p); break;
        case PartRole::Horn:  paintHorn(c, p); break;
        case PartRole::Tail:  paintTail(c, rig.look); break;
        default:
            if (isLowerLeg(p.role)) paintFoot(c, rig.look, base);
            else if (isLowerArm(p.role)) paintHand(c, rig.look, base);
            break;
    }
    return m;
}

render::VoxelModel markerModel(Marker k) {
    VoxelModel m;
    m.voxelSize = render::MODEL_VOXEL;
    if (k == Marker::Quest) {
        // «!» в два вокселя шириной с тёмной каймой: жёлтое на
        // светлом небе без каймы не читается.
        constexpr u32 FILL = 0xFFD040FFu, EDGE = 0xB06810FFu;
        m.resize(4, 15, 2);
        auto glyph = [](i32 x, i32 y) {
            if (x < 1 || x > 2) return false;
            return (y >= 1 && y <= 2) || (y >= 5 && y <= 13);
        };
        for (i32 y = 0; y < 15; ++y)
            for (i32 x = 0; x < 4; ++x) {
                u32 c = 0;
                if (glyph(x, y)) c = FILL;
                else {
                    for (i32 dy = -1; dy <= 1 && !c; ++dy)
                        for (i32 dx = -1; dx <= 1 && !c; ++dx)
                            if (glyph(x + dx, y + dy)) c = EDGE;
                }
                for (i32 z = 0; z < 2; ++z) m.set(x, y, z, c);
            }
    } else {
        // Монета ребром к зрителю: золото, тёмный обод, чеканка.
        constexpr i32 N = 13;
        m.resize(N, N, 2);
        const f32 c0 = (f32)N * 0.5f;
        for (i32 y = 0; y < N; ++y)
            for (i32 x = 0; x < N; ++x) {
                const f32 dx = (f32)x + 0.5f - c0, dy = (f32)y + 0.5f - c0;
                const f32 r = std::sqrt(dx * dx + dy * dy);
                if (r > c0) continue;
                u32 c = r > c0 - 1.4f ? 0xB08020FFu : 0xF0C040FFu;
                if (std::fabs(dx) < 1.1f && std::fabs(dy) < 3.6f) c = 0xFFE890FFu;
                for (i32 z = 0; z < 2; ++z) m.set(x, y, z, c);
            }
    }
    return m;
}

} // namespace entity
