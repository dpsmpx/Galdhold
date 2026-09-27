/**
 * @file control_icons.cpp
 * @brief Интерфейс: значки и подложки кнопок управления, пиксельные.
 */
#include "control_icons.h"
#include "ui_atlas.h"
#include "../config/settings.h"
#include <algorithm>
#include <cmath>

namespace ui {

namespace {

// ---- Палитра: одна на все значки ----
//
// Светлый и тень — те же тона, что у основного и вторичного текста
// интерфейса (ui_theme.h), глубокая тень на ступень ниже, контур —
// цвет «чернил» темы. Своих цветов у значков нет: пять тонов на всё.
enum Tone : u8 { Empty = 0, Light, Shade, Deep, Ink, TONE_COUNT };

struct Rgba { u8 r, g, b, a; };
constexpr Rgba ICON_TONES[TONE_COUNT] = {
    {   0,   0,   0,   0 },
    { 242, 245, 250, 255 },   // TextPrimary
    { 170, 180, 198, 255 },   // TextSecondary
    { 108, 118, 134, 255 },
    {  14,  18,  25, 255 },   // Ink
};

/// Холст значка. Фигуры рисуются по центрам пикселей: пиксель (x, y)
/// закрашен, если его центр (x + 0.5, y + 0.5) внутри фигуры.
struct Canvas {
    static constexpr int N = (int)CONTROL_ICON_PX;
    u8 px[N][N]{};

    template <class Inside>
    void fill(Tone t, Inside&& inside) {
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
                if (inside((f32)x + 0.5f, (f32)y + 0.5f)) px[y][x] = t;
    }
    /// Отрезок толщиной `w`.
    void line(f32 x0, f32 y0, f32 x1, f32 y1, f32 w, Tone t) {
        const f32 dx = x1 - x0, dy = y1 - y0;
        const f32 len2 = std::max(dx * dx + dy * dy, 1e-6f);
        const f32 r2 = w * w * 0.25f;
        fill(t, [&](f32 x, f32 y) {
            f32 k = ((x - x0) * dx + (y - y0) * dy) / len2;
            k = std::clamp(k, 0.f, 1.f);
            const f32 ex = x0 + dx * k - x, ey = y0 + dy * k - y;
            return ex * ex + ey * ey <= r2;
        });
    }
    void disc(f32 cx, f32 cy, f32 r, Tone t) {
        fill(t, [&](f32 x, f32 y) { return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r; });
    }
    void ellipse(f32 cx, f32 cy, f32 rx, f32 ry, Tone t) {
        fill(t, [&](f32 x, f32 y) {
            const f32 a = (x - cx) / rx, b = (y - cy) / ry;
            return a * a + b * b <= 1.f;
        });
    }
    /// Прямоугольник по пикселям, границы включительно.
    void rect(int x0, int y0, int x1, int y1, Tone t) {
        for (int y = std::max(0, y0); y <= std::min(N - 1, y1); ++y)
            for (int x = std::max(0, x0); x <= std::min(N - 1, x1); ++x) px[y][x] = t;
    }
    void dot(int x, int y, Tone t) { if (x >= 0 && y >= 0 && x < N && y < N) px[y][x] = t; }

    /// Контур: пустой пиксель, соседний (по восьми направлениям) с
    /// закрашенным, становится чернилами. Один контур на всё — так
    /// значок читается на любой подложке, светлой и тёмной.
    void outline() {
        u8 out[N][N];
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x) {
                out[y][x] = px[y][x];
                if (px[y][x] != Empty) continue;
                bool near = false;
                for (int dy = -1; dy <= 1 && !near; ++dy)
                    for (int dx = -1; dx <= 1 && !near; ++dx) {
                        const int xx = x + dx, yy = y + dy;
                        if (xx < 0 || yy < 0 || xx >= N || yy >= N) continue;
                        const u8 v = px[yy][xx];
                        near = v != Empty && v != Ink;
                    }
                if (near) out[y][x] = Ink;
            }
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x) px[y][x] = out[y][x];
    }
};

// ---- Рисунки ----
//
// Координаты — в пикселях клетки 16×16; сам рисунок держится в
// 1.5..14.5, чтобы контуру осталось место по краю.

void sword(Canvas& c, f32 tipX, f32 tipY, f32 hiltX, f32 hiltY) {
    // Клинок от гарды к острию, гарда поперёк, рукоять за ней.
    const f32 dx = tipX - hiltX, dy = tipY - hiltY;
    const f32 len = std::sqrt(dx * dx + dy * dy);
    const f32 ux = dx / len, uy = dy / len;       // вдоль клинка
    const f32 px = -uy, py = ux;                   // поперёк
    c.line(hiltX, hiltY, tipX, tipY, 2.3f, Light);
    c.line(hiltX + px * 2.6f, hiltY + py * 2.6f,
           hiltX - px * 2.6f, hiltY - py * 2.6f, 1.6f, Shade);
    c.line(hiltX, hiltY, hiltX - ux * 2.6f, hiltY - uy * 2.6f, 1.6f, Deep);
    c.disc(hiltX - ux * 3.6f, hiltY - uy * 3.6f, 1.1f, Light);
}

void drawAttack(Canvas& c)   { sword(c, 13.2f, 2.8f, 6.0f, 10.0f); }

void drawFinisher(Canvas& c) {
    sword(c, 10.6f, 5.4f, 5.4f, 10.6f);
    // Вспышка у острия: четырёхлучевая звезда.
    c.fill(Light, [](f32 x, f32 y) {
        const f32 ax = std::fabs(x - 11.8f), ay = std::fabs(y - 4.2f);
        return ax + ay <= 3.0f && (ax < 0.8f || ay < 0.8f || ax + ay <= 1.6f);
    });
}

void drawJump(Canvas& c) {
    c.line(3.6f, 8.4f, 8.0f, 4.0f, 2.3f, Light);
    c.line(8.0f, 4.0f, 12.4f, 8.4f, 2.3f, Light);
    c.line(8.0f, 4.6f, 8.0f, 11.2f, 2.3f, Light);
    c.rect(3, 13, 12, 13, Shade);
}

void drawBreak(Canvas& c) {
    c.line(3.0f, 13.0f, 10.2f, 5.8f, 1.8f, Shade);
    c.line(5.4f, 3.0f, 10.4f, 4.6f, 2.1f, Light);
    c.line(10.4f, 4.6f, 13.0f, 9.6f, 2.1f, Light);
}

void drawPlace(Canvas& c) {
    // Блок в изометрии: верх светлый, левый бок в тени, правый глубже.
    const f32 cx = 6.8f, top = 6.4f;
    c.fill(Shade, [&](f32 x, f32 y) {
        if (x < cx - 4.2f || x > cx) return false;
        const f32 edge = top + (x - (cx - 4.2f)) * 0.5f;
        return y >= edge && y <= edge + 5.2f;
    });
    c.fill(Deep, [&](f32 x, f32 y) {
        if (x < cx || x > cx + 4.2f) return false;
        const f32 edge = top + 2.1f - (x - cx) * 0.5f;
        return y >= edge && y <= edge + 5.2f;
    });
    c.fill(Light, [&](f32 x, f32 y) {
        return std::fabs(x - cx) / 4.2f + std::fabs(y - top) / 2.1f <= 1.f;
    });
    // Плюс — «поставить».
    c.rect(11, 3, 14, 4, Light);
    c.rect(12, 2, 13, 5, Light);
}

void drawUseItem(Canvas& c) {
    c.disc(8.0f, 10.2f, 4.4f, Shade);
    c.fill(Light, [](f32 x, f32 y) {
        return (x - 8.f) * (x - 8.f) + (y - 10.2f) * (y - 10.2f) <= 4.4f * 4.4f && y >= 9.6f;
    });
    c.rect(7, 3, 8, 6, Shade);
    c.rect(6, 2, 9, 2, Deep);
    c.dot(6, 8, Light);
}

void drawInteract(Canvas& c) {
    c.rect(5, 8, 11, 12, Light);
    c.dot(5, 12, Empty);
    c.dot(11, 12, Empty);
    c.rect(6, 13, 10, 13, Light);
    c.rect(5, 5, 5, 8, Light);
    c.rect(7, 3, 7, 8, Light);
    c.rect(9, 3, 9, 8, Light);
    c.rect(11, 4, 11, 8, Light);
    c.line(4.4f, 11.0f, 2.6f, 8.4f, 1.6f, Light);
    // Складки ладони — тенью, чтобы пальцы не слипались в брусок.
    c.rect(6, 9, 6, 9, Shade);
    c.rect(8, 9, 8, 9, Shade);
    c.rect(10, 9, 10, 9, Shade);
}

void drawCamera(Canvas& c) {
    c.ellipse(8.0f, 8.0f, 6.4f, 3.9f, Light);
    c.disc(8.0f, 8.0f, 2.7f, Shade);
    c.disc(8.0f, 8.0f, 1.3f, Ink);
    c.dot(7, 7, Light);
}

void drawDash(Canvas& c) {
    // Задний шеврон — тоном ниже: след рывка, а не две одинаковые
    // стрелки.
    c.line(3.6f, 4.0f, 7.6f, 8.0f, 2.2f, Shade);
    c.line(7.6f, 8.0f, 3.6f, 12.0f, 2.2f, Shade);
    c.line(9.0f, 4.0f, 13.0f, 8.0f, 2.2f, Light);
    c.line(13.0f, 8.0f, 9.0f, 12.0f, 2.2f, Light);
}

void drawBlock(Canvas& c) {
    c.fill(Light, [](f32 x, f32 y) {
        if (y < 2.f || y > 14.f) return false;
        const f32 half = y <= 8.f ? 5.6f : 5.6f * (14.f - y) / 6.f;
        return std::fabs(x - 8.f) <= half;
    });
    c.fill(Shade, [](f32 x, f32 y) {
        return x > 7.f && x < 9.f && y > 3.f && y < 12.5f;
    });
    c.fill(Shade, [](f32 x, f32 y) {
        return y > 6.f && y < 8.f && x > 4.f && x < 12.f;
    });
}

void drawMenu(Canvas& c) {
    // У каждой полосы нижний ряд — тень, как у блоков сумки.
    for (int y : { 3, 7, 11 }) {
        c.rect(3, y, 12, y, Light);
        c.rect(3, y + 1, 12, y + 1, Shade);
    }
}

void drawBag(Canvas& c) {
    c.rect(3, 6, 12, 13, Light);
    c.dot(3, 13, Empty);
    c.dot(12, 13, Empty);
    c.rect(3, 6, 12, 8, Shade);
    c.rect(7, 8, 8, 9, Deep);
    c.rect(5, 3, 5, 5, Shade);
    c.rect(10, 3, 10, 5, Shade);
    c.rect(5, 3, 10, 3, Shade);
}

void drawSettings(Canvas& c) {
    // Шестерёнка: восемь зубцов по ободу, втулка в середине.
    const f32 cx = 8.f, cy = 8.f;
    c.fill(Light, [&](f32 x, f32 y) {
        const f32 dx = x - cx, dy = y - cy;
        const f32 r = std::sqrt(dx * dx + dy * dy);
        if (r <= 4.7f) return true;
        if (r > 6.9f) return false;
        // Зубец — там, где угол близок к одному из восьми направлений.
        const f32 a = std::atan2(dy, dx) * (8.f / 6.2831853f);
        return std::fabs(a - std::round(a)) < 0.24f;
    });
    // Тень — нижняя правая половина обода, как свет слева сверху.
    c.fill(Shade, [&](f32 x, f32 y) {
        const f32 dx = x - cx, dy = y - cy;
        const f32 r = std::sqrt(dx * dx + dy * dy);
        return r > 2.9f && r <= 4.7f && dx + dy > 1.5f;
    });
    c.disc(cx, cy, 2.0f, Empty);
}

void drawSave(Canvas& c) {
    // Дискета: корпус со срезанным углом, шторка сверху, наклейка снизу.
    c.rect(3, 3, 12, 12, Light);
    c.dot(12, 3, Empty);
    c.rect(5, 3, 10, 6, Shade);
    c.rect(8, 4, 9, 5, Deep);
    c.rect(5, 9, 10, 12, Shade);
    c.rect(6, 10, 9, 10, Light);
}

void drawHome(Canvas& c) {
    // Дом: скат крыши, стены, дверь.
    c.fill(Light, [](f32 x, f32 y) {
        return y >= 2.f && y <= 8.5f && std::fabs(x - 8.f) <= (y - 2.f) + 0.6f;
    });
    c.rect(4, 8, 11, 13, Light);
    c.rect(4, 8, 11, 8, Shade);
    c.rect(7, 10, 8, 13, Deep);
}

void drawResume(Canvas& c) {
    // Треугольник вправо — «играть дальше».
    c.fill(Light, [](f32 x, f32 y) {
        return x >= 4.5f && x <= 13.f && std::fabs(y - 8.f) <= (13.f - x) * 0.62f;
    });
    c.fill(Shade, [](f32 x, f32 y) {
        return x >= 4.5f && y > 9.f && std::fabs(y - 8.f) <= (13.f - x) * 0.62f;
    });
}

} // namespace

ControlIcon padIcon(u32 slot) {
    switch (slot) {
        case config::Btn_Attack:   return ControlIcon::Attack;
        case config::Btn_Finisher: return ControlIcon::Finisher;
        case config::Btn_Jump:     return ControlIcon::Jump;
        case config::Btn_Break:    return ControlIcon::Break;
        case config::Btn_Place:    return ControlIcon::Place;
        case config::Btn_Interact: return ControlIcon::Interact;
        case config::Btn_UseItem:  return ControlIcon::UseItem;
        case config::Btn_Camera:   return ControlIcon::Camera;
        case config::Btn_Dash:     return ControlIcon::Dash;
        case config::Btn_Block:    return ControlIcon::Block;
        default:                   return ControlIcon::Attack;
    }
}

void drawControlIcon(ControlIcon icon, u8* rgba, u32 strideBytes) {
    Canvas c;
    switch (icon) {
        case ControlIcon::Attack:   drawAttack(c);   break;
        case ControlIcon::Finisher: drawFinisher(c); break;
        case ControlIcon::Jump:     drawJump(c);     break;
        case ControlIcon::Break:    drawBreak(c);    break;
        case ControlIcon::Place:    drawPlace(c);    break;
        case ControlIcon::UseItem:  drawUseItem(c);  break;
        case ControlIcon::Interact: drawInteract(c); break;
        case ControlIcon::Camera:   drawCamera(c);   break;
        case ControlIcon::Dash:     drawDash(c);     break;
        case ControlIcon::Block:    drawBlock(c);    break;
        case ControlIcon::Menu:     drawMenu(c);     break;
        case ControlIcon::Bag:      drawBag(c);      break;
        case ControlIcon::Settings: drawSettings(c); break;
        case ControlIcon::Save:     drawSave(c);     break;
        case ControlIcon::Home:     drawHome(c);     break;
        case ControlIcon::Resume:   drawResume(c);   break;
        case ControlIcon::Count:    break;
    }
    c.outline();
    for (int y = 0; y < Canvas::N; ++y)
        for (int x = 0; x < Canvas::N; ++x) {
            const Rgba& t = ICON_TONES[c.px[y][x]];
            u8* p = rgba + (usize)y * strideBytes + (usize)x * 4;
            p[0] = t.r; p[1] = t.g; p[2] = t.b; p[3] = t.a;
        }
}

void drawPadDisc(bool pressed, u8* rgba, u32 strideBytes) {
    constexpr int N = (int)PAD_DISC_PX;
    constexpr f32 R = 11.6f, C = (f32)N * 0.5f;
    auto inside = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= N || y >= N) return false;
        const f32 dx = (f32)x + 0.5f - C, dy = (f32)y + 0.5f - C;
        return dx * dx + dy * dy <= R * R;
    };
    // Кромка — светлая, как кольцо прежней кнопки; внутри — тёмная
    // заливка с фаской: свет сверху слева, тень снизу справа. У
    // нажатой — цвет акцента темы.
    const Rgba fill   = pressed ? Rgba{ 242, 179,  61, 240 } : Rgba{  20,  24,  32, 190 };
    const Rgba rim    = pressed ? Rgba{ 255, 212, 120, 255 } : Rgba{ 210, 214, 224, 235 };
    const Rgba light  = pressed ? Rgba{ 255, 228, 160, 245 } : Rgba{  62,  70,  86, 210 };
    const Rgba shadow = pressed ? Rgba{ 190, 128,  34, 245 } : Rgba{   8,  10,  14, 210 };
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) {
            Rgba t{ 0, 0, 0, 0 };
            if (inside(x, y)) {
                const bool edge = !inside(x - 1, y) || !inside(x + 1, y) ||
                                  !inside(x, y - 1) || !inside(x, y + 1);
                if (edge) t = rim;
                else if (!inside(x - 2, y) || !inside(x, y - 2)) t = light;
                else if (!inside(x + 2, y) || !inside(x, y + 2)) t = shadow;
                else t = fill;
            }
            u8* p = rgba + (usize)y * strideBytes + (usize)x * 4;
            p[0] = t.r; p[1] = t.g; p[2] = t.b; p[3] = t.a;
        }
}

void controlIconUv(ControlIcon icon, float out[4]) {
    const f32 x = (f32)(CONTROL_ATLAS_X + (u32)icon * CONTROL_ICON_PX);
    const f32 y = (f32)CONTROL_ATLAS_Y;
    out[0] = x / (f32)UI_ATLAS_W;
    out[1] = y / (f32)UI_ATLAS_H;
    out[2] = (x + (f32)CONTROL_ICON_PX) / (f32)UI_ATLAS_W;
    out[3] = (y + (f32)CONTROL_ICON_PX) / (f32)UI_ATLAS_H;
}

void padDiscUv(bool pressed, float out[4]) {
    const f32 x = (f32)(CONTROL_ATLAS_X + (pressed ? PAD_DISC_PX : 0u));
    const f32 y = (f32)PAD_DISC_ATLAS_Y;
    out[0] = x / (f32)UI_ATLAS_W;
    out[1] = y / (f32)UI_ATLAS_H;
    out[2] = (x + (f32)PAD_DISC_PX) / (f32)UI_ATLAS_W;
    out[3] = (y + (f32)PAD_DISC_PX) / (f32)UI_ATLAS_H;
}

u32 pixelArtScale(f32 targetPx, u32 artPx) {
    if (artPx == 0) return 1u;
    const f32 k = std::floor(targetPx / (f32)artPx);
    return k < 1.f ? 1u : (u32)k;
}

} // namespace ui
