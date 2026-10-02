/**
 * @file ui_system_button_layout.cpp
 * @brief Интерфейс, UiSystem: редактор раскладки кнопок.
 */
#include "ui_system_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ui {

// Вкладки стояли по постоянным пикселям — (40 + 186·i, 84), 180 на 48
// — и не знали ни о плотности, ни о заголовке: на телефоне ряд
// вкладок ложился прямо на слово «НАСТРОЙКИ». Теперь их отмеряет
// раскладка, как вкладки торговли.
// ============================================================
// Редактор раскладки кнопок
// ============================================================
void UiSystem::openButtonLayout() {
    const auto& s = cfg::settingsConst();
    for (u32 i = 0; i < cfg::Settings::BUTTON_SLOTS; ++i) {
        layoutOrig.offX[i] = s.buttonOffsetX[i];
        layoutOrig.offY[i] = s.buttonOffsetY[i];
        layoutOrig.size[i] = s.buttonSize[i];
    }
    layoutEdit = layoutOrig;
    layoutSelSlot = -1;
    layoutSelId = 0;
    ++layoutVersion;
    openScreen(Screen::ButtonLayout);
}

void UiSystem::layoutPicked(u32 slot, u32 id, f32 offX, f32 offY) {
    if (slot >= cfg::Settings::BUTTON_SLOTS) return;
    layoutEdit.offX[slot] = offX;
    layoutEdit.offY[slot] = offY;
    layoutSelSlot = (i32)slot;
    layoutSelId = id;
}

void UiSystem::layoutApply() {
    auto& s = cfg::settings();
    for (u32 i = 0; i < cfg::Settings::BUTTON_SLOTS; ++i) {
        s.buttonOffsetX[i] = layoutEdit.offX[i];
        s.buttonOffsetY[i] = layoutEdit.offY[i];
        s.buttonSize[i]    = layoutEdit.size[i];
    }
    s.clamp();
    // Сохраняет тот же обработчик, что и любую настройку: в тот же
    // settings.cfg, где лежат все остальные.
    notifySettingsChanged();
    layoutSelSlot = -1;
    layoutSelId = 0;
    // И сразу в игру — не обратно в настройки.
    resetTo(baseScreen());
}

void UiSystem::layoutRevert() {
    layoutEdit = layoutOrig;
    ++layoutVersion;
}

void UiSystem::layoutDefaults() {
    layoutEdit.offX.fill(0.f);
    layoutEdit.offY.fill(0.f);
    layoutEdit.size.fill(1.f);
    ++layoutVersion;
}

void UiSystem::layoutResize(i32 dir) {
    if (layoutSelSlot < 0) return;
    f32& v = layoutEdit.size[(u32)layoutSelSlot];
    // Шаг — ровно десятая: копится без хвостов, 0.1 + 0.1 + … не
    // уходит в 0.9999, и проценты на кнопке всегда круглые.
    const i32 tenths = (i32)std::lround(v * 10.f) + (dir > 0 ? 1 : -1);
    v = std::clamp((f32)tenths / 10.f, input::BUTTON_SIZE_MIN, input::BUTTON_SIZE_MAX);
    ++layoutVersion;
}

ButtonLayoutUi UiSystem::buttonLayoutUi() const {
    ButtonLayoutUi L;
    const f32 h    = layout_.dp(theme::TOUCH_REGULAR_DP);
    const f32 gap  = layout_.dp(theme::SPACE_S_DP);
    const f32 pad  = layout_.dp(theme::SPACE_S_DP);
    const f32 edge = layout_.dp(theme::SPACE_M_DP);

    // Полоса сверху между столбцом ресурсов и столбцом навигации: там
    // у HUD пусто. Столбцы меняются местами у левши — считаем, что
    // где стоит.
    f32 lo = (f32)0 + edge, hi = (f32)screenW_ - edge;
    {
        const Rect c = layout_.hudLeftColumn();
        if (c.x + c.w * 0.5f < (f32)screenW_ * 0.5f) lo = std::max(lo, c.x + c.w + edge);
        else                                         hi = std::min(hi, c.x - edge);
        const Rect n = layout_.navButton(0);
        if (n.x + n.w * 0.5f > (f32)screenW_ * 0.5f) hi = std::min(hi, n.x - edge);
        else                                         lo = std::max(lo, n.x + n.w + edge);
        if (hi - lo < h * 4.f) { lo = edge; hi = (f32)screenW_ - edge; }
    }
    const f32 band = hi - lo;

    // Кнопка с подписью — по подписи и полям, но не уже цели касания.
    auto textW = [&](const char* t) {
        return std::max(h * 1.5f, ui_.textWidth(t, theme::TEXT_BODY) +
                                  layout_.dp(theme::SPACE_XL_DP) * 2.f);
    };
    f32 wReset = textW(T(StrKey::Reset));
    f32 wDef   = textW(T(StrKey::Settings_ResetLayout));
    f32 wApply = textW(T(StrKey::Apply));
    const f32 wValue = ui_.textWidth("160%", theme::TEXT_BODY) +
                       layout_.dp(theme::SPACE_L_DP) * 2.f;
    const f32 wSize  = h + gap + wValue + gap + h;
    const f32 sep    = layout_.dp(theme::SPACE_XL_DP);   // между группами

    const f32 oneRow = pad + wReset + gap + wDef + sep + wSize + sep + wApply + pad;
    L.twoRows = oneRow > band;
    if (L.twoRows) {
        // Ряд действий уже полосы — кнопки сужаются поровну, подпись
        // ужимает drawButton.
        const f32 wAct = wReset + gap + wDef + gap + wApply;
        const f32 room = band - pad * 2.f;
        if (wAct > room) {
            const f32 k = (room - gap * 2.f) / (wReset + wDef + wApply);
            wReset *= k; wDef *= k; wApply *= k;
        }
    }
    const f32 wAct = wReset + gap + wDef + gap + wApply;
    const f32 panelW = L.twoRows ? std::min(band, pad * 2.f + std::max(wAct, wSize))
                                 : oneRow;
    const f32 panelH = L.twoRows ? pad * 2.f + h * 2.f + gap : pad * 2.f + h;
    // Где встать по высоте. Первое место — сверху, под строкой уровня
    // и опыта (она у HUD сверху справа, и панель у самого края
    // ложилась на неё). Но на узком экране штатные кнопки стоят и там,
    // поэтому есть ещё середина и место над поясом — берётся то, где
    // панель закрывает меньше всего кнопок.
    const Rect xp = layout_.xpBar();
    const f32 hintH = ui_.textHeight(theme::TEXT_LABEL) + gap;
    const f32 tops[3] = {
        xp.y + xp.h + layout_.dp(theme::SPACE_XS_DP) + ui_.textHeight(theme::TEXT_BODY) + edge,
        ((f32)screenH_ - panelH) * 0.5f,
        layout_.hotbar().y - ui_.textHeight(theme::TEXT_LABEL) - edge - panelH,
    };
    auto covered = [&](u32 i) {
        if (!touch_) return 0.f;
        const Rect p{ lo + (band - panelW) * 0.5f, tops[i] - (i == 2 ? hintH : 0.f),
                      panelW, panelH + hintH };
        f32 area = 0.f;
        for (const auto& b : touch_->buttons()) {
            if (!b.visible) continue;
            const glm::vec2 c = touch_->buttonCenterPx(b.id);
            const f32 r = touch_->buttonRadiusPx(b.id);
            const f32 w = std::min(p.x + p.w, c.x + r) - std::max(p.x, c.x - r);
            const f32 hh = std::min(p.y + p.h, c.y + r) - std::max(p.y, c.y - r);
            if (w > 0.f && hh > 0.f) area += w * hh;
        }
        return area;
    };
    u32 best = 0;
    f32 bestArea = covered(0);
    for (u32 i = 1; i < 3; ++i) {
        const f32 a = covered(i);
        // Чуть лучше — не повод уезжать с привычного места.
        if (a < bestArea * 0.8f) { best = i; bestArea = a; }
    }
    L.panel = { lo + (band - panelW) * 0.5f, tops[best], panelW, panelH };
    L.hintAbove = best == 2;

    f32 x = L.panel.x + pad;
    f32 y = L.panel.y + pad;
    auto place = [&](Rect& r, f32 w) { r = { x, y, w, h }; x += w + gap; };
    if (!L.twoRows) {
        place(L.reset, wReset);
        place(L.defaults, wDef);
        x += sep - gap;
        place(L.minus, h);
        place(L.value, wValue);
        place(L.plus, h);
        x += sep - gap;
        place(L.apply, wApply);
    } else {
        // Верхний ряд — действия, нижний — размер; оба по середине.
        x = L.panel.x + (L.panel.w - wAct) * 0.5f;
        place(L.reset, wReset);
        place(L.defaults, wDef);
        place(L.apply, wApply);
        x = L.panel.x + (L.panel.w - wSize) * 0.5f;
        y += h + gap;
        place(L.minus, h);
        place(L.value, wValue);
        place(L.plus, h);
    }
    L.hint = { L.panel.x,
               L.hintAbove ? L.panel.y - hintH : L.panel.y + L.panel.h + gap,
               L.panel.w, ui_.textHeight(theme::TEXT_LABEL) };
    return L;
}

void UiSystem::drawButtonLayoutEditor() {
    // Пока кнопку тащат, панели нет: палец может вести кнопку куда
    // угодно, в том числе туда, где панель стоит.
    const bool dragging = touch_ && touch_->layoutDragging();

    // Каждая кнопка в рамке: так видно, что её можно взять. Выбранная
    // — в рамке акцента, как выбранное везде в интерфейсе.
    if (touch_) {
        for (const auto& b : touch_->buttons()) {
            if (!b.visible) continue;
            const glm::vec2 c = touch_->buttonCenterPx(b.id);
            const f32 r = touch_->buttonRadiusPx(b.id);
            if (r <= 0.f) continue;
            const bool sel = b.id == layoutSelId && layoutSelSlot >= 0;
            const f32 w = layout_.dp(sel ? theme::STROKE_SELECTED_DP : theme::STROKE_DP);
            ui_.ring(c.x, c.y, r, r + w, sel ? theme::Accent : theme::Stroke);
        }
    }

    if (dragging) { drawTouchControls(); return; }

    const ButtonLayoutUi L = buttonLayoutUi();
    ui_.rect(L.panel.x, L.panel.y, L.panel.w, L.panel.h,
             withAlpha(theme::Panel, theme::ALPHA_PANEL));
    ui_.rectOutline(L.panel.x, L.panel.y, L.panel.w, L.panel.h,
                    layout_.dp(theme::STROKE_DP), theme::Stroke);

    auto same = [](const ButtonLayoutDraft& a, const ButtonLayoutDraft& b) {
        return a.offX == b.offX && a.offY == b.offY && a.size == b.size;
    };
    const ButtonLayoutDraft factory;

    drawButton(L.reset, T(StrKey::Reset), ButtonTone::Normal,
               !same(layoutEdit, layoutOrig), [this]() { layoutRevert(); });
    drawButton(L.defaults, T(StrKey::Settings_ResetLayout), ButtonTone::Normal,
               !same(layoutEdit, factory), [this]() { layoutDefaults(); });

    const bool sel = layoutSelSlot >= 0;
    const f32 size = sel ? layoutEdit.size[(u32)layoutSelSlot] : 1.f;
    drawButton(L.minus, "-", ButtonTone::Normal,
               sel && size > input::BUTTON_SIZE_MIN + 1e-3f,
               [this]() { layoutResize(-1); });
    drawButton(L.plus, "+", ButtonTone::Normal,
               sel && size < input::BUTTON_SIZE_MAX - 1e-3f,
               [this]() { layoutResize(+1); });
    // Размер выбранной; пока не выбрана ни одна — пусто, а объясняет
    // подсказка под панелью.
    if (sel) {
        char v[16];
        std::snprintf(v, sizeof(v), "%d%%", (int)std::lround(size * 100.f));
        const f32 tw = ui_.textWidth(v, theme::TEXT_BODY);
        ui_.text(v, L.value.x + (L.value.w - tw) * 0.5f,
                 L.value.y + (L.value.h - ui_.textHeight(theme::TEXT_BODY)) * 0.5f,
                 theme::TEXT_BODY, theme::TextPrimary);
    }

    drawButton(L.apply, T(StrKey::Apply), ButtonTone::Primary, true,
               [this]() { layoutApply(); });

    // Подсказка — пока ни одной кнопки не взяли: дальше она мешает.
    if (!sel) {
        const char* h = T(StrKey::Settings_LayoutHint);
        const f32 hs = ui_.fitScale(h, L.hint.w, theme::TEXT_LABEL);
        const f32 tw = ui_.textWidth(h, hs);
        ui_.text(h, L.hint.x + (L.hint.w - tw) * 0.5f, L.hint.y, hs,
                 theme::TextPrimary);
    }
    // Экранные кнопки — поверх панели: на узком экране им некуда
    // деться из верхней полосы, и спрятанную под панель кнопку не
    // было бы видно.
    drawTouchControls();
}

} // namespace ui
