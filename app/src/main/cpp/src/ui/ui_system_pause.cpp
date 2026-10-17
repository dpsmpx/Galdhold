/**
 * @file ui_system_pause.cpp
 * @brief Интерфейс, UiSystem: пауза: группы пунктов, раскладка, фон меню.
 */
#include "ui_system_internal.h"
#include <algorithm>
#include <cstdio>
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
    static const std::vector<MenuEntry> items = {
        { config::StrKey::Menu_Attributes, Screen::Attributes, MenuGroup::Character },
        { config::StrKey::Menu_Skills,     Screen::SkillTree,  MenuGroup::Character },
        { config::StrKey::Menu_Reputation, Screen::Reputation, MenuGroup::World },
        // Справка — книга-гайд: открывается экраном книги (openGuide).
        { config::StrKey::Menu_Help,       Screen::Book,       MenuGroup::Game, true },
    };
    return items;
}

namespace {

/// Подпись группы паузы.
config::StrKey groupTitleKey(MenuGroup g) {
    switch (g) {
        case MenuGroup::Character: return config::StrKey::Menu_GroupCharacter;
        case MenuGroup::World:     return config::StrKey::Menu_GroupWorld;
        case MenuGroup::Game:      return config::StrKey::Menu_GroupGame;
    }
    return config::StrKey::None;
}

} // namespace

PauseLayout UiSystem::pauseLayout(u32 shelf) const {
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
    // Теперь оба столбца — рядом, через один зазор, и блок стоит по
    // середине области; влезает в высоту — и по высоте тоже. Узкий
    // экран — стопкой, и тогда выручает прокрутка.
    const f32 colGap = layout_.dp(theme::SPACE_XXL_DP);
    const f32 half   = (area.w - colGap) * 0.5f;
    L.columns = half >= layout_.dp(PAUSE_MIN_COL_DP);
    const f32 colW = L.columns ? std::min(half, layout_.dp(PAUSE_MAX_COL_DP)) : area.w;
    const f32 blockW = L.columns ? colW * 2.f + colGap : colW;
    const f32 x0 = area.x + std::max(0.f, (area.w - blockW) * 0.5f);
    const f32 x1 = L.columns ? x0 + colW + colGap : x0;

    const auto& items = menuEntries();
    L.entries.assign(items.size(), Rect{ 0.f, 0.f, 0.f, 0.f });
    f32 y = area.y;
    for (u32 g = 0; g < MENU_GROUPS; ++g) {
        // «Игра» (справка) — в правом столбце, под статистикой: в левом
        // ей места нет — пауза с книгой на полке перестала бы влезать.
        if ((MenuGroup)g == MenuGroup::Game) continue;
        L.groupTitle[g] = { x0, y, colW, labelH };
        y += labelH;
        for (usize k = 0; k < items.size(); ++k) {
            if ((u32)items[k].group != g) continue;
            L.entries[k] = { x0, y, colW, rowH };
            y += rowH + gap;
        }
        y += gap * 0.5f;
    }
    // Библиотека — под разделами: значки прочитанных книг рядом, по
    // ширине столбца. Книги-гайда на полке нет: её дверь в паузе —
    // «Справка», а двух дверей к одному экрану нет (§8.5).
    shelf &= ~(1u << books::BOOK_GUIDE);
    if (shelf & books::LIBRARY_ALL) {
        L.libraryTitle = { x0, y, colW, labelH };
        y += labelH;
        f32 x = x0;
        for (u8 b = 1; b < books::BOOK_COUNT; ++b) {
            if (!((shelf >> b) & 1u)) continue;
            if (x + rowH > x0 + colW + 0.5f) { x = x0; y += rowH + gap; }
            L.books.push_back({ (books::BookId)b, Rect{ x, y, rowH, rowH } });
            x += rowH + gap;
        }
        y += rowH + gap;
        y += gap * 0.5f;
    }
    const f32 sectionsBottom = y - gap * 1.5f;

    f32 sy = L.columns ? area.y : sectionsBottom + gap * 2.f;
    L.statsTitle = { x1, sy, colW, labelH };
    sy += labelH;
    const f32 pad   = layout_.dp(theme::SPACE_S_DP);
    const f32 statH = std::max(layout_.dp(theme::TOUCH_MIN_DP),
                               ui_.textHeight(theme::TEXT_BODY) * 2.2f);
    L.statsPanel = { x1, sy, colW, pad * 2.f + statH * (f32)PAUSE_STATS };
    for (u32 i = 0; i < PAUSE_STATS; ++i)
        L.stats[i] = { x1 + pad, sy + pad + statH * (f32)i, colW - pad * 2.f, statH };

    // Группа «Игра» — под статистикой, тем же видом, что разделы слева.
    f32 gy = L.statsPanel.y + L.statsPanel.h + gap * 1.5f;
    L.groupTitle[(u32)MenuGroup::Game] = { x1, gy, colW, labelH };
    gy += labelH;
    for (usize k = 0; k < items.size(); ++k) {
        if (items[k].group != MenuGroup::Game) continue;
        L.entries[k] = { x1, gy, colW, rowH };
        gy += rowH + gap;
    }
    const f32 bottom = std::max(sectionsBottom, gy - gap);
    L.contentH = bottom - area.y;

    // Влезает в высоту — блок и по высоте посередине, а подложка
    // обжимает его: окно паузы — по размеру разделов и статистики.
    if (L.contentH <= area.h) {
        const f32 dy = (area.h - L.contentH) * 0.5f;
        L.block = { x0, area.y + dy, blockW, L.contentH };
        auto down = [dy](Rect& r) { if (r.w > 0.f) r.y += dy; };
        for (Rect& r : L.groupTitle) down(r);
        for (Rect& r : L.entries)    down(r);
        down(L.libraryTitle);
        for (auto& b : L.books)      down(b.second);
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

void UiSystem::drawPauseMenu(player::Player& player) {
    // Первое, что должен сообщать экран, — что игра остановлена.
    auto* reg = player.registryHandle();
    const auto* lib = reg ? reg->get<books::Library>(player.entity()) : nullptr;
    const PauseLayout L = pauseLayout(lib ? lib->shelf : 0u);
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

    // ---- Разделы ----
    for (u32 g = 0; g < MENU_GROUPS; ++g)
        if (const Rect r = shift(L.groupTitle[g]); visible(r))
            label(r, T(groupTitleKey((MenuGroup)g)));

    // Где книга-гайд: на полке или в сумке — по нажатию «Справки» её
    // открывают или читают командой участника (openGuide).
    const bool guideOnShelf = lib && lib->has(books::BOOK_GUIDE);
    const u16  guideItem = books::bookRegistry().get(books::BOOK_GUIDE).item;
    const auto* inv = player.inventory();
    const i32  guideSlot = (!guideOnShelf && guideItem && inv) ? inv->findItem(guideItem) : -1;

    const auto& items = menuEntries();
    for (usize i = 0; i < items.size(); ++i) {
        const Rect r = shift(L.entries[i]);
        if (!visible(r)) continue;
        const Screen target = items[i].target;
        const bool guide = items[i].guide;
        const bool pressed = drawButton(r, T(items[i].label), ButtonTone::Normal, true,
                                        [this, target, guide, guideOnShelf, guideSlot]() {
                                            if (guide) openGuide(guideOnShelf, guideSlot);
                                            else openScreen(target);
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

    // ---- Библиотека ----
    //
    // Прочитанная книга — значком: открыть и перечитать в любой момент.
    if (const Rect r = shift(L.libraryTitle); r.w > 0.f && visible(r))
        label(r, T(StrKey::Menu_GroupBooks));
    for (const auto& [book, rect] : L.books) {
        const Rect r = shift(rect);
        if (!visible(r)) continue;
        const books::BookId id = book;
        drawButton(r, "", ButtonTone::Normal, true, [this, id]() { openBook(id); });
        const f32 s = r.h * 0.72f;
        itemIcon(ui_, books::bookRegistry().get(id).item,
                 r.x + (r.w - s) * 0.5f, r.y + (r.h - s) * 0.5f, s, COL_WHITE);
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

    const auto* dc = reg ? reg->get<ecs::DeathCount>(player.entity()) : nullptr;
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
