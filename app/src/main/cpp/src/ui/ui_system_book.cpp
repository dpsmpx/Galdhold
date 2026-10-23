/**
 * @file ui_system_book.cpp
 * @brief Интерфейс, UiSystem: развёрнутая книга (books/book.h).
 *
 * Книга — не ещё одно окно (ROADMAP 3.3.5): переплёт кожи, две
 * страницы бумаги с корешком посередине, текст чернилами, значки
 * предметов прямо в строке. Страниц книга не знает — их раскладывает
 * этот экран под свой размер: глава — с новой страницы, запись не
 * рвётся. Листают кнопками в подвале страниц.
 *
 * У книги с главами первый разворот — оглавление (решение автора
 * 18 октября 2026): касание строки открывает разворот с главой.
 */
#include "ui_system_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace ui {

namespace {

/// Плитка книги на полке: значок, под ним название и пометка.
constexpr f32 SHELF_TILE_W_DP = 132.f;
constexpr f32 SHELF_TILE_H_DP = 112.f;
constexpr f32 SHELF_ICON_DP   = 56.f;
constexpr f32 SHELF_PLANK_DP  = 10.f;
/// Книг в ряд — не больше: дальше ряд перестаёт читаться полкой.
constexpr u32 SHELF_MAX_COLS  = 5;

/// Шире двух таких страниц экран — разворот, уже — одна страница.
constexpr f32 BOOK_MIN_PAGE_DP = 260.f;
/// Страница не шире своей высоты: на мониторе книга не растягивается
/// в альбом.
constexpr f32 BOOK_PAGE_MAX_ASPECT = 0.95f;   ///< ширина / высота
/// Корешок между страницами.
constexpr f32 BOOK_SPINE_DP = 10.f;
/// Значок в строке — выше букв: предмет должно быть видно.
constexpr f32 INLINE_ICON = 1.5f;         ///< × высоты букв
/// Значок записи слева — в две с половиной строки.
constexpr f32 ENTRY_ICON = 2.6f;          ///< × высоты букв заголовка
/// Оглавление — в две колонки, только если колонка не уже этого:
/// иначе название главы рвётся на слоги.
constexpr f32 BOOK_TOC_COL_MIN_DP = 170.f;

} // namespace

BookLayout UiSystem::bookLayout() const {
    BookLayout L;
    const Rect b = layout_.menuSheet();
    const f32 m = layout_.dp(theme::SPACE_M_DP);
    const f32 spine = layout_.dp(BOOK_SPINE_DP);
    const f32 availW = b.w - m * 2.f, availH = b.h - m * 2.f;
    L.twoPages = availW - spine >= layout_.dp(BOOK_MIN_PAGE_DP) * 2.f;
    const f32 n = L.twoPages ? 2.f : 1.f;
    const f32 gaps = L.twoPages ? spine : 0.f;
    const f32 pageW = std::min((availW - gaps) / n, availH * BOOK_PAGE_MAX_ASPECT);
    const f32 pageH = availH;
    const f32 coverW = pageW * n + gaps + m * 2.f;
    L.cover = { b.x + (b.w - coverW) * 0.5f, b.y, coverW, b.h };
    L.page[0] = { L.cover.x + m, L.cover.y + m, pageW, pageH };
    if (L.twoPages) L.page[1] = { L.page[0].x + pageW + spine, L.page[0].y, pageW, pageH };

    L.pad   = layout_.dp(theme::SPACE_L_DP);
    L.headH = ui_.textHeight(theme::TEXT_LABEL) + layout_.dp(theme::SPACE_S_DP);
    L.footH = layout_.dp(theme::TOUCH_MIN_DP);
    const Rect& last = L.twoPages ? L.page[1] : L.page[0];
    const f32 bw = layout_.dp(theme::TOUCH_MIN_DP) * 1.5f;
    const f32 fy = L.page[0].y + L.page[0].h - L.footH - layout_.dp(theme::SPACE_XS_DP);
    L.prev = { L.page[0].x + layout_.dp(theme::SPACE_S_DP), fy, bw, L.footH };
    L.next = { last.x + last.w - layout_.dp(theme::SPACE_S_DP) - bw, fy, bw, L.footH };
    return L;
}

Rect UiSystem::bookContentsEntry(u32 chapter) const {
    for (const auto& [ch, r] : bookJumpRects_)
        if (ch == chapter) return r;
    return { 0.f, 0.f, 0.f, 0.f };
}

u32 UiSystem::bookSpreadCount() const {
    const u32 per = bookLayout().twoPages ? 2u : 1u;
    return std::max<u32>(1u, ((u32)bookPages_.size() + per - 1u) / per);
}

void UiSystem::openBook(books::BookId id) {
    openBook_ = books::compose(id);
    bookSpread_ = 0;
    bookPagedW_ = -1.f;
    openScreen(Screen::Book);
    audio::events().turnPage();
}

void UiSystem::openShelfBook(books::BookId id, bool onShelf, i32 bagSlot) {
    if (onShelf || bagSlot < 0) { openBook(id); return; }
    player::ScreenAction a;
    a.kind = player::ScreenActionKind::UseItem;
    a.slot = (u32)bagSlot;
    act(a);
}

// ============================================================
// Полка книг
// ============================================================
//
// Кнопка «Книги» паузы открывает полку, а не сразу книгу (поручение
// автора 19 октября 2026, ROADMAP 3.3.9): книг будет больше одной, и
// справка — тоже книга на ней. Прежде прочитанные книги стояли значками
// прямо в паузе, а справка была отдельной кнопкой и повторяла значок
// той же книги.

std::vector<books::BookId> shelfBooks(u32 shelf, u32 bag) {
    std::vector<books::BookId> out{ books::BOOK_GUIDE };
    for (u8 b = 1; b < books::BOOK_COUNT; ++b) {
        if (b == books::BOOK_GUIDE) continue;
        if (((shelf | bag) >> b) & 1u) out.push_back((books::BookId)b);
    }
    return out;
}

BookshelfLayout UiSystem::bookshelfLayout(u32 shelf, u32 bag) const {
    BookshelfLayout L;
    const Rect area = layout_.menuArea();
    const f32 pad   = layout_.dp(theme::PANEL_PAD_DP);
    const f32 gap   = layout_.dp(theme::SPACE_L_DP);
    const f32 tileW = layout_.dp(SHELF_TILE_W_DP);
    const f32 tileH = layout_.dp(SHELF_TILE_H_DP);
    const f32 plank = layout_.dp(SHELF_PLANK_DP);

    const std::vector<books::BookId> ids = shelfBooks(shelf, bag);
    const u32 n = (u32)ids.size();
    const u32 fit = (u32)std::max(1.f, std::floor((area.w - pad * 2.f + gap) / (tileW + gap)));
    const u32 cols = std::max(1u, std::min({ n, fit, SHELF_MAX_COLS }));
    const u32 rows = (n + cols - 1u) / cols;
    const f32 rowStep = tileH + plank + gap;
    const f32 w = pad * 2.f + (f32)cols * tileW + (f32)(cols - 1u) * gap;
    const f32 h = pad * 2.f + (f32)rows * rowStep - gap;
    // По середине области по ширине и сверху: полка растёт вниз, а
    // заголовок остаётся на месте.
    L.panel = { area.x + std::max(0.f, (area.w - w) * 0.5f), area.y, std::min(w, area.w), h };
    for (u32 i = 0; i < n; ++i) {
        const u32 c = i % cols, r = i / cols;
        L.books.push_back({ ids[i], Rect{ L.panel.x + pad + (f32)c * (tileW + gap),
                                          L.panel.y + pad + (f32)r * rowStep, tileW, tileH } });
    }
    for (u32 r = 0; r < rows; ++r)
        L.planks.push_back({ L.panel.x + pad * 0.5f, L.panel.y + pad + (f32)r * rowStep + tileH,
                             L.panel.w - pad, plank });
    return L;
}

void UiSystem::drawBookshelfScreen(player::Player& player) {
    auto* reg = player.registryHandle();
    const auto* lib = reg ? reg->get<books::Library>(player.entity()) : nullptr;
    const auto* inv = player.inventory();
    const u32 shelf = lib ? lib->shelf : 0u;
    // Книги в сумке, ещё не прочитанные: с полки их читают тем же
    // действием, что «Читать» в сумке.
    u32 bag = 0;
    i32 bagSlot[books::BOOK_COUNT];
    for (u8 b = 0; b < books::BOOK_COUNT; ++b) {
        const u16 item = books::bookRegistry().get((books::BookId)b).item;
        bagSlot[b] = (b != books::BOOK_NONE && item && inv && !((shelf >> b) & 1u))
                         ? inv->findItem(item) : -1;
        if (bagSlot[b] >= 0) bag |= 1u << b;
    }
    const BookshelfLayout L = bookshelfLayout(shelf, bag);
    drawMenuBackdrop(T(StrKey::Menu_Books), &L.panel);
    drawCloseButton([this]() { closeToPrevious(); });

    // Своей панели нет: подложка меню уже обжимает полку
    // (drawMenuBackdrop), вторая рамка внутри неё читалась как окно в
    // окне.
    // Доски — цветом переплёта: полка того же дерева и кожи, что книги.
    for (const Rect& p : L.planks) {
        ui_.rect(p.x, p.y, p.w, p.h, theme::BookCover);
        ui_.rect(p.x, p.y + p.h - layout_.dp(2.f), p.w, layout_.dp(2.f), theme::BookCoverEdge);
    }

    for (const auto& slot : L.books) {
        const books::BookId id = slot.id;
        const Rect& r = slot.r;
        const bool onShelf = (shelf >> id) & 1u;
        const i32 bs = bagSlot[id];
        const bool pressed = drawButton(r, "", ButtonTone::Normal, true,
                                        [this, id, onShelf, bs]() { openShelfBook(id, onShelf, bs); });
        const books::BookDef& def = books::bookRegistry().get(id);
        const f32 inner = layout_.dp(theme::SPACE_S_DP);
        const f32 is = layout_.dp(SHELF_ICON_DP);
        itemIcon(ui_, def.item, r.x + (r.w - is) * 0.5f, r.y + inner, is, COL_WHITE);
        // Название — под значком, в ширину плитки, подписью (`Label`) в
        // одну-две строки по словам: его обязаны прочесть, а ужатое до
        // ширины плитки оно выходило в пиксель шрифта (аудит новых
        // экранов, Н2). Мельче — только слово, которое и одно не встаёт.
        // Непрочитанная книга из сумки — с пометкой.
        const std::string title = cfg::tr(def.title.c_str());
        const f32 tw = r.w - inner * 2.f;
        std::vector<std::string> lines;
        for (usize i = 0; i < title.size();) {
            while (i < title.size() && title[i] == ' ') ++i;
            usize j = i;
            while (j < title.size() && title[j] != ' ') ++j;
            if (j == i) break;
            const std::string word = title.substr(i, j - i);
            if (!lines.empty() && lines.size() < 2 &&
                ui_.textWidth(lines.back() + " " + word, theme::TEXT_LABEL) <= tw)
                lines.back() += " " + word;
            else if (lines.size() < 2)
                lines.push_back(word);
            else
                lines.back() += " " + word;
            i = j;
        }
        f32 ts = theme::TEXT_LABEL;
        for (const std::string& l : lines) ts = std::min(ts, ui_.fitScale(l, tw, theme::TEXT_LABEL));
        f32 ty = r.y + inner + is + inner;
        for (const std::string& l : lines) {
            ui_.text(l, r.x + (r.w - ui_.textWidth(l, ts)) * 0.5f, ty, ts,
                     pressed ? theme::Ink : theme::TextPrimary);
            ty += ui_.lineStep(ts);
        }
        ty -= ui_.lineStep(ts);
        if (!onShelf && bs >= 0) {
            ty += ui_.lineStep(ts);
            const char* mark = cfg::tr("Unread");
            const f32 ms = ui_.fitScale(mark, tw, theme::TEXT_CAPTION);
            ui_.text(mark, r.x + (r.w - ui_.textWidth(mark, ms)) * 0.5f, ty, ms,
                     pressed ? theme::Ink : theme::Accent);
        }
    }
}

void UiSystem::turnBookPage(i32 d) {
    const i32 last = (i32)bookSpreadCount() - 1;
    bookSpread_ = (u32)std::clamp((i32)bookSpread_ + d, 0, std::max(0, last));
}

void UiSystem::paginateBook(f32 w, f32 h) {
    bookPages_.clear();
    bookChapterPage_.clear();
    bookPagedW_ = w;
    bookPagedH_ = h;
    bookPagedGlyph_ = ui_.glyphPx(theme::TEXT_BODY);

    // Слова и значки размеченного текста — по одному.
    auto tokens = [](const std::string& markup) {
        std::vector<BookTok> out;
        for (const books::Run& r : books::parseRuns(markup)) {
            if (r.icon) { out.push_back({ std::string(), r.icon }); continue; }
            usize i = 0;
            while (i < r.text.size()) {
                while (i < r.text.size() && (r.text[i] == ' ' || r.text[i] == '\n')) ++i;
                usize j = i;
                while (j < r.text.size() && r.text[j] != ' ' && r.text[j] != '\n') ++j;
                if (j > i) out.push_back({ r.text.substr(i, j - i), 0 });
                i = j;
            }
        }
        return out;
    };
    // Перенос по словам: значок — слово шириной в свой размер.
    auto wrap = [&](const std::string& markup, f32 maxW, f32 scale) {
        const f32 iconS = ui_.textHeight(scale) * INLINE_ICON;
        const f32 sp = ui_.textWidth(" ", scale);
        std::vector<std::vector<BookTok>> lines(1);
        f32 x = 0.f;
        for (BookTok& t : tokens(markup)) {
            const f32 tw = t.icon ? iconS : ui_.textWidth(t.text, scale);
            const f32 need = lines.back().empty() ? tw : x + sp + tw;
            if (!lines.back().empty() && need > maxW) {
                lines.emplace_back();
                x = tw;
            } else {
                x = need;
            }
            lines.back().push_back(std::move(t));
        }
        if (lines.back().empty()) lines.pop_back();
        return lines;
    };
    // Шаг строки: со значком — выше, под значок; без него — обычный,
    // иначе книга теряла треть страницы на воздух.
    auto stepOf = [&](f32 scale, const std::vector<BookTok>& toks) {
        bool icon = false;
        for (const BookTok& t : toks) icon = icon || t.icon != 0;
        const f32 base = ui_.lineStep(scale);
        return icon ? std::max(base, ui_.textHeight(scale) * INLINE_ICON + layout_.dp(2.f)) : base;
    };

    BookPage page;
    f32 y = 0.f;
    auto flush = [&]() {
        if (page.lines.empty()) return;
        bookPages_.push_back(std::move(page));
        page = BookPage{};
        y = 0.f;
    };
    const f32 blockGap = layout_.dp(theme::SPACE_M_DP);

    for (const books::Chapter& ch : openBook_.chapters) {
        flush();
        bookChapterPage_.push_back((u32)bookPages_.size());
        page.chapter = ch.title;
        // Заголовок главы — крупно, цветом заголовков книги.
        for (auto& l : wrap(ch.title, w, theme::TEXT_TITLE)) {
            const f32 step = stepOf(theme::TEXT_TITLE, l);
            page.lines.push_back({ std::move(l), 0.f, y, step, theme::TEXT_TITLE,
                                   theme::BookInkAccent, 0, 0.f });
            y += step;
        }
        y += blockGap;

        for (const books::Block& blk : ch.blocks) {
            // Абзац течёт со страницы на страницу по строкам: место под
            // ним не пустеет.
            if (blk.kind == books::BlockKind::Text) {
                for (auto& l : wrap(blk.text, w, theme::TEXT_BODY)) {
                    const f32 step = stepOf(theme::TEXT_BODY, l);
                    if (y > 0.f && y + step > h) {
                        const std::string chapter = page.chapter;
                        flush();
                        page.chapter = chapter;
                    }
                    page.lines.push_back({ std::move(l), 0.f, y, step, theme::TEXT_BODY,
                                           theme::BookInk, 0, 0.f });
                    y += step;
                }
                y += blockGap;
                continue;
            }
            // Запись — целиком: значок и строки рядом с ним не рвутся.
            std::vector<BookLine> lines;
            f32 bh = 0.f;
            {
                const f32 iconS = ui_.textHeight(theme::TEXT_BODY) * ENTRY_ICON;
                const f32 tx = iconS + layout_.dp(theme::SPACE_S_DP);
                f32 ty = 0.f;
                for (auto& l : wrap(blk.text, w - tx, theme::TEXT_BODY)) {
                    const f32 step = stepOf(theme::TEXT_BODY, l);
                    lines.push_back({ std::move(l), tx, ty, step, theme::TEXT_BODY,
                                      theme::BookInk, 0, 0.f });
                    ty += step;
                }
                for (auto& l : wrap(blk.detail, w - tx, theme::TEXT_LABEL)) {
                    const f32 step = stepOf(theme::TEXT_LABEL, l);
                    lines.push_back({ std::move(l), tx, ty, step, theme::TEXT_LABEL,
                                      theme::BookInkSoft, 0, 0.f });
                    ty += step;
                }
                if (lines.empty()) lines.push_back({ {}, tx, 0.f, ui_.lineStep(theme::TEXT_BODY),
                                                     theme::TEXT_BODY, theme::BookInk, 0, 0.f });
                lines.front().bigIcon = blk.icon;
                lines.front().bigIconS = iconS;
                bh = std::max(ty, iconS);
            }
            // Не влезает — с новой страницы; шапка главы та же.
            if (y > 0.f && y + bh > h) {
                const std::string chapter = page.chapter;
                flush();
                page.chapter = chapter;
            }
            for (BookLine& l : lines) {
                l.y += y;
                page.lines.push_back(std::move(l));
            }
            y += bh + blockGap;
        }
    }
    flush();

    // ---- Оглавление: страницы перед главами ----
    // Глава одна — оглавлению нечего перечислять.
    if (openBook_.chapters.size() < 2) return;
    const char* contents = T(StrKey::Book_Contents);
    // Строка нажимается — не ниже пальца (theme::TOUCH_MIN_DP).
    const f32 rowH = layout_.dp(theme::TOUCH_MIN_DP);
    const f32 colGap = layout_.dp(theme::SPACE_M_DP);
    const f32 numGap = layout_.dp(theme::SPACE_S_DP);
    // Номер страницы справа от названия: место — под три цифры.
    const f32 numW = ui_.textWidth("000", theme::TEXT_BODY);
    // Колонки текут как газетные: первая сверху вниз, затем вторая,
    // затем следующая страница.
    auto contentsPages = [&](u32 cols) {
        std::vector<BookPage> out;
        BookPage pg;
        pg.chapter = contents;
        f32 top = 0.f;
        for (auto& l : wrap(contents, w, theme::TEXT_TITLE)) {
            const f32 step = stepOf(theme::TEXT_TITLE, l);
            pg.lines.push_back({ std::move(l), 0.f, top, step, theme::TEXT_TITLE,
                                 theme::BookInkAccent, 0, 0.f });
            top += step;
        }
        top += blockGap;
        const f32 colW = (w - colGap * (f32)(cols - 1u)) / (f32)cols;
        u32 col = 0;
        f32 cy = top;
        for (u32 i = 0; i < (u32)openBook_.chapters.size(); ++i) {
            auto lines = wrap(openBook_.chapters[i].title, colW - numW - numGap, theme::TEXT_BODY);
            f32 lh = 0.f;
            for (const auto& l : lines) lh += stepOf(theme::TEXT_BODY, l);
            const f32 cellH = std::max(rowH, lh + layout_.dp(theme::SPACE_XS_DP) * 2.f);
            if (cy > top && cy + cellH > h) {
                if (++col >= cols) {
                    out.push_back(std::move(pg));
                    pg = BookPage{};
                    pg.chapter = contents;
                    col = 0;
                    top = 0.f;
                }
                cy = top;
            }
            const f32 cx = (colW + colGap) * (f32)col;
            f32 ty = cy + (cellH - lh) * 0.5f;
            for (auto& l : lines) {
                const f32 step = stepOf(theme::TEXT_BODY, l);
                pg.lines.push_back({ std::move(l), cx, ty, step, theme::TEXT_BODY,
                                     theme::BookInk, 0, 0.f });
                ty += step;
            }
            pg.jumps.push_back({ cx, cy, colW, cellH, i, bookChapterPage_[i] });
            cy += cellH;
        }
        out.push_back(std::move(pg));
        return out;
    };
    std::vector<BookPage> toc = contentsPages(1);
    // Не помещается на первый разворот — в две колонки, если страница
    // для них достаточно широка.
    const u32 perSpread = bookLayout().twoPages ? 2u : 1u;
    if (toc.size() > perSpread && w >= layout_.dp(BOOK_TOC_COL_MIN_DP) * 2.f + colGap) {
        std::vector<BookPage> two = contentsPages(2);
        if (two.size() < toc.size()) toc = std::move(two);
    }
    // Главы сдвигаются за оглавление.
    const u32 shift = (u32)toc.size();
    for (u32& p : bookChapterPage_) p += shift;
    for (BookPage& pg : toc)
        for (BookJump& j : pg.jumps) j.page += shift;
    bookPages_.insert(bookPages_.begin(), std::make_move_iterator(toc.begin()),
                      std::make_move_iterator(toc.end()));
}

void UiSystem::drawBookScreen() {
    const BookLayout L = bookLayout();

    // Затемнение — как под любым экраном меню, и открытие проявляет
    // книгу тем же движением (applyOpenMotion). Подложки-окна нет:
    // книга лежит прямо на затемнённом мире.
    const bool first = motionScrimFrom_ == MOTION_NONE;
    if (first) motionScrimFrom_ = ui_.vertexCount();
    drawScreenScrim(theme::ALPHA_SCRIM);
    if (first) { motionFrom_ = ui_.vertexCount(); motionContentFrom_ = ui_.vertexCount(); }
    menuSheet_ = L.cover;

    drawCloseButton([this]() { closeToPrevious(); });
    if (openBook_.id == books::BOOK_NONE) return;

    // Название книги — заголовком экрана, над переплётом.
    {
        const Rect t = layout_.menuTitle();
        const f32 ts = ui_.fitScale(openBook_.title, t.w, theme::TEXT_TITLE);
        ui_.text(openBook_.title, t.x, t.y + (t.h - ui_.textHeight(ts)) * 0.5f, ts,
                 theme::TextPrimary);
        // Строка состояния окна — правее названия (drawWindowStatus).
        titleTextRight_ = t.x + ui_.textWidth(openBook_.title, ts);
    }

    // ---- Переплёт и страницы ----
    const f32 cut = layout_.dp(theme::CHAMFER_PANEL_DP);
    ui_.cutRect(L.cover.x, L.cover.y, L.cover.w, L.cover.h, cut, theme::BookCover);
    ui_.cutRectOutline(L.cover.x, L.cover.y, L.cover.w, L.cover.h, cut,
                       layout_.dp(theme::STROKE_DP), theme::BookCoverEdge);
    const u32 nPages = L.twoPages ? 2u : 1u;
    for (u32 i = 0; i < nPages; ++i) {
        const Rect& p = L.page[i];
        // Обрез: пара полос под страницей — стопка листов.
        const f32 e = layout_.dp(2.f);
        ui_.rect(p.x + e, p.y + p.h, p.w - e * 2.f, e, theme::BookPageShade);
        ui_.rect(p.x, p.y, p.w, p.h, theme::BookPage);
        // У корешка бумага темнее: страница уходит в переплёт.
        const f32 sw = layout_.dp(theme::SPACE_M_DP);
        const bool leftOfSpine = L.twoPages && i == 0;
        const bool rightOfSpine = L.twoPages && i == 1;
        if (leftOfSpine)  ui_.rect(p.x + p.w - sw, p.y, sw, p.h, theme::BookPageShade);
        if (rightOfSpine) ui_.rect(p.x, p.y, sw, p.h, theme::BookPageShade);
    }
    if (L.twoPages) {
        const f32 sx = L.page[0].x + L.page[0].w;
        ui_.rect(sx, L.page[0].y, L.page[1].x - sx, L.page[0].h, theme::BookCoverEdge);
    }

    // ---- Раскладка — под эти страницы ----
    const f32 textW = L.page[0].w - L.pad * 2.f;
    const f32 textH = L.page[0].h - L.pad * 2.f - L.headH - L.footH;
    if (textW != bookPagedW_ || textH != bookPagedH_ ||
        ui_.glyphPx(theme::TEXT_BODY) != bookPagedGlyph_) {
        paginateBook(textW, textH);
        turnBookPage(0);
    }

    // ---- Страницы разворота ----
    const u32 first0 = bookSpread_ * nPages;
    bookJumpRects_.clear();
    for (u32 i = 0; i < nPages; ++i) {
        const Rect& p = L.page[i];
        const u32 pi = first0 + i;
        // Шапка: у левой — название книги, у правой — глава.
        const char* head = (i == 0 && L.twoPages) ? openBook_.title.c_str()
                         : pi < bookPages_.size() ? bookPages_[pi].chapter.c_str() : "";
        const f32 hs = ui_.fitScale(head, p.w - L.pad * 2.f, theme::TEXT_CAPTION);
        const f32 hw = ui_.textWidth(head, hs);
        ui_.text(head, p.x + (p.w - hw) * 0.5f, p.y + L.pad * 0.5f, hs, theme::BookInkSoft);
        ui_.rect(p.x + L.pad, p.y + L.pad * 0.5f + L.headH, p.w - L.pad * 2.f, 1.f,
                 theme::BookPageShade);

        if (pi < bookPages_.size()) {
            const f32 ox = p.x + L.pad, oy = p.y + L.pad + L.headH;
            // Строки оглавления: касание — разворот с главой; под
            // пальцем строка темнеет, справа — номер её страницы.
            for (const BookJump& j : bookPages_[pi].jumps) {
                const Rect r{ ox + j.x, oy + j.y, j.w, j.h };
                const u32 target = j.page;
                const int idx = ui_.pushInteractiveRect(r, [this, target, nPages]() {
                    audio::events().turnPage();
                    bookSpread_ = target / nPages;
                    turnBookPage(0);
                });
                bookJumpRects_.push_back({ j.chapter, r });
                if (ui_.isInteractivePressed(idx))
                    ui_.rect(r.x, r.y, r.w, r.h, theme::BookPageShade);
                ui_.rect(r.x, r.y + r.h - 1.f, r.w, 1.f, theme::BookPageShade);
                char num[16];
                std::snprintf(num, sizeof(num), "%u", target + 1u);
                const f32 nw = ui_.textWidth(num, theme::TEXT_BODY);
                ui_.text(num, r.x + r.w - nw, r.y + (r.h - ui_.textHeight(theme::TEXT_BODY)) * 0.5f,
                         theme::TEXT_BODY, theme::BookInkSoft);
            }
            for (const BookLine& l : bookPages_[pi].lines) {
                const f32 th = ui_.textHeight(l.scale);
                const f32 iconS = th * INLINE_ICON;
                // Строка по середине своего шага: значок выше букв.
                const f32 by = oy + l.y + (l.h - th) * 0.5f;
                if (l.bigIcon)
                    itemIcon(ui_, l.bigIcon, ox, oy + l.y, l.bigIconS, COL_WHITE);
                f32 x = ox + l.x;
                const f32 sp = ui_.textWidth(" ", l.scale);
                for (usize k = 0; k < l.toks.size(); ++k) {
                    if (k) x += sp;
                    const BookTok& t = l.toks[k];
                    if (t.icon) {
                        itemIcon(ui_, t.icon, x, by - (iconS - th) * 0.5f, iconS, COL_WHITE);
                        x += iconS;
                    } else {
                        ui_.text(t.text, x, by, l.scale, l.color);
                        x += ui_.textWidth(t.text, l.scale);
                    }
                }
            }
        }

        // Подвал: номер страницы посередине — того, что на странице
        // осталось от кнопок листания: на узкой странице середина
        // приходилась на кнопку, и номер наезжал на неё.
        if (pi < bookPages_.size()) {
            char num[16];
            std::snprintf(num, sizeof(num), "%u", pi + 1u);
            const f32 nw = ui_.textWidth(num, theme::TEXT_LABEL);
            f32 lo = p.x, hi = p.x + p.w;
            if (L.prev.x >= p.x && L.prev.x < p.x + p.w) lo = std::max(lo, L.prev.x + L.prev.w);
            if (L.next.x >= p.x && L.next.x < p.x + p.w) hi = std::min(hi, L.next.x);
            ui_.text(num, lo + (hi - lo - nw) * 0.5f,
                     L.prev.y + (L.prev.h - ui_.textHeight(theme::TEXT_LABEL)) * 0.5f,
                     theme::TEXT_LABEL, theme::BookInkSoft);
        }
    }

    // ---- Листание ----
    const u32 spreads = bookSpreadCount();
    // Кнопка щёлкает сама (drawButton); лист — шелестит.
    drawButton(L.prev, "<", ButtonTone::Normal, bookSpread_ > 0,
               [this]() { audio::events().turnPage(); turnBookPage(-1); });
    drawButton(L.next, ">", ButtonTone::Normal, bookSpread_ + 1 < spreads,
               [this]() { audio::events().turnPage(); turnBookPage(1); });
}

} // namespace ui
