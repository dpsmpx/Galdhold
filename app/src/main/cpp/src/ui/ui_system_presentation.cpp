/**
 * @file ui_system_presentation.cpp
 * @brief Интерфейс, UiSystem: ролик: раскладка и кадр.
 */
#include "ui_system_internal.h"
#include <algorithm>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>

namespace ui {

// ============================================================
// Презентация
// ============================================================
//
// Экран — рамка вокруг ролика, а не меню: мир ролика и есть то, что
// показывают. Поэтому всё прижато к краям и сделано кинополосами:
// сверху номер кадра и кнопки, снизу ход ролика, над ним — заголовок и
// рассказ. Начало и конец ролика — заголовком посередине, крупно.

PresentationLayout UiSystem::presentationLayout() const {
    PresentationLayout L;
    const f32 W = (f32)screenW_, H = (f32)screenH_;
    const f32 pad = layout_.dp(theme::SPACE_L_DP);
    const f32 gap = layout_.dp(theme::SPACE_S_DP);
    const f32 btn = layout_.dp(theme::TOUCH_MIN_DP);

    // Верх: ряд кнопок под вырезом экрана.
    const f32 rowY = layout_.top() + gap;
    L.barTop = { 0.f, 0.f, W, rowY + btn + gap };
    L.close  = { layout_.right() - pad - btn, rowY, btn, btn };
    const f32 nextW = std::max(btn * 2.f,
                               ui_.textWidth(T(StrKey::Present_Next), theme::TEXT_BODY)
                               + layout_.dp(theme::SPACE_XL_DP) * 2.f);
    L.next    = { L.close.x - gap - nextW, rowY, nextW, btn };
    const f32 stagesW = std::max(btn * 2.f,
                                 ui_.textWidth(T(StrKey::Present_Stages), theme::TEXT_BODY)
                                 + layout_.dp(theme::SPACE_XL_DP) * 2.f);
    L.stages  = { L.next.x - gap - stagesW, rowY, stagesW, btn };
    L.chapter = { layout_.left() + pad, rowY, std::max(0.f, L.stages.x - gap - layout_.left() - pad), btn };

    // Низ: тонкая полоса хода в своей кинополосе.
    const f32 progH = std::max(2.f, layout_.dp(4.f));
    const f32 barH  = (H - layout_.bottom()) + pad * 2.f + progH;
    L.barBottom = { 0.f, H - barH, W, barH };
    L.progress  = { layout_.left() + pad, L.barBottom.y + pad,
                    std::max(0.f, layout_.right() - layout_.left() - pad * 2.f), progH };

    // Рассказ — слева над нижней полосой: широкая строка читается
    // хуже, поэтому не шире 720 dp и не больше двух третей экрана.
    const f32 textW = std::min(layout_.dp(720.f), (layout_.right() - layout_.left()) * 0.66f);
    const f32 textTop = L.barTop.y + L.barTop.h + pad;
    const f32 textBottom = L.barBottom.y - pad;
    L.text = { layout_.left() + pad, textTop, textW, std::max(0.f, textBottom - textTop) };

    // Заголовок посередине — между полосами, во всю ширину с полями.
    L.headline = { layout_.left() + pad, textTop,
                   std::max(0.f, layout_.right() - layout_.left() - pad * 2.f),
                   std::max(0.f, textBottom - textTop) };

    // ---- Выбор этапа: сетка кнопок посередине ----
    //
    // Столбцов — сколько нужно, чтобы сетка встала между полосами:
    // четыре на обычном экране, шесть и двенадцать — на низком. Ряд
    // не ниже цели касания.
    const u32 n = std::min<u32>(presentation.markCount, PresentationLayout::MAX_STAGES);
    L.stageCount = n;
    if (n > 0) {
        const f32 availW = std::min(layout_.dp(760.f), L.headline.w);
        const f32 availH = L.headline.h;
        u32 cols = 4;
        for (const u32 c : { 4u, 6u, 12u }) {
            cols = std::min(c, n);
            const u32 rows = (n + cols - 1) / cols;
            if ((f32)rows * btn + (f32)(rows - 1) * gap + pad * 2.f <= availH) break;
        }
        const u32 rows = (n + cols - 1) / cols;
        const f32 panelH = (f32)rows * btn + (f32)(rows - 1) * gap + pad * 2.f;
        L.stagePanel = { layout_.left() + (layout_.right() - layout_.left() - availW) * 0.5f,
                         L.headline.y + std::max(0.f, (availH - panelH) * 0.5f),
                         availW, panelH };
        const f32 cellW = (availW - pad * 2.f - gap * (f32)(cols - 1)) / (f32)cols;
        for (u32 i = 0; i < n; ++i)
            L.stageCells[i] = { L.stagePanel.x + pad + (f32)(i % cols) * (cellW + gap),
                                L.stagePanel.y + pad + (f32)(i / cols) * (btn + gap),
                                cellW, btn };
    }
    return L;
}

void UiSystem::drawPresentation() {
    const PresentationLayout L = presentationLayout();
    const PresentationView& v = presentation;
    const f32 W = (f32)screenW_, H = (f32)screenH_;
    const f32 pad = layout_.dp(theme::SPACE_L_DP);

    // Выйти можно всегда — и пока мир строится тоже.
    auto closeButton = [&]() {
        const Rect r = L.close;
        const int idx = ui_.pushInteractiveRect(r, [this]() {
            audio::events().uiBack();
            closeToPrevious();
        });
        const bool pressed = ui_.isInteractivePressed(idx);
        ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), pressed ? theme::Danger : withAlpha(theme::PanelRaised, 220));
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), layout_.dp(theme::STROKE_DP),
                        pressed ? theme::Danger : theme::Stroke);
        const f32 xs = theme::TEXT_BODY;
        const f32 tw = ui_.textWidth("X", xs) - ui_.glyphPx(xs);
        ui_.text("X", r.x + (r.w - tw) * 0.5f, r.y + (r.h - ui_.textHeight(xs)) * 0.5f,
                 xs, theme::TextPrimary);
    };

    // ---- Мир ещё строится ----
    //
    // Мир ролика нарастает чанк за чанком, и смотреть на это незачем:
    // экран закрыт, пока не построено то, что видно в первом кадре.
    if (v.loading) {
        ui_.rect(0.f, 0.f, W, H, theme::Ink);
        const char* title = T(StrKey::Menu_GameTitle);
        const f32 ts = ui_.fitScale(title, W - pad * 2.f, MAIN_MENU_TITLE_SCALE);
        const f32 tw = ui_.textWidth(title, ts);
        const f32 th = ui_.textHeight(ts);
        const f32 barW = std::min(W - pad * 2.f, layout_.dp(420.f));
        const f32 barH = layout_.dp(theme::SPACE_S_DP);
        const f32 lblH = ui_.textHeight(theme::TEXT_LABEL);
        const f32 blockH = th + pad * 2.f + lblH + layout_.dp(theme::SPACE_S_DP) + barH;
        const f32 y0 = (H - blockH) * 0.5f;
        ui_.text(title, (W - tw) * 0.5f, y0, ts, theme::TextPrimary);

        const char* lbl = T(StrKey::Present_Loading);
        const f32 lw = ui_.textWidth(lbl, theme::TEXT_LABEL);
        const f32 ly = y0 + th + pad * 2.f;
        ui_.text(lbl, (W - lw) * 0.5f, ly, theme::TEXT_LABEL, theme::TextSecondary);

        const f32 p = std::clamp(v.loadProgress, 0.f, 1.f);
        const f32 bx = (W - barW) * 0.5f;
        const f32 by = ly + lblH + layout_.dp(theme::SPACE_S_DP);
        ui_.rect(bx, by, barW, barH, theme::Panel);
        if (p > 0.f) ui_.rect(bx, by, barW * p, barH, theme::Accent);
        closeButton();
        return;
    }

    // ---- Кинополосы ----
    ui_.rect(L.barTop.x, L.barTop.y, L.barTop.w, L.barTop.h, withAlpha(theme::Ink, 200));
    ui_.rect(L.barBottom.x, L.barBottom.y, L.barBottom.w, L.barBottom.h,
             withAlpha(theme::Ink, 200));

    // Номер кадра.
    {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%u / %u", (unsigned)(v.shot + 1),
                      (unsigned)std::max(1u, v.shots));
        const Rect c = L.chapter;
        ui_.text(buf, c.x, c.y + (c.h - ui_.textHeight(theme::TEXT_LABEL)) * 0.5f,
                 theme::TEXT_LABEL, theme::TextSecondary);
    }

    // Кнопки строки: «этапы» и «далее» — одна отрисовка на обе.
    auto barButton = [&](Rect r, StrKey label, bool lit, std::function<void()> onTap) {
        const int idx = ui_.pushInteractiveRect(r, [tap = std::move(onTap)]() {
            audio::events().uiClick();
            tap();
        });
        const bool pressed = ui_.isInteractivePressed(idx);
        ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), pressed ? theme::AccentPressed
                                   : (lit ? theme::Accent : withAlpha(theme::PanelRaised, 220)));
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), layout_.dp(theme::STROKE_DP),
                        pressed || lit ? theme::Accent : theme::Stroke);
        const char* lbl = T(label);
        const f32 ls = ui_.fitScale(lbl, r.w - layout_.dp(theme::SPACE_S_DP) * 2.f, theme::TEXT_BODY);
        const f32 lw = ui_.textWidth(lbl, ls);
        ui_.text(lbl, r.x + (r.w - lw) * 0.5f, r.y + (r.h - ui_.textHeight(ls)) * 0.5f,
                 ls, pressed || lit ? theme::Ink : theme::TextPrimary);
    };
    barButton(L.stages, StrKey::Present_Stages, presentationPicker,
              [this]() { presentationPicker = !presentationPicker; });
    barButton(L.next, StrKey::Present_Next, false, [this]() {
        presentationPicker = false;
        if (onPresentationNext) onPresentationNext();
    });
    closeButton();

    // Ход ролика: полоса с отметками начала кадров.
    {
        const Rect r = L.progress;
        ui_.rect(r.x, r.y, r.w, r.h, withAlpha(theme::Stroke, 200));
        ui_.rect(r.x, r.y, r.w * std::clamp(v.progress, 0.f, 1.f), r.h, theme::Accent);
        const f32 mw = std::max(2.f, layout_.dp(2.f));
        for (u32 i = 0; i < v.markCount && i < PresentationView::MAX_MARKS; ++i) {
            const f32 x = r.x + r.w * std::clamp(v.marks[i], 0.f, 1.f);
            ui_.rect(x - mw * 0.5f, r.y - mw, mw, r.h + mw * 2.f, theme::Ink);
        }
    }

    // ---- Выбор этапа ----
    //
    // Поверх ролика, между полосами: мимо панели — закрыть, по кнопке
    // — перейти к этапу. Ролик под сеткой идёт дальше; рассказ на это
    // время прячется — сетка и есть то, что сейчас читают.
    if (presentationPicker && L.stageCount > 0) {
        const f32 midY = L.barTop.y + L.barTop.h;
        const f32 midH = std::max(0.f, L.barBottom.y - midY);
        ui_.pushInteractiveRect({ 0.f, midY, W, midH }, [this]() { presentationPicker = false; });
        ui_.rect(0.f, midY, W, midH, withAlpha(theme::Ink, 150));
        const Rect pn = L.stagePanel;
        ui_.pushInteractiveRect(pn, []() {});   // касание по самой панели не закрывает её
        ui_.cutRect(pn.x, pn.y, pn.w, pn.h, layout_.dp(theme::CHAMFER_PANEL_DP), withAlpha(theme::Panel, 235));
        ui_.cutRectOutline(pn.x, pn.y, pn.w, pn.h, layout_.dp(theme::CHAMFER_PANEL_DP), layout_.dp(theme::STROKE_DP), theme::Stroke);
        for (u32 i = 0; i < L.stageCount; ++i) {
            const Rect r = L.stageCells[i];
            const bool current = i == v.shot;
            const int idx = ui_.pushInteractiveRect(r, [this, i]() {
                audio::events().uiClick();
                presentationPicker = false;
                if (onPresentationGoto) onPresentationGoto(i);
            });
            const bool pressed = ui_.isInteractivePressed(idx);
            ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), pressed ? theme::AccentPressed
                                       : (current ? theme::Accent : theme::PanelRaised));
            ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), layout_.dp(theme::STROKE_DP),
                            current || pressed ? theme::Accent : theme::Stroke);
            const char* tag = v.tags[i] ? config::tr(v.tags[i]) : "";
            const f32 ls = ui_.fitScale(tag, r.w - layout_.dp(theme::SPACE_S_DP) * 2.f,
                                        theme::TEXT_LABEL, r.h);
            const f32 lw = ui_.textWidth(tag, ls);
            ui_.text(tag, r.x + (r.w - lw) * 0.5f, r.y + (r.h - ui_.textHeight(ls)) * 0.5f,
                     ls, current || pressed ? theme::Ink : theme::TextPrimary);
        }
        return;
    }

    // ---- Заголовок и рассказ ----
    const f32 a = std::clamp(v.textAlpha, 0.f, 1.f);
    if (a <= 0.01f || !v.title) return;
    const u8 alpha = (u8)(a * 255.f + 0.5f);
    const char* title = config::tr(v.title);
    const char* body  = v.body ? config::tr(v.body) : "";

    if (v.headline) {
        // Посередине: название игры, под ним — заголовок кадра и
        // рассказ. Строки — по центру, каждая своя.
        const Rect h = L.headline;
        const char* game = T(StrKey::Menu_GameTitle);
        const f32 gs = ui_.fitScale(game, h.w, MAIN_MENU_TITLE_SCALE);
        const f32 ts = ui_.fitScale(title, h.w, theme::TEXT_DISPLAY);
        const f32 bodyW = std::min(h.w, layout_.dp(760.f));
        const auto lines = ui_.wrappedLines(body, bodyW, theme::TEXT_BODY);
        const f32 step = ui_.lineStep(theme::TEXT_BODY);
        const f32 gap = layout_.dp(theme::SPACE_M_DP);
        const f32 blockH = ui_.textHeight(gs) + gap * 2.f + ui_.textHeight(ts) + gap
                         + step * (f32)lines.size();
        f32 y = h.y + std::max(0.f, (h.h - blockH) * 0.5f);
        const f32 cx = h.x + h.w * 0.5f;
        const f32 off = std::max(2.f, layout_.dp(2.f));
        ui_.text(game, cx - ui_.textWidth(game, gs) * 0.5f + off, y + off, gs,
                 withAlpha(theme::Accent, (u8)(alpha * 0.6f)));
        ui_.text(game, cx - ui_.textWidth(game, gs) * 0.5f, y, gs,
                 withAlpha(theme::TextPrimary, alpha));
        y += ui_.textHeight(gs) + gap * 2.f;
        ui_.text(title, cx - ui_.textWidth(title, ts) * 0.5f, y, ts,
                 withAlpha(theme::Accent, alpha));
        y += ui_.textHeight(ts) + gap;
        for (const std::string& line : lines) {
            ui_.text(line, cx - ui_.textWidth(line, theme::TEXT_BODY) * 0.5f, y,
                     theme::TEXT_BODY, withAlpha(theme::TextPrimary, alpha));
            y += step;
        }
        return;
    }

    // Слева над нижней полосой: подложка, акцентная черта, заголовок,
    // рассказ. Подложка — под текст, а не во всю высоту места.
    const Rect t = L.text;
    const f32 in = layout_.dp(theme::SPACE_M_DP);
    const f32 accentW = std::max(3.f, layout_.dp(4.f));
    const f32 innerW = std::max(0.f, t.w - in * 2.f - accentW);
    const f32 ts = ui_.fitScale(title, innerW, theme::TEXT_TITLE);
    const f32 bodyH = ui_.wrappedHeight(body, innerW, theme::TEXT_BODY);
    const f32 gap = layout_.dp(theme::SPACE_S_DP);
    const f32 boxH = std::min(t.h, in * 2.f + ui_.textHeight(ts) + gap + bodyH);
    const f32 boxY = t.y + t.h - boxH;
    ui_.rect(t.x, boxY, t.w, boxH, withAlpha(theme::Ink, (u8)(170.f * a)));
    ui_.rect(t.x, boxY, accentW, boxH, withAlpha(theme::Accent, alpha));
    const f32 tx = t.x + accentW + in;
    ui_.text(title, tx, boxY + in, ts, withAlpha(theme::Accent, alpha));
    ui_.textWrapped(body, tx, boxY + in + ui_.textHeight(ts) + gap, innerW,
                    theme::TEXT_BODY, withAlpha(theme::TextPrimary, alpha));
}

} // namespace ui
