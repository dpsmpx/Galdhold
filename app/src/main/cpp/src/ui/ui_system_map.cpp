/**
 * @file ui_system_map.cpp
 * @brief Интерфейс, UiSystem: миникарта и карта крупно (ROADMAP 3.3.9).
 *
 * Карта показывает только то, что участник знает (map::KnownMap):
 * исследованную землю и открытые места. Существ, жителей, предметов и
 * тайников на ней нет — она помогает ориентироваться, а не подсказывает
 * (поручение автора 19 октября 2026).
 *
 * Земля рисуется четырёхугольниками интерфейса, а не текстурой: прежняя
 * миникарта перерисовывала текстуру с ожиданием видеокарты, и кадр
 * проваливался раз в секунду (docs/CHANGELOG.md, «Миникарта убрана»).
 * Ячейки одного цвета в ряду сливаются в один четырёхугольник — их
 * сотни, а не тысячи.
 */
#include "ui_system_internal.h"
#include <algorithm>
#include <cmath>

namespace ui {

namespace {

/// Сколько блоков от середины до края миникарты — при любом её размере:
/// крупнее миникарта — крупнее земля, а не дальше обзор.
constexpr f32 MINIMAP_RANGE = 48.f;

UiColor colorOf565(u16 c, f32 alpha) {
    const u32 r = ((c >> 11) & 31u) * 255u / 31u;
    const u32 g = ((c >> 5) & 63u) * 255u / 63u;
    const u32 b = (c & 31u) * 255u / 31u;
    return rgba((u8)r, (u8)g, (u8)b, (u8)std::lround(255.f * alpha));
}

UiColor mapMarkColor(map::PlaceCategory c) {
    switch (c) {
        case map::PlaceCategory::Quest:    return theme::MapQuest;
        case map::PlaceCategory::Hostile:  return theme::MapHostile;
        case map::PlaceCategory::Friendly: return theme::MapFriendly;
        case map::PlaceCategory::Landmark:
        case map::PlaceCategory::Count:    break;
    }
    return theme::MapLandmark;
}

} // namespace

void UiSystem::drawMapTerrain(const map::KnownMap& km, const MapView& v,
                              f32 rangeX, f32 rangeZ, bool circle, f32 alpha) {
    const i32 C = map::CELL;
    const f32 R = rangeZ;
    const i32 cz0 = map::cellOf((i32)std::floor(v.origin.y - R));
    const i32 cz1 = map::cellOf((i32)std::floor(v.origin.y + R));
    for (i32 cz = cz0; cz <= cz1; ++cz) {
        f32 z0 = (f32)(cz * C), z1 = z0 + (f32)C;
        // Полуширина ряда: у круга — хорда по дальнему от середины краю
        // ряда (тогда ряд целиком в круге, и уголки ячеек не торчат за
        // обод), у прямоугольника — вся.
        f32 half = rangeX;
        if (circle) {
            const f32 zf = std::max(std::fabs(z0 - v.origin.y), std::fabs(z1 - v.origin.y));
            if (zf >= R) continue;
            half = std::sqrt(R * R - zf * zf);
        } else {
            z0 = std::max(z0, v.origin.y - R);
            z1 = std::min(z1, v.origin.y + R);
            if (z1 <= z0) continue;
        }
        const f32 xa = v.origin.x - half, xb = v.origin.x + half;
        const i32 cx0 = map::cellOf((i32)std::floor(xa));
        const i32 cx1 = map::cellOf((i32)std::floor(xb));
        auto flush = [&](i32 from, i32 to, u16 color) {
            if (!color) return;
            const f32 x0 = std::max((f32)(from * C), xa);
            const f32 x1 = std::min((f32)((to + 1) * C), xb);
            if (x1 <= x0) return;
            const glm::vec2 a = v.toScreen(x0, z0), b = v.toScreen(x1, z0);
            const glm::vec2 c = v.toScreen(x1, z1), d = v.toScreen(x0, z1);
            ui_.quad(a.x, a.y, b.x, b.y, c.x, c.y, d.x, d.y, colorOf565(color, alpha));
        };
        i32 start = cx0;
        u16 run = km.cell(cx0, cz);
        for (i32 cx = cx0 + 1; cx <= cx1; ++cx) {
            const u16 c = km.cell(cx, cz);
            if (c == run) continue;
            flush(start, cx - 1, run);
            start = cx;
            run = c;
        }
        flush(start, cx1, run);
    }
}

void UiSystem::drawMapMark(f32 x, f32 y, f32 s, UiColor c) {
    // Перекрестие — двумя косыми полосами; под ним — такое же, темнее и
    // шире: светлая метка читается и на снегу, и на траве.
    auto bars = [&](f32 h, f32 t, UiColor col) {
        const f32 k = t * 0.7071f;
        ui_.quad(x - h - k, y - h + k, x - h + k, y - h - k,
                 x + h + k, y + h - k, x + h - k, y + h + k, col);
        ui_.quad(x + h - k, y - h - k, x + h + k, y - h + k,
                 x - h + k, y + h + k, x - h - k, y + h - k, col);
    };
    const f32 t = std::max(layout_.dp(1.5f), s * 0.42f);
    bars(s + t * 0.45f, t + layout_.dp(2.f), hudTint(theme::Ink));
    bars(s, t, hudTint(c));
}

void UiSystem::drawMinimap(player::Player& player) {
    minimapMarks_.clear();
    auto* reg = player.registryHandle();
    if (!reg) return;
    const map::KnownMap* km = reg->get<map::KnownMap>(player.entity());

    const Rect r = layout_.minimap();
    const f32 rad = r.w * 0.5f;
    const f32 cx = r.x + rad, cy = r.y + rad;

    // ---- Куда смотрит игрок ----
    //
    // Миникарта поворачивается за взглядом (ответ автора 19 октября
    // 2026): вперёд — всегда вверх. Взгляд прямо вниз направления не
    // даёт — держится прежнее.
    {
        const glm::vec3 look = player.lookDir();
        const glm::vec2 f{ look.x, look.z };
        const f32 len = glm::length(f);
        if (len > 0.05f) mapHeading_ = f / len;
    }
    MapView v;
    const glm::vec3 feet = player.controller.state().position;
    v.origin = { feet.x, feet.z };
    v.center = { cx, cy };
    v.scale = rad / MINIMAP_RANGE;
    v.fw = mapHeading_;
    v.right = { -mapHeading_.y, mapHeading_.x };

    // ---- Подложка, земля, обод ----
    ui_.circle(cx, cy, rad, hudTint(withAlpha(theme::Ink, 215)), 48);
    if (km) drawMapTerrain(*km, v, MINIMAP_RANGE, MINIMAP_RANGE, true, 1.f);
    // Обод — в ячейку шириной: ступеньки рядов по краю круга уходят под
    // него.
    const f32 rim = std::max(layout_.dp(3.f), v.scale * (f32)map::CELL);
    ui_.ring(cx, cy, rad - rim, rad, hudTint(theme::Panel), 48);
    ui_.ring(cx, cy, rad - layout_.dp(theme::STROKE_DP), rad, hudTint(theme::Stroke), 48);

    // ---- Метки ----
    //
    // Открытые места в круге; цель задания — и дальше, на ободе: в её
    // сторону и идут.
    const f32 ms = std::max(layout_.dp(4.f), rad * 0.075f);
    if (km) {
        for (const map::KnownPlace& k : km->places) {
            const bool quest = map::isQuestTarget(*reg, player.entity(), k.place);
            glm::vec2 d{ (f32)k.place.at.x + 0.5f - v.origin.x, (f32)k.place.at.z + 0.5f - v.origin.y };
            const f32 dist = glm::length(d);
            const f32 inner = MINIMAP_RANGE - (rim + ms) / v.scale;
            if (dist > inner) {
                if (!quest) continue;
                d *= inner / dist;
            }
            const glm::vec2 at = v.toScreen(v.origin.x + d.x, v.origin.y + d.y);
            const map::PlaceCategory cat = quest ? map::PlaceCategory::Quest
                                                 : map::categoryOf(k.place.kind);
            drawMapMark(at.x, at.y, ms, mapMarkColor(cat));
            minimapMarks_.push_back({ k.place, k.how, quest, at, ms * 2.f });
        }
    }

    // ---- Игрок — стрелка в середине, всегда вверх ----
    {
        const f32 a = std::max(layout_.dp(5.f), rad * 0.11f);
        auto arrow = [&](f32 s, UiColor c) {
            ui_.quad(cx, cy - s, cx - s * 0.72f, cy + s * 0.72f,
                     cx, cy + s * 0.32f, cx + s * 0.72f, cy + s * 0.72f, c);
        };
        arrow(a + layout_.dp(2.f), hudTint(theme::Ink));
        arrow(a, hudTint(theme::TextPrimary));
    }

    // ---- Север — буквой на ободе ----
    {
        const glm::vec2 n{ 0.f, -1.f };   // север — к −Z (юг — +Z, slice.h)
        const glm::vec2 dir{ glm::dot(n, v.right), -glm::dot(n, v.fw) };
        const char* north = T(StrKey::Map_North);
        const f32 ts = theme::TEXT_LABEL;
        const f32 tw = ui_.textWidth(north, ts), th = ui_.textHeight(ts);
        const f32 br = std::max(tw, th) * 0.5f + layout_.dp(2.f);
        const glm::vec2 at = glm::vec2(cx, cy) + dir * (rad - br);
        ui_.circle(at.x, at.y, br, hudTint(theme::Ink), 16);
        ui_.text(north, at.x - tw * 0.5f, at.y - th * 0.5f, ts, hudTint(theme::Accent));
    }
}

} // namespace ui
