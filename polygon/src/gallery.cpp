/**
 * @file gallery.cpp
 * @brief Полигон: галерея виджетов со своей темой.
 */
#include "gallery.h"
#include "core/log.h"
#include "platform/window.h"
#include "ui/ui_atlas.h"
#include "vk/vk_context.h"
#include <algorithm>
#include <cstdio>

namespace polygon {

bool Gallery::init(vk::Context& ctx, const platform::Assets* assets) {
    if (!renderer_.init(ctx, assets, ui::buildBaseAtlas())) {
        LOGE("полигон: рисовальщик интерфейса не встал");
        return false;
    }
    ready_ = true;
    setScreen(w_, h_);
    return true;
}

void Gallery::destroy() {
    if (ready_) renderer_.destroy();
    ready_ = false;
}

void Gallery::setScreen(i32 w, i32 h) {
    w_ = w > 0 ? w : 1;
    h_ = h > 0 ? h : 1;
    ui_.init(&renderer_, w_, h_);
    // Размеры — от высоты экрана: у полигона нет плотности экрана из
    // системы, и на компьютере окно бывает любым.
    ui_.setDpPx(std::max(1.f, (f32)h_ / 480.f));
    ui_.setTextUnitPx(std::max(1.f, (f32)h_ / 480.f));
    ui_.setButtonStyle({ 2.f, 10.f, 2.f });
}

void Gallery::setSafeArea(const platform::SafeArea& sa) {
    safeL_ = (f32)std::max(0, sa.left);
    safeT_ = (f32)std::max(0, sa.top);
    safeR_ = (f32)std::max(0, sa.right);
    safeB_ = (f32)std::max(0, sa.bottom);
}

void Gallery::stickCenterFor(f32 x, f32 y, f32& cx, f32& cy) const {
    // Кольцо целиком вне выреза. Не помещается между краями (экран уже
    // двух радиусов) — под пальцем, как было.
    const f32 R = stickRadius();
    const f32 x0 = safeLeft() + R, x1 = safeRight() - R;
    const f32 y0 = safeTop() + R,  y1 = safeBottom() - R;
    cx = x0 <= x1 ? std::clamp(x, x0, x1) : x;
    cy = y0 <= y1 ? std::clamp(y, y0, y1) : y;
}

void Gallery::build(GalleryModel& m) {
    const Theme& t = theme_;
    ui_.beginFrame();

    // Всё — от краёв области вне выреза: панель слева, столбец кнопок
    // справа, строка состояния снизу.
    const f32 pad = ui_.dp(t.padDp);
    const f32 row = ui_.dp(t.rowDp);
    const f32 pw  = std::min((safeRight() - safeLeft()) * 0.44f, ui_.dp(300.f));
    const f32 px  = safeLeft() + pad, py = safeTop() + pad;
    const f32 ph  = safeBottom() - safeTop() - pad * 2.f;
    f32 y = py + pad;
    const f32 x = px + pad, iw = pw - pad * 2.f;
    GalleryModel* mp = &m;
    button_ = toggle_ = ui::Rect{};
    panelRight_ = 0.f;

    if (m.showWidgets) {
        panelRight_ = px + pw;
        ui_.rect(px, py, pw, ph, t.panel);
        ui_.rectOutline(px, py, pw, ph, ui_.dp(2.f), t.accent);
        ui_.text("WIDGETS", x, y, 3.f, t.accent);
        y += ui_.lineStep(3.f) + pad;

        // ---- Кнопка: нажатие — тем же путём, что с экрана ----
        button_ = { x, y, iw, row };
        const int bi = ui_.pushInteractiveRect(button_, [this, mp]() {
            ++mp->taps;
            if (onClick) onClick();
        });
        char label[48];
        std::snprintf(label, sizeof(label), "TAP  %u", mp->taps);
        ui_.button(label, button_, bi, t.accentDim, t.text);
        y += row + pad;

        // ---- Переключатель: дорожка и ручка ----
        toggle_ = { x, y, row * 1.8f, row * 0.8f };
        ui_.pushInteractiveRect(toggle_, [this, mp]() {
            mp->toggle = !mp->toggle;
            if (onClick) onClick();
        });
        ui_.rect(toggle_.x, toggle_.y, toggle_.w, toggle_.h, mp->toggle ? t.good : t.accentDim);
        const f32 knobR = toggle_.h * 0.42f;
        const f32 knobX = mp->toggle ? toggle_.x + toggle_.w - toggle_.h * 0.5f
                                     : toggle_.x + toggle_.h * 0.5f;
        ui_.circle(knobX, toggle_.y + toggle_.h * 0.5f, knobR, t.text);
        ui_.text(mp->toggle ? "ON" : "OFF", toggle_.x + toggle_.w + pad,
                 toggle_.y + (toggle_.h - ui_.textHeight(2.f)) * 0.5f, 2.f, t.text);
        y += toggle_.h + pad;

        // ---- Полоса ----
        const f32 level = std::clamp(mp->level, 0.f, 1.f);
        ui_.rect(x, y, iw, row * 0.35f, t.backdrop);
        ui_.rect(x, y, iw * level, row * 0.35f, t.accent);
        y += row * 0.35f + pad;

        // ---- Кольца: круг, кольцо, кольцо-индикатор ----
        const f32 r = row * 0.45f;
        ui_.circle(x + r, y + r, r, t.red);
        ui_.ring(x + r * 3.4f, y + r, r * 0.55f, r, t.blue);
        ui_.ring(x + r * 5.8f, y + r, r * 0.7f, r, t.good, 12);
        y += r * 2.f + pad;

        // ---- Текст с переносом ----
        const std::string para =
            "The polygon is built from the engine alone: worlds, palette, "
            "bodies, widgets, sound and saves are its own.";
        y += ui_.textWrapped(para, x, y, iw, 2.f, t.textDim) + pad;

        // ---- Список под обрезкой: строки за краем не видны и не нажимаются ----
        const f32 listH = std::max(row * 2.f, py + ph - pad - y - row);
        const ui::Rect list{ x, y, iw, listH };
        ui_.rect(list.x, list.y, list.w, list.h, t.backdrop);
        ui_.setClip(list);
        const f32 step = ui_.lineStep(2.f) + ui_.dp(4.f);
        for (usize i = mp->scroll, n = 0; i < mp->rows.size(); ++i, ++n)
            ui_.text(mp->rows[i], list.x + ui_.dp(4.f), list.y + ui_.dp(4.f) + step * (f32)n,
                     2.f, (i & 1) ? t.text : t.textDim);
        ui_.clearClip();
    }

    buildControls(m);

    // ---- Строка состояния: снизу по всей ширине ----
    // Подложка — до краёв экрана, под вырез тоже; текст — вне его: с
    // начала области и обрезан по её правому краю (длинная строка
    // уходила за экран и раньше).
    const f32 sh = ui_.lineStep(2.f) + pad;
    const f32 sy = safeBottom() - sh;
    ui_.rect(0.f, sy, (f32)w_, (f32)h_ - sy, t.backdrop);
    statusX_ = m.showWidgets ? px + pw + pad : safeLeft() + pad;
    ui_.setClip({ statusX_, sy, std::max(0.f, safeRight() - pad - statusX_), (f32)h_ - sy });
    ui_.text(mp->status, statusX_, sy + pad * 0.5f, 2.f, t.text);
    ui_.clearClip();

    ui_.endFrame();
}

void Gallery::buildControls(GalleryModel& m) {
    for (ui::Rect& r : controls_) r = ui::Rect{};
    if (!m.touchControls) return;
    const Theme& t = theme_;
    static const char* const LABELS[CONTROL_COUNT] = {
        "JUMP", "BREAK", "PLACE", "SWAP", "SAVE", "LOAD", "LOG", "MEASURE", "PANEL",
    };

    // Столбец справа: палец правой руки у края экрана — у края области
    // вне выреза.
    const f32 pad = ui_.dp(t.padDp);
    const f32 cw = ui_.dp(120.f), ch = ui_.dp(36.f), gap = ui_.dp(8.f);
    const f32 cx = safeRight() - pad - cw;
    f32 cy = safeTop() + pad;
    GalleryModel* mp = &m;
    for (u32 i = 0; i < CONTROL_COUNT; ++i) {
        const ui::Rect r{ cx, cy, cw, ch };
        controls_[i] = r;
        const u32 bit = controlBit((Control)i);
        const int idx = ui_.pushInteractiveRect(r, [this, mp, bit]() {
            mp->pressed |= bit;
            if (onClick) onClick();
        });
        const bool on = (Control)i == Control::Widgets && m.showWidgets;
        ui_.button(LABELS[i], r, idx, on ? t.accent : t.accentDim, t.text);
        cy += ch + gap;
    }

    // Стик: кольцо там, где палец коснулся, и ручка под пальцем.
    if (m.stickOn) {
        const f32 R = stickRadius();
        ui_.ring(m.stickX, m.stickY, R * 0.9f, R, t.textDim);
        ui_.circle(m.knobX, m.knobY, R * 0.4f, t.accent);
    }
}

u32 Gallery::flush(vk::Context& ctx) {
    if (!ready_) return 0;
    renderer_.flush(ctx);
    return renderer_.lastDrawCalls();
}

} // namespace polygon
