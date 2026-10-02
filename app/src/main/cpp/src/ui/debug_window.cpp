/**
 * @file debug_window.cpp
 * @brief Интерфейс: окно отладки — полноэкранная диагностика поверх игры.
 *
 * Только рисование: что показать, решает debug/debug_report.h, а сюда
 * приходят готовые строки раз в секунду (UiSystem::setDebugReport) и
 * хвост журнала (dbg::LogView). Постановка —
 * ROADMAP/Расширение отладочной информации.md.
 *
 * Касания: нажимаются только вкладки, кнопки журнала и закрытие.
 * Информационные области касаний не берут, но и в игру их не пускают:
 * пока окно открыто, интерфейс блокирует ввод игры (UiSystem::paused),
 * а мир под окном продолжает жить.
 */
#include "ui_system.h"
#include "../core/crashlog.h"
#include "../core/debug_metrics.h"
#include "../core/log_ring.h"
#include "../config/settings.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace ui {

namespace cfg = config;

namespace {

/// Цвет значения по уровню тревоги — один на всё окно.
UiColor levelColor(dbg::Level l) {
    switch (l) {
        case dbg::Level::Warning:  return theme::Accent;
        case dbg::Level::Critical: return theme::Danger;
        default:                   return theme::TextPrimary;
    }
}

/// Цвет строки журнала по уровню.
UiColor logColor(char level) {
    switch (level) {
        case 'E': case 'F': return theme::Danger;
        case 'W':           return theme::Accent;
        case 'D':           return theme::TextDisabled;
        case 'S':           return theme::Success;
        default:            return theme::TextPrimary;
    }
}

/// Сколько секунд держится отметка «Logs copied».
constexpr f64 COPIED_SHOW_SEC = 2.0;

/// Ступень текста окна: служебная, самая мелкая читаемая (§14).
constexpr f32 DBG_TEXT = theme::TEXT_CAPTION;

} // namespace

// ============================================================
// Вход и данные
// ============================================================

void UiSystem::openDebugWindow() {
#if VOXEL_DEV_TOOLS
    // Повторное открытие — на той же вкладке, что была (§20): вкладка
    // помнится до конца сеанса, а не между запусками.
    openScreen(Screen::Debug);
#endif
}

void UiSystem::setDebugReport(std::vector<dbg::Row> header,
                              std::array<dbg::Page, dbg::TAB_COUNT> pages) {
    debugHeader_ = std::move(header);
    debugPages_ = std::move(pages);
    ++debugReportSeq_;
}

void UiSystem::noteLogsCopied(bool ok) {
    debugCopiedAt_ = dbg::now();
    debugCopyOk_ = ok;
}

// ============================================================
// Экран
// ============================================================

void UiSystem::drawDebugScreen() {
    const f32 W = screenW_, H = screenH_;
    // Затемнение поверх идущей игры: видно, что она идёт, а текст
    // остаётся контрастным.
    ui_.rect(0.f, 0.f, W, H, withAlpha(theme::Ink, 205));

    const f32 pad  = layout_.dp(theme::SPACE_S_DP);
    const f32 left = layout_.left() + pad, right = layout_.right() - pad;
    f32 y = layout_.top() + pad;
    const f32 line = ui_.lineStep(DBG_TEXT);
    const f32 gap  = layout_.dp(theme::SPACE_M_DP);

    // ---- Шапка: по ячейке «подпись значение», с переносом ----
    {
        f32 x = left;
        for (const dbg::Row& r : debugHeader_) {
            const std::string label = r.label + " ";
            const f32 w = ui_.textWidth(label, DBG_TEXT) + ui_.textWidth(r.value, DBG_TEXT);
            if (x > left && x + w > right) { x = left; y += line; }
            ui_.text(label, x, y, DBG_TEXT, theme::TextSecondary);
            ui_.text(r.value, x + ui_.textWidth(label, DBG_TEXT), y, DBG_TEXT, levelColor(r.level));
            x += w + gap;
        }
        if (debugHeader_.empty())
            ui_.text("VoxelRPG DEBUG  (collecting...)", x, y, DBG_TEXT, theme::TextSecondary);
        y += line + pad;
    }

    // ---- Вкладки и закрытие ----
    const f32 tabH = layout_.dp(theme::TOUCH_MIN_DP);
    {
        const f32 closeW = tabH;
        const f32 tabsW  = right - left - closeW - pad;
        const f32 tabW   = tabsW / (f32)dbg::TAB_COUNT;
        for (u32 i = 0; i < dbg::TAB_COUNT; ++i) {
            const Rect r{ left + tabW * (f32)i, y, tabW - layout_.dp(2.f), tabH };
            debugTabRects_[i] = r;
            const bool active = (u32)debugTab_ == i;
            const int idx = ui_.pushInteractiveRect(r, [this, i]() { debugTab_ = (dbg::Tab)i; });
            const bool pressed = ui_.isInteractivePressed(idx);
            ui_.rect(r.x, r.y, r.w, r.h, pressed ? theme::Accent
                                                 : (active ? theme::PanelRaised : withAlpha(theme::Panel, 220)));
            ui_.rectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::STROKE_DP),
                            active ? theme::Accent : theme::Stroke);
            const char* name = dbg::tabName((dbg::Tab)i);
            const f32 ts = ui_.fitScale(name, r.w - pad * 2.f, theme::TEXT_LABEL);
            ui_.text(name, r.x + (r.w - ui_.textWidth(name, ts)) * 0.5f,
                     r.y + (r.h - ui_.textHeight(ts)) * 0.5f, ts,
                     pressed ? theme::Ink : theme::TextPrimary);
        }
        const Rect c{ right - closeW, y, closeW, tabH };
        debugCloseRect_ = c;
        drawButton(c, "X", ButtonTone::Normal, true, [this]() { closeToPrevious(); });
        y += tabH + pad;
    }

    const Rect area{ left, y, right - left, layout_.bottom() - pad - y };
    debugContentRect_ = area;
    debugButtonRects_.clear();
    if (area.h <= line) return;
    if (debugTab_ == dbg::Tab::Logs) drawDebugLogs(area);
    else                             drawDebugPage(area);
}

// ============================================================
// Страница: блоки по колонкам
// ============================================================

void UiSystem::drawDebugPage(const Rect& area) {
    const dbg::Page& page = debugPages_[(u32)debugTab_];
    const f32 line = ui_.lineStep(DBG_TEXT);
    const f32 gap  = layout_.dp(theme::SPACE_M_DP);
    if (page.sections.empty()) {
        ui_.text("collecting...", area.x, area.y, DBG_TEXT, theme::TextSecondary);
        return;
    }

    // Колонок — сколько влезет при ширине не меньше самой длинной
    // строки («подпись  значение»): на телефоне в ландшафте — три-
    // четыре, в портрете — одна-две.
    f32 widest = 0.f;
    for (const dbg::Section& s : page.sections) {
        widest = std::max(widest, ui_.textWidth(s.title, DBG_TEXT));
        for (const dbg::Row& r : s.rows)
            widest = std::max(widest, ui_.textWidth(r.label, DBG_TEXT) +
                                      ui_.textWidth(r.value, DBG_TEXT) + gap);
    }
    const u32 cols = (u32)std::clamp((area.w + gap) / (widest + gap * 2.f), 1.f, 4.f);
    const f32 colW = (area.w - gap * (f32)(cols - 1)) / (f32)cols;

    // Блок — в самую короткую колонку: снимок экрана тем полнее, чем
    // ровнее колонки (§15).
    struct Placed { u32 col; f32 y; };
    std::vector<f32> colY(cols, 0.f);
    std::vector<Placed> where;
    where.reserve(page.sections.size());
    for (const dbg::Section& s : page.sections) {
        const u32 c = (u32)(std::min_element(colY.begin(), colY.end()) - colY.begin());
        where.push_back({ c, colY[c] });
        colY[c] += line * (f32)(s.rows.size() + 1) + line * 0.5f;
    }
    const f32 contentH = *std::max_element(colY.begin(), colY.end());

    Scroll& sc = debugScroll_[(u32)debugTab_];
    sc.setContentHeight(contentH, area.h);
    feedScrollDrag(sc, area);

    ui_.setClip(area);
    for (usize i = 0; i < page.sections.size(); ++i) {
        const dbg::Section& s = page.sections[i];
        const f32 x = area.x + (colW + gap) * (f32)where[i].col;
        f32 yy = area.y + where[i].y - sc.offset;
        ui_.text(s.title, x, yy, DBG_TEXT, theme::Accent);
        ui_.rect(x, yy + ui_.textHeight(DBG_TEXT) + layout_.dp(1.f), colW,
                 std::max(1.f, layout_.dp(1.f)), withAlpha(theme::Stroke, 200));
        yy += line;
        for (const dbg::Row& r : s.rows) {
            if (yy + line > area.y && yy < area.y + area.h) {
                ui_.text(r.label, x, yy, DBG_TEXT, theme::TextSecondary);
                // Значение — по правому краю колонки: числа читаются
                // столбиком.
                const f32 vw = ui_.textWidth(r.value, DBG_TEXT);
                ui_.text(r.value, x + colW - vw, yy, DBG_TEXT, levelColor(r.level));
            }
            yy += line;
        }
    }
    ui_.clearClip();
}

// ============================================================
// Журнал
// ============================================================

void UiSystem::drawDebugLogs(const Rect& area) {
    const f32 pad  = layout_.dp(theme::SPACE_S_DP);
    const f32 line = ui_.lineStep(DBG_TEXT);
    const f32 btnH = layout_.dp(theme::TOUCH_MIN_DP);

    debugLog_.pull(crash::recentLog());

    // ---- Кнопки: фильтры и действия ----
    struct Btn { const char* label; bool active; std::function<void()> tap; };
    const crash::LevelFilter f = debugLog_.filter();
    std::vector<Btn> btns = {
        { "All",   f == crash::LevelFilter::All,   [this]() { debugLog_.setFilter(crash::LevelFilter::All); } },
        { "Debug", f == crash::LevelFilter::Debug, [this]() { debugLog_.setFilter(crash::LevelFilter::Debug); } },
        { "Info",  f == crash::LevelFilter::Info,  [this]() { debugLog_.setFilter(crash::LevelFilter::Info); } },
        { "Warn",  f == crash::LevelFilter::Warn,  [this]() { debugLog_.setFilter(crash::LevelFilter::Warn); } },
        { "Error", f == crash::LevelFilter::Error, [this]() { debugLog_.setFilter(crash::LevelFilter::Error); } },
        { debugLog_.autoscroll() ? "Autoscroll ON" : "Autoscroll OFF", debugLog_.autoscroll(),
          [this]() { debugLog_.setAutoscroll(!debugLog_.autoscroll()); } },
        { "Jump to latest", false, [this]() { debugLog_.jumpToLatest(); } },
        { "Clear view", false, [this]() { debugLog_.clearView(); } },
        { "Copy logs", false, [this]() { if (onCopyLogs) onCopyLogs(); } },
    };
    f32 x = area.x, y = area.y;
    for (const Btn& b : btns) {
        const f32 w = ui_.textWidth(b.label, theme::TEXT_LABEL) + pad * 3.f;
        if (x > area.x && x + w > area.x + area.w) { x = area.x; y += btnH + pad; }
        const Rect r{ x, y, w, btnH };
        debugButtonRects_.push_back({ b.label, r });
        const int idx = ui_.pushInteractiveRect(r, b.tap);
        const bool pressed = ui_.isInteractivePressed(idx);
        ui_.rect(r.x, r.y, r.w, r.h, pressed ? theme::Accent
                                             : (b.active ? theme::PanelRaised : withAlpha(theme::Panel, 220)));
        ui_.rectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::STROKE_DP),
                        b.active ? theme::Accent : theme::Stroke);
        ui_.text(b.label, r.x + (r.w - ui_.textWidth(b.label, theme::TEXT_LABEL)) * 0.5f,
                 r.y + (r.h - ui_.textHeight(theme::TEXT_LABEL)) * 0.5f, theme::TEXT_LABEL,
                 pressed ? theme::Ink : theme::TextPrimary);
        x += w + pad;
    }
    y += btnH + pad;

    // Отметка «скопировано» — ненавязчиво, строкой над журналом (§10).
    const f64 now = dbg::now();
    const bool copiedShown = debugCopiedAt_ >= 0.0 && now - debugCopiedAt_ < COPIED_SHOW_SEC;
    char status[160];
    std::snprintf(status, sizeof(status), "%zu lines%s%s",
                  debugLog_.visible().size(),
                  copiedShown ? (debugCopyOk_ ? "   Logs copied" : "   Copy failed") : "",
                  crash::enabled() ? "" : "   LOGGING IS OFF");
    ui_.text(status, area.x, y, DBG_TEXT,
             copiedShown && debugCopyOk_ ? theme::Success
                                         : (crash::enabled() ? theme::TextSecondary : theme::Accent));
    y += line;

    const Rect view{ area.x, y, area.w, area.y + area.h - y };
    if (view.h <= line) return;

    // Журнал выключен настройкой — строк не будет: так и сказать, и дать
    // включить, не уходя в настройки.
    if (!crash::enabled() && debugLog_.visible().empty()) {
        ui_.textWrapped("Logging is disabled in settings: the log ring stays empty. "
                        "Crash reports are still written.",
                        view.x, view.y, view.w, DBG_TEXT, theme::TextSecondary);
        const f32 bw = ui_.textWidth("Enable logging", theme::TEXT_LABEL) + pad * 4.f;
        drawButton(Rect{ view.x, view.y + line * 3.f, bw, btnH }, "Enable logging",
                   ButtonTone::Primary, true, [this]() {
                       cfg::settings().logEnabled = true;
                       crash::setEnabled(true);
                       notifySettingsChanged();
                   });
        return;
    }

    // ---- Строки: перенос — когда меняется список или ширина ----
    const f32 glyph = ui_.glyphPx(DBG_TEXT);
    if (debugLogVersion_ != debugLog_.version() || view.w != debugLogWrapW_ || glyph != debugLogWrapGlyph_) {
        debugLogLines_.clear();
        std::string text;
        for (const crash::LogEntry* e : debugLog_.visible()) {
            text.clear();
            crash::formatEntry(*e, text);
            for (std::string& l : ui_.wrappedLines(text, view.w, DBG_TEXT))
                debugLogLines_.push_back({ std::move(l), logColor(e->level) });
        }
        debugLogVersion_ = debugLog_.version();
        debugLogWrapW_ = view.w;
        debugLogWrapGlyph_ = glyph;
    }

    const f32 contentH = line * (f32)debugLogLines_.size();
    debugLogScroll_.setContentHeight(contentH, view.h);
    const f32 before = debugLogScroll_.offset;
    feedScrollDrag(debugLogScroll_, view);
    // Сам повёл список — автопрокрутка выключается, если увёл от конца.
    if (debugLogScroll_.dragging || debugLogScroll_.offset != before)
        debugLog_.userScrolled(debugLogScroll_.offset >= debugLogScroll_.maxOffset - 1.f);
    if (debugLog_.autoscroll() && !debugLogScroll_.dragging)
        debugLogScroll_.offset = debugLogScroll_.maxOffset;

    // Рисуются только видимые строки.
    ui_.setClip(view);
    const usize first = (usize)std::max(0.f, debugLogScroll_.offset / line);
    f32 yy = view.y - debugLogScroll_.offset + line * (f32)first;
    for (usize i = first; i < debugLogLines_.size() && yy < view.y + view.h; ++i, yy += line)
        ui_.text(debugLogLines_[i].text, view.x, yy, DBG_TEXT, debugLogLines_[i].color);
    ui_.clearClip();
}

} // namespace ui
