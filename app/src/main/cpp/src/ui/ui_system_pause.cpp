/**
 * @file ui_system_pause.cpp
 * @brief Интерфейс, UiSystem: пауза: группы пунктов, раскладка, фон меню.
 */
#include "ui_system_internal.h"
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace ui {

// ============================================================
// Pause Menu
// ============================================================
// Разделы меню паузы.
//
// Было девять разделов одинаковыми плитками: сумка, ремесло,
// атрибуты, навыки, журнал, репутация, сохранение, миры, настройки.
// Пауза стала складом всего подряд, и частое (сумка, журнал) лежало
// в ней рядом с тем, что открывают раз в час.
//
// Осталось то, что нужно, пока игра стоит, и по группам: развитие
// персонажа, мир вокруг, сама игра. Остальное — на главном экране:
// сумка — кнопкой HUD, журнал — блоком текущего задания, ремесло —
// подсказкой у станка и кнопкой в сумке (ремесло на ходу), миры — в
// главном меню. Порядок в списке — порядок групп на экране.
u32 pauseStoryPercent(u8 chaptersDone) {
    const u32 total = quests::storyChapterCount();
    if (total == 0) return 0;
    const u32 done = std::min<u32>(chaptersDone, total);
    return done * 100u / total;
}

void formatPlaytime(u32 seconds, char* out, usize outSize) {
    const u32 h = seconds / 3600u, m = (seconds / 60u) % 60u;
    if (h > 0) std::snprintf(out, outSize, cfg::tr("%u h %u min"), h, m);
    else       std::snprintf(out, outSize, cfg::tr("%u min"), m);
}

const std::vector<MenuEntry>& menuEntries() {
    // Сумка, журнал и карта — ещё и здесь (решение автора 25 октября
    // 2026): с геймпада кнопку сумки и блок задания на HUD не нажать, а
    // пауза — Start; в игре их открывает и крестовина.
    static const std::vector<MenuEntry> items = {
        { config::StrKey::Menu_Inventory,  Screen::Inventory,  MenuGroup::Character },
        { config::StrKey::Menu_Attributes, Screen::Attributes, MenuGroup::Character },
        { config::StrKey::Menu_Skills,     Screen::SkillTree,  MenuGroup::Character },
        { config::StrKey::Menu_Quests,     Screen::QuestLog,   MenuGroup::World },
        { config::StrKey::Map_Title,       Screen::Map,        MenuGroup::World },
        { config::StrKey::Menu_Reputation, Screen::Reputation, MenuGroup::World },
        // История журнала событий (аудит AA-готовности, UXF-001; ответ
        // автора 11 ноября 2026): что сказал журнал и ушло с экрана.
        { config::StrKey::Menu_Events,     Screen::EventLog,   MenuGroup::World },
        // Книги — полка: на ней и справка, книга-гайд. Своей кнопки у
        // справки больше нет — она повторяла книгу (поручение автора
        // 19 октября 2026).
        { config::StrKey::Menu_Books,      Screen::Bookshelf,  MenuGroup::Library },
    };
    return items;
}

namespace {

/// Подпись группы паузы.
config::StrKey groupTitleKey(MenuGroup g) {
    switch (g) {
        case MenuGroup::Character: return config::StrKey::Menu_GroupCharacter;
        case MenuGroup::World:     return config::StrKey::Menu_GroupWorld;
        case MenuGroup::Library:   return config::StrKey::Menu_GroupLibrary;
    }
    return config::StrKey::None;
}

} // namespace

PauseLayout UiSystem::pauseLayout() const {
    PauseLayout L;
    const Rect area = layout_.menuArea();
    L.area = area;

    const f32 gap    = layout_.dp(theme::SPACE_M_DP);
    const f32 rowH   = layout_.dp(theme::TOUCH_REGULAR_DP);
    const f32 labelH = ui_.textHeight(theme::TEXT_LABEL)
                     + layout_.dp(theme::SPACE_S_DP);

    // ---- Строка заголовка: значки ----
    //
    // Продолжить — там, где у каждого экрана кнопка закрытия: закрыть
    // паузу и есть продолжить. Остальные — левее, тем же размером.
    const Rect c = layout_.closeButton();
    const f32 ig = layout_.dp(theme::SPACE_S_DP);
    auto leftOf = [&](u32 k) { return Rect{ c.x - (f32)k * (c.w + ig), c.y, c.w, c.h }; };
    L.resume   = leftOf(0);
    L.toMenu   = leftOf(1);
    L.settings = leftOf(2);
    L.saveLoad = leftOf(3);

    // ---- Разделы и статистика — одним блоком по центру ----
    //
    // Столбцы не шире PAUSE_MAX_COL_DP — растянутые во всю ширину
    // кнопки хуже. Разделы стояли у левого края, статистика — у
    // правого, и между ними пустела полоса в половину экрана, на
    // мониторе — в четыре пятых (docs/audits/UI_UX_AUDIT_V1.md, И16).
    // Теперь столбцы — рядом, через один зазор, и блок стоит по
    // середине области; влезает в высоту — и по высоте тоже.
    //
    // Три столбца — «персонаж» с «библиотекой», «мир», статистика, — где
    // ширины хватает; иначе два — разделы и статистика; уже — стопкой, с
    // прокруткой. Семь разделов одним столбцом (сумка, журнал и карта —
    // с 25 октября 2026) в высоту самого тесного холста, 960×540 dp, не
    // влезали.
    const f32 colGap = layout_.dp(theme::SPACE_XXL_DP);
    const f32 minCol = layout_.dp(PAUSE_MIN_COL_DP), maxCol = layout_.dp(PAUSE_MAX_COL_DP);
    const f32 third  = (area.w - colGap * 2.f) / 3.f;
    const f32 half   = (area.w - colGap) * 0.5f;
    const u32 cols   = third >= minCol ? 3u : (half >= minCol ? 2u : 1u);
    L.columns = cols > 1;
    const f32 colW = cols == 3 ? std::min(third, maxCol) : cols == 2 ? std::min(half, maxCol) : area.w;
    const f32 blockW = colW * (f32)cols + colGap * (f32)(cols - 1);
    const f32 x0 = area.x + std::max(0.f, (area.w - blockW) * 0.5f);
    auto colX = [&](u32 k) { return x0 + (f32)k * (colW + colGap); };
    const f32 x1 = colX(cols - 1);   // статистика — в последнем столбце

    // Первой строкой — что мир не стоит: под «Паузой» твари, яд и огонь
    // бьют героя (решение автора «мир не стоит никогда», 30 октября
    // 2026; строка — 31 октября).
    const f32 warnH = ui_.textHeight(theme::TEXT_LABEL) + layout_.dp(theme::SPACE_M_DP);
    L.warning = { x0, area.y, blockW, warnH };
    const f32 top = area.y + warnH;

    const auto& items = menuEntries();
    L.entries.assign(items.size(), Rect{ 0.f, 0.f, 0.f, 0.f });
    // Столбец группы: в три столбца «мир» — второй, «персонаж» и под ним
    // «библиотека» — первый. С «Событиями» в «мире» четыре раздела
    // (UXF-001): с «библиотекой» под ними столбец не влезал в высоту
    // широкого холста, и пауза листалась.
    f32 colY[2] = { top, top };
    for (u32 g = 0; g < MENU_GROUPS; ++g) {
        const u32 c = cols == 3 && g == (u32)MenuGroup::World ? 1u : 0u;
        f32& y = colY[c];
        const f32 x = colX(c);
        L.groupTitle[g] = { x, y, colW, labelH };
        y += labelH;
        for (usize k = 0; k < items.size(); ++k) {
            if ((u32)items[k].group != g) continue;
            L.entries[k] = { x, y, colW, rowH };
            y += rowH + gap;
        }
        y += gap * 0.5f;
    }
    const f32 sectionsBottom = std::max(colY[0], colY[1]) - gap * 1.5f;

    f32 sy = L.columns ? top : sectionsBottom + gap * 2.f;
    L.statsTitle = { x1, sy, colW, labelH };
    sy += labelH;
    const f32 pad   = layout_.dp(theme::SPACE_S_DP);
    const f32 statH = std::max(layout_.dp(theme::TOUCH_MIN_DP),
                               ui_.textHeight(theme::TEXT_BODY) * 2.2f);
    L.statsPanel = { x1, sy, colW, pad * 2.f + statH * (f32)PAUSE_STATS };
    for (u32 i = 0; i < PAUSE_STATS; ++i)
        L.stats[i] = { x1 + pad, sy + pad + statH * (f32)i, colW - pad * 2.f, statH };

    const f32 bottom = std::max(sectionsBottom, L.statsPanel.y + L.statsPanel.h);
    L.contentH = bottom - area.y;

    // Влезает в высоту — блок и по высоте посередине, а подложка
    // обжимает его: окно паузы — по размеру разделов и статистики.
    if (L.contentH <= area.h) {
        const f32 dy = (area.h - L.contentH) * 0.5f;
        L.block = { x0, area.y + dy, blockW, L.contentH };
        auto down = [dy](Rect& r) { if (r.w > 0.f) r.y += dy; };
        down(L.warning);
        for (Rect& r : L.groupTitle) down(r);
        for (Rect& r : L.entries)    down(r);
        down(L.statsTitle);
        down(L.statsPanel);
        for (Rect& r : L.stats)      down(r);
        L.contentH += dy;
    }
    return L;
}

// ============================================================
// Фон и заголовок полноэкранного экрана
// ============================================================
//
// HUD под таким экраном рисуется намеренно: `paused()` гасит только
// ввод и музыку, мир продолжает жить, и полоса здоровья игроку
// нужна ровно тогда, когда он копается в сумке. Затемнение гасит
// игру за спиной, но не HUD — а заголовок отмеряется от раскладки,
// которая про столбец HUD знает и обходит его.
void UiSystem::drawMenuBackdrop(const char* title, const Rect* fit) {
    // Отсюда — экран меню: затемнение и всё, что ляжет за ним, проявится
    // при открытии (applyOpenMotion). HUD под меню — до этой отметки.
    const bool first = motionScrimFrom_ == MOTION_NONE;
    if (first) motionScrimFrom_ = ui_.vertexCount();
    drawScreenScrim(theme::ALPHA_SCRIM);
    if (first) motionFrom_ = ui_.vertexCount();
    // Подложка под содержимым — панель поверх мира. Без неё пауза,
    // сумка, навыки, атрибуты, торговля, ремесло, зачарование, журнал,
    // репутация и сохранение клали строки прямо на затемнение 0.72, и
    // сквозь подписи шёл движущийся мир; выключенное (×0.45) просвечивало
    // ещё сильнее. Дизайн-система: панель поверх мира — 0.94, «текст
    // поверх движущегося мира иначе не читается» (§4, §7;
    // docs/audits/UI_UX_AUDIT_V1.md, И4).
    const Rect sh = fit ? layout_.menuSheetAround(*fit) : layout_.menuSheet();
    menuSheet_ = sh;
    ui_.cutRect(sh.x, sh.y, sh.w, sh.h, layout_.dp(theme::CHAMFER_PANEL_DP), withAlpha(theme::Panel, theme::ALPHA_PANEL));
    ui_.cutRectOutline(sh.x, sh.y, sh.w, sh.h, layout_.dp(theme::CHAMFER_PANEL_DP), layout_.dp(theme::STROKE_DP), theme::Stroke);
    // Дальше — содержимое листа: при переходе с другого экрана меню
    // проявляется только оно.
    if (first) motionContentFrom_ = ui_.vertexCount();
    if (!title || !title[0]) return;
    const Rect t = layout_.menuTitle();
    const f32 ts = ui_.fitScale(title, t.w, theme::TEXT_TITLE);
    ui_.text(title, t.x,
             t.y + (t.h - ui_.textHeight(ts)) * 0.5f,
             ts, theme::TextPrimary);
    titleTextRight_ = t.x + ui_.textWidth(title, ts);
}

// ============================================================
// События: история журнала (аудит AA-готовности, UXF-001)
// ============================================================
//
// Новое — сверху: открывают, чтобы перечитать только что ушедшее.
// Строка — как в журнале на HUD: метка вида тоном и формой, текст с
// переносом; справа — время в мире, когда сказано, и счёт повторов.
void UiSystem::drawEventLogScreen() {
    Rect panel = layout_.menuArea();
    {
        const f32 w = std::min(panel.w, layout_.dp(EVENTS_MAX_W_DP));
        panel.x += (panel.w - w) * 0.5f;
        panel.w = w;
    }
    drawMenuBackdrop(T(StrKey::Menu_Events), &panel);
    drawCloseButton([this]() { closeToPrevious(); });
    eventLogView_ = panel;
    eventLogShown_ = 0;

    if (history_.empty()) {
        const char* none = T(StrKey::Events_Empty);
        const f32 s = ui_.fitScale(none, panel.w, theme::TEXT_BODY);
        ui_.text(none, panel.x + (panel.w - ui_.textWidth(none, s)) * 0.5f,
                 panel.y + (panel.h - ui_.textHeight(s)) * 0.5f, s, theme::TextSecondary);
        eventScroll.setContentHeight(0.f, panel.h);
        return;
    }

    const f32 pad  = layout_.dp(theme::SPACE_S_DP);
    const f32 gap  = layout_.dp(theme::SPACE_XS_DP);
    const f32 mark = layout_.dp(JOURNAL_MARK_DP);
    const f32 step = ui_.lineStep(theme::TEXT_LABEL);
    // Столбец времени — по самой широкой подписи среди строк.
    struct Row { std::vector<std::string> lines; std::string when; f32 h = 0.f; };
    std::vector<Row> rows(history_.size());
    f32 whenW = 0.f;
    for (usize i = 0; i < history_.size(); ++i) {
        const PastNotice& p = history_[i];
        char t[48];
        formatPlaytime(p.atSec, t, sizeof(t));
        rows[i].when = t;
        if (p.times > 1) { char c[16]; std::snprintf(c, sizeof(c), "  x%u", p.times); rows[i].when += c; }
        whenW = std::max(whenW, ui_.textWidth(rows[i].when, theme::TEXT_CAPTION));
    }
    const f32 textX = panel.x + mark * 2.f + pad;
    const f32 textW = panel.w - (textX - panel.x) - whenW - pad * 2.f;
    f32 contentH = 0.f;
    for (usize i = 0; i < history_.size(); ++i) {
        rows[i].lines = ui_.wrappedLines(history_[i].text, std::max(textW, 1.f), theme::TEXT_LABEL);
        rows[i].h = (f32)std::max<usize>(1, rows[i].lines.size()) * step + pad * 2.f;
        contentH += rows[i].h + gap;
    }
    contentH -= gap;
    eventScroll.setContentHeight(contentH, panel.h);
    feedScrollDrag(eventScroll, panel);

    ui_.setClip(panel);
    f32 y = panel.y - eventScroll.offset;
    for (usize k = history_.size(); k-- > 0;) {
        const PastNotice& p = history_[k];
        const Row& r = rows[k];
        const f32 top = y;
        y += r.h + gap;
        if (top + r.h <= panel.y || top >= panel.y + panel.h) continue;
        if (top >= panel.y - 0.5f && top + r.h <= panel.y + panel.h + 0.5f) ++eventLogShown_;
        ui_.rect(panel.x, top, panel.w, r.h, theme::PanelRaised);
        drawNoticeMark(panel.x, top, panel.w, r.h, p.kind, 255, false);
        f32 ty = top + pad + (step - ui_.textHeight(theme::TEXT_LABEL)) * 0.5f;
        for (const auto& l : r.lines) {
            ui_.text(l, textX, ty, theme::TEXT_LABEL, theme::noticeColor(p.kind));
            ty += step;
        }
        ui_.text(r.when, panel.x + panel.w - pad - ui_.textWidth(r.when, theme::TEXT_CAPTION),
                 top + pad + (step - ui_.textHeight(theme::TEXT_CAPTION)) * 0.5f,
                 theme::TEXT_CAPTION, theme::TextSecondary);
    }
    ui_.clearClip();
}

void UiSystem::drawPauseMenu(player::Player& player) {
    // Первое, что должен сообщать экран, — что игрок в меню; и сразу
    // под заголовком — что мир при этом не стоит.
    auto* reg = player.registryHandle();
    const PauseLayout L = pauseLayout();
    drawMenuBackdrop(T(StrKey::Menu_Pause), L.block.w > 0.f ? &L.block : nullptr);

    auto* tree = player.skillTree();
    auto* prog = player.progression();

    // Значок с нераспределёнными очками — то, ради чего в раздел
    // заходят. Считается здесь, а не в списке разделов: список от
    // игрока не зависит, а значок только от него и зависит.
    auto badgeFor = [&](Screen sc) -> i32 {
        if (sc == Screen::Attributes) return prog ? prog->availableAttrPoints : -1;
        if (sc == Screen::SkillTree)  return tree ? tree->unspentPoints : -1;
        return -1;
    };

    const Rect& area = L.area;

    // ---- Строка заголовка: значки ----
    //
    // Не прокручиваются: продолжить и выйти ищут первым делом.
    drawIconButton(L.saveLoad, ControlIcon::Save, ButtonTone::Normal, true,
                   [this]() { openScreen(Screen::SaveLoad); });
    drawIconButton(L.settings, ControlIcon::Settings, ButtonTone::Normal, true,
                   [this]() { openScreen(Screen::Settings); });
    // Вопроса нет: выход в меню сохраняет мир, и «продолжить» там
    // возвращает ровно сюда. Выход из приложения живёт в главном
    // меню — отсюда его убрали, чтобы не было двух дверей наружу.
    drawIconButton(L.toMenu, ControlIcon::Home, ButtonTone::Normal, true,
                   [this]() { if (onExitToMenu) onExitToMenu(); });
    drawIconButton(L.resume, ControlIcon::Resume, ButtonTone::Primary, true,
                   [this]() { resetTo(Screen::Hud); });

    // Прокручивается всё остальное: на узком экране разделы и
    // статистика встают стопкой и в высоту не помещаются.
    pauseScroll.setContentHeight(L.contentH, area.h);
    feedScrollDrag(pauseScroll, area);

    auto shift = [&](Rect r) { r.y -= pauseScroll.offset; return r; };
    // На краю кнопка видна частью: всё ниже обрезано по области
    // (UiContext::setClip), и поверх кнопок «в меню» и «продолжить»
    // ничего не ляжет. Пропускается только целиком невидимое.
    auto visible = [&](const Rect& r) {
        return r.y < area.y + area.h && r.y + r.h > area.y;
    };
    ui_.setClip(area);
    auto label = [&](const Rect& r, const char* text) {
        ui_.text(text, r.x, r.y, theme::TEXT_LABEL, theme::TextSecondary);
    };

    // ---- Мир не стоит ----
    if (const Rect r = shift(L.warning); visible(r)) {
        const std::string warn = fitText(T(StrKey::Menu_PauseWorldGoesOn), r.w, theme::TEXT_LABEL);
        ui_.text(warn, r.x + (r.w - ui_.textWidth(warn, theme::TEXT_LABEL)) * 0.5f,
                 r.y + (r.h - ui_.textHeight(theme::TEXT_LABEL)) * 0.5f,
                 theme::TEXT_LABEL, theme::JournalDanger);
    }

    // ---- Разделы ----
    for (u32 g = 0; g < MENU_GROUPS; ++g)
        if (const Rect r = shift(L.groupTitle[g]); visible(r))
            label(r, T(groupTitleKey((MenuGroup)g)));

    const auto& items = menuEntries();
    for (usize i = 0; i < items.size(); ++i) {
        const Rect r = shift(L.entries[i]);
        if (!visible(r)) continue;
        const Screen target = items[i].target;
        const bool pressed = drawButton(r, T(items[i].label), ButtonTone::Normal, true,
                                        [this, target]() {
                                            if (target == Screen::Inventory) openInventory();
                                            else                             openScreen(target);
                                        });
        const i32 badge = badgeFor(target);
        if (badge > 0) {
            char b[16];
            std::snprintf(b, sizeof(b), "+%d", badge);
            const f32 bw = ui_.textWidth(b, theme::TEXT_CAPTION);
            ui_.text(b, r.x + r.w - bw - layout_.dp(theme::SPACE_S_DP),
                     r.y + layout_.dp(theme::SPACE_S_DP),
                     theme::TEXT_CAPTION, pressed ? theme::Ink : theme::Accent);
        }
    }

    // ---- Статистика ----
    //
    // Три числа о мире, без украшений: сколько здесь прожито, сколько
    // раз здесь умирали и сколько пройдено сюжета.
    if (const Rect r = shift(L.statsTitle); visible(r))
        label(r, T(StrKey::Menu_GroupStats));
    const Rect panel = shift(L.statsPanel);
    if (!visible(panel)) { ui_.clearClip(); return; }
    ui_.cutRect(panel.x, panel.y, panel.w, panel.h, layout_.dp(theme::CHAMFER_PANEL_DP), theme::Panel);
    ui_.cutRectOutline(panel.x, panel.y, panel.w, panel.h, layout_.dp(theme::CHAMFER_PANEL_DP),
                    layout_.dp(theme::STROKE_DP), theme::Stroke);

    const auto* dc = reg ? reg->get<player::DeathCount>(player.entity()) : nullptr;
    const auto* sp = reg ? reg->get<quests::StoryProgress>(player.entity()) : nullptr;
    const u32 storyPct = pauseStoryPercent(sp ? sp->chapter : 0);

    char v[3][48];
    formatPlaytime(worldPlaytimeSec, v[0], sizeof(v[0]));
    std::snprintf(v[1], sizeof(v[1]), "%u", dc ? dc->value : 0u);
    std::snprintf(v[2], sizeof(v[2]), "%u%%", storyPct);
    const char* names[3] = { cfg::tr("Time in world"), cfg::tr("Deaths"),
                             cfg::tr("Main story") };

    for (u32 i = 0; i < PAUSE_STATS; ++i) {
        const Rect rr = shift(L.stats[i]);
        const f32 ty = rr.y + (rr.h - ui_.textHeight(theme::TEXT_BODY)) * 0.5f;
        const f32 vw = ui_.textWidth(v[i], theme::TEXT_BODY);
        const f32 room = rr.w - vw - layout_.dp(theme::SPACE_L_DP) * 2.f;
        const f32 ns = ui_.fitScale(names[i], room, theme::TEXT_BODY);
        const f32 inset = layout_.dp(theme::SPACE_S_DP);
        ui_.text(names[i], rr.x + inset,
                 rr.y + (rr.h - ui_.textHeight(ns)) * 0.5f, ns, theme::TextSecondary);
        ui_.text(v[i], rr.x + rr.w - inset - vw, ty, theme::TEXT_BODY, theme::TextPrimary);
        if (i + 1 < PAUSE_STATS)
            ui_.rect(rr.x, rr.y + rr.h - 1.f, rr.w, 1.f, theme::Stroke);
    }
    // Ход сюжета ещё и полосой: процент — число, полоса — «сколько
    // осталось» одним взглядом.
    {
        const Rect rr = shift(L.stats[2]);
        const f32 bh = layout_.dp(3.f);
        const f32 by = rr.y + rr.h - bh - layout_.dp(theme::SPACE_XS_DP);
        const f32 bx = rr.x + layout_.dp(theme::SPACE_S_DP);
        const f32 bw = rr.w - layout_.dp(theme::SPACE_S_DP) * 2.f;
        ui_.rect(bx, by, bw, bh, theme::Ink);
        ui_.rect(bx, by, bw * (f32)storyPct / 100.f, bh, theme::Accent);
    }
    ui_.clearClip();
}

} // namespace ui
