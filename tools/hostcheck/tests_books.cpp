/**
 * @file tests_books.cpp
 * @brief Книги (ROADMAP 3.3.7): общий класс книг, книга рецептов, её
 *        продажа в стартовой деревне, полка в паузе и окно ремесла сеткой.
 */
#include "tests_common.h"
#include "books/book.h"
#include "crafting/crafting.h"
#include "crafting/recipe.h"
#include "items/item_use.h"
#include "save/save_player.h"
#include "settlement/settlement.h"
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace {

bool hasTextOn(const std::vector<std::string>& seen, const char* part) {
    for (const auto& s : seen) if (s.find(part) != std::string::npos) return true;
    return false;
}

} // namespace

void testBooks() {
    group("книги: из файла и собранные кодом, библиотека, прилавок");
    const RussianForTest ru;
    char m[320];

    // ---- 1. Книга рецептов описана файлом и знает свой предмет ----
    const books::BookDef& def = books::bookRegistry().get(books::BOOK_RECIPES);
    check(def.key == "recipes" && def.item == items::ITEM_RECIPE_BOOK &&
              def.generator == books::Generator::Recipes && !def.chapters.empty(),
          "книга рецептов — из content/books.toml: предмет, сборщик, глава из файла");
    check(items::items().get(items::ITEM_RECIPE_BOOK).category == items::ItemCategory::Book &&
              books::bookRegistry().byItem(items::ITEM_RECIPE_BOOK) == books::BOOK_RECIPES,
          "предмет «Книга рецептов» — книга, и книга знает его");

    // ---- 2. Разметка значков ----
    {
        const auto runs = books::parseRuns("из [item:stick] палки и [item:nope] сна");
        const bool ok = runs.size() == 3 && runs[0].text == "из " && runs[1].icon == items::ITEM_STICK &&
                        runs[2].icon == 0 && runs[2].text == " палки и [item:nope] сна";
        check(ok, "«[item:ключ]» — значок предмета, незнакомый ключ остаётся текстом");
    }

    // ---- 3. Книга рецептов покрывает все рецепты, каждый — раз ----
    {
        const books::Book b = books::compose(books::BOOK_RECIPES);
        std::vector<u32> seen(crafting::recipes().count() + 1, 0);
        u32 entries = 0, iconsInDetail = 0;
        for (usize c = 1; c < b.chapters.size(); ++c)
            for (const books::Block& blk : b.chapters[c].blocks) {
                if (blk.kind != books::BlockKind::Entry) continue;
                ++entries;
                for (const books::Run& r : books::parseRuns(blk.detail)) iconsInDetail += r.icon != 0;
                // Запись — по выходу рецепта и станку главы.
                for (const crafting::Recipe& r : crafting::recipes().all())
                    if (r.output.itemId == blk.icon &&
                        (b.chapters[c].title == (r.station == crafting::StationType::None
                             ? std::string(config::L().get(config::StrKey::Craft_ByHand))
                             : std::string(crafting::stationName(r.station)))))
                        ++seen[r.id];
            }
        u32 missing = 0;
        for (const crafting::Recipe& r : crafting::recipes().all())
            if (r.output.itemId != items::ITEM_NONE && seen[r.id] == 0) ++missing;
        std::snprintf(m, sizeof(m), "рецептов %zu, записей %u, без записи %u; значков в составе %u",
                      crafting::recipes().count(), entries, missing, iconsInDetail);
        check(b.title == "Книга рецептов" && entries >= crafting::recipes().count() &&
                  missing == 0 && iconsInDetail >= entries, m);
        check(b.chapters.front().title == "Как читать эту книгу" &&
                  b.chapters.front().blocks.size() == 3,
              "глава из файла — первой, на языке игрока");
    }

    // ---- 4. Прочитанная — из сумки на полку ----
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        auto* inv = pl.inventory();
        inv->addItem(items::ITEM_RECIPE_BOOK, 1);
        const i32 slot = inv->findItem(items::ITEM_RECIPE_BOOK);
        check(slot >= 0 && books::owns(reg, pl.entity(), books::BOOK_RECIPES) &&
                  !reg.get<books::Library>(pl.entity())->has(books::BOOK_RECIPES),
              "купленная книга — в сумке, на полке её ещё нет");
        const auto r = items::useItemFromSlot(reg, pl.entity(), (u32)slot);
        const auto* lib = reg.get<books::Library>(pl.entity());
        check(r == items::UseResult::Read && inv->countOf(items::ITEM_RECIPE_BOOK) == 0 &&
                  lib && lib->has(books::BOOK_RECIPES) &&
                  books::owns(reg, pl.entity(), books::BOOK_RECIPES),
              "прочитанная уходит из сумки на полку и остаётся у игрока");

        // Полка переживает сохранение.
        save::ByteWriter w;
        save::serializePlayer(w, reg, pl.entity());
        ecs::Registry reg2;
        player::Player pl2;
        pl2.init(reg2, glm::vec3(0.f, 64.f, 0.f));
        save::ByteReader rd(w.data());
        const bool loaded = save::deserializePlayer(rd, reg2, pl2.entity());
        const auto* lib2 = reg2.get<books::Library>(pl2.entity());
        check(loaded && lib2 && lib2->shelf == lib->shelf, "полка — в сохранении участника");
    }

    // ---- 5. Прилавок: не со склада, около 15 монет, одна на участника ----
    {
        constexpr u64 SEED = 0x71A6E;
        world::TerrainGenerator gen(SEED);
        settlement::Settlements towns;
        settlement::Settlement* town = nullptr;
        for (i32 sz = -8; sz <= 8 && !town; ++sz)
            for (i32 sx = -8; sx <= 8 && !town; ++sx)
                if (settlement::Settlement* t = towns.at(gen, sx, sz, SEED);
                    t && t->count(settlement::Profession::Trader) > 0) town = t;
        check(town != nullptr, "деревня с торговцем нашлась");
        if (!town) return;

        ecs::Registry reg;
        reg.setService(&towns);
        const ecs::Entity buyer = reg.create();
        reg.add(buyer, items::Inventory{});
        reg.add(buyer, items::Wallet{ 1000 });
        const ecs::Entity trader = reg.create();
        trade::TradeInventory shop;
        trade::setupCounter(shop, settlement::Profession::Trader, town->id);
        check(!shop.find(items::ITEM_RECIPE_BOOK), "у прилавка обычной деревни книги нет");
        trade::offerBook(shop, items::ITEM_RECIPE_BOOK);
        reg.add(trader, shop);

        const u32 stock0 = town->stockOf(items::ITEM_RECIPE_BOOK);
        const trade::Quote q = trade::quoteBuy(reg, buyer, trader, items::ITEM_RECIPE_BOOK, 1);
        std::snprintf(m, sizeof(m), "книга на прилавке: %u монет, итог %d",
                      q.unitPrice, (int)q.result);
        check(q.result == trade::TradeResult::Ok && q.unitPrice >= 10 && q.unitPrice <= 20, m);
        check(trade::buy(reg, buyer, trader, items::ITEM_RECIPE_BOOK, 1) == trade::TradeResult::Ok &&
                  reg.get<items::Inventory>(buyer)->countOf(items::ITEM_RECIPE_BOOK) == 1 &&
                  town->stockOf(items::ITEM_RECIPE_BOOK) == stock0,
              "куплена — в сумке, склад деревни не тронут");
        check(trade::quoteBuy(reg, buyer, trader, items::ITEM_RECIPE_BOOK, 1).result ==
                  trade::TradeResult::AlreadyOwned,
              "есть — вторую не продают");
        // На полке — тоже есть.
        reg.get<items::Inventory>(buyer)->removeItem(items::ITEM_RECIPE_BOOK, 1);
        reg.add(buyer, books::Library{});
        reg.get<books::Library>(buyer)->add(books::BOOK_RECIPES);
        check(trade::quoteBuy(reg, buyer, trader, items::ITEM_RECIPE_BOOK, 1).result ==
                  trade::TradeResult::AlreadyOwned,
              "прочитанная на полке — тоже есть, второй не продают");
    }

    // ---- 6. В мире: книгу выкладывают старосты всех деревень, и только они ----
    //
    // Решение автора 16 октября 2026 (прежде — торговец первой деревни).
    // У старосты — прилавок с одной книгой; у торговца, трактирщика,
    // мастера, кузнеца и знахаря книги нет. Две деревни — стартовая и
    // соседняя: продаёт не одна, а каждая. Проверяется тем, что выставил
    // спавнер жителей в построенном мире, а не текстом исходника
    // (находка проверяющего PR #184).
    {
        u64 seed = 0;
        world::SliceSite start{}, next{};
        for (u64 s = 1; s < 400 && !seed; ++s) {
            const world::SlicePlan& plan = world::slicePlan(s);
            const world::SliceSite& a = plan.at(world::SliceRole::StartVillage);
            const world::SliceSite& b = plan.at(world::SliceRole::NextVillage);
            if (!a.exists || !b.exists) continue;
            world::TerrainGenerator gen(s);
            settlement::Settlements towns;
            const settlement::Settlement* ta = towns.at(gen, a.cell.x, a.cell.y, s);
            const settlement::Settlement* tb = towns.at(gen, b.cell.x, b.cell.y, s);
            if (ta && tb && ta->count(settlement::Profession::Elder) > 0 &&
                tb->count(settlement::Profession::Elder) > 0 &&
                ta->count(settlement::Profession::Trader) > 0) {
                seed = s; start = a; next = b;
            }
        }
        check(seed != 0, "нашёлся мир, где старосты есть в стартовой и в соседней деревне");
        if (!seed) return;

        // Кто из выставленных спавнером жителей продаёт книгу: старосты
        // и прочие прилавки — отдельно.
        struct Seen { u32 elders = 0, eldersWithBook = 0, othersWithBook = 0, traders = 0; };
        auto visit = [&](const world::SliceSite& v) {
            Seen out;
            world::ChunkManager mgr(seed, 3);
            const glm::vec3 at{ (f32)v.center.x + 0.5f, (f32)v.center.y, (f32)v.center.z + 0.5f };
            bool ready = false;
            for (int i = 0; i < 3000 * SLOW_BUILD && !ready; ++i) {
                mgr.update(at);
                ready = mgr.isReadyAt(v.center.x, v.center.z) && mgr.pendingJobs() == 0;
                if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            if (!ready) return out;
            ecs::Registry reg;
            npc::NpcSpawner ns;
            for (int i = 0; i < 40; ++i) ns.update(mgr, reg, sim::one({ ecs::Entity{}, at }), seed, 0.5f);
            auto& pool = reg.pool<trade::TradeInventory>();
            for (usize i = 0; i < pool.size(); ++i) {
                const ecs::Entity e = pool.entityAt((u32)i);
                const auto* shop = pool.get(e);
                const auto* tag = reg.get<npc::NpcTag>(e);
                if (!shop || !tag) continue;
                const bool book = shop->find(items::ITEM_RECIPE_BOOK) != nullptr;
                if (tag->id == npc::NPC_TRADER) ++out.traders;
                if (tag->id == npc::NPC_QUEST_GIVER) {
                    ++out.elders;
                    if (book) ++out.eldersWithBook;
                } else if (book) {
                    ++out.othersWithBook;
                }
            }
            return out;
        };
        jobs::gJobs.start(2);
        const Seen a = visit(start);
        const Seen b = visit(next);
        jobs::gJobs.stop();
        std::snprintf(m, sizeof(m),
                      "стартовая: старост %u, с книгой %u, торговцев %u, прочих с книгой %u; "
                      "соседняя: старост %u, с книгой %u, прочих с книгой %u",
                      a.elders, a.eldersWithBook, a.traders, a.othersWithBook,
                      b.elders, b.eldersWithBook, b.othersWithBook);
        check(a.elders > 0 && a.eldersWithBook == a.elders && a.traders > 0 && a.othersWithBook == 0 &&
              b.elders > 0 && b.eldersWithBook == b.elders && b.othersWithBook == 0, m);

        // Прилавок старосты — одна книга: своего товара у него нет
        // (content/professions.toml), со склада деревни он не торгует.
        trade::TradeInventory elderShop;
        trade::setupCounter(elderShop, settlement::Profession::Elder, 1);
        check(elderShop.entries.empty(), "своего товара у старосты нет — на прилавке только книга");
    }
}

void testBookScreens() {
    group("книги на экране: разворот, полка в паузе, ремесло сеткой");
    const RussianForTest ru;
    char m[192];

    auto seenOn = [](UiRig& rig) {
        std::vector<std::string> seen;
        rig.sys.setTextSink(&seen);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        return seen;
    };
    auto hasText = [](const std::vector<std::string>& seen, const char* part) {
        for (const auto& s : seen) if (s.find(part) != std::string::npos) return true;
        return false;
    };

    // ---- 1. Разворот: страницы в поле, листание ----
    struct Sz { i32 w, h, dpi; bool pc; const char* name; };
    const Sz SIZES[] = { { 2400, 1080, 420, false, "телефон" }, { 1280, 720, 320, false, "мелкий" },
                         { 1920, 1080, 96, true, "монитор" } };
    for (const Sz& sz : SIZES) {
        UiRig rig(sz.w, sz.h, sz.dpi, sz.pc);
        rig.sys.openBook(books::BOOK_RECIPES);
        const auto seen = seenOn(rig);
        const ui::BookLayout L = rig.sys.bookLayout();
        const u32 pages = rig.sys.bookPageCount(), spreads = rig.sys.bookSpreadCount();
        std::snprintf(m, sizeof(m), "%s: книга открыта, страниц %u, разворотов %u, двух страниц %d",
                      sz.name, pages, spreads, (int)L.twoPages);
        // Первый разворот — оглавление: шапка «Содержание», а не первая
        // глава (её строка в оглавлении рисуется по словам).
        check(rig.sys.screen == ui::Screen::Book && pages >= 3 && spreads >= 2 &&
                  hasText(seen, "Книга рецептов") && hasText(seen, "Содержание"), m);
        const ui::Rect sheet = rig.sys.layout().menuSheet();
        check(L.cover.x >= sheet.x - 0.5f && L.cover.x + L.cover.w <= sheet.x + sheet.w + 0.5f &&
                  L.page[0].w >= rig.sys.layout().dp(200.f),
              "переплёт — в листе меню, страница не уже 200 dp");
        // Листание: вперёд и назад кнопками подвала.
        rig.tap([&] { return rig.sys.bookLayout().next; });
        const u32 after = rig.sys.bookSpread();
        rig.tap([&] { return rig.sys.bookLayout().prev; });
        check(after == 1 && rig.sys.bookSpread() == 0, "листается вперёд и назад");
        // Дальше последнего — не листается.
        for (u32 i = 0; i < spreads + 3; ++i) rig.sys.turnBookPage(1);
        check(rig.sys.bookSpread() == spreads - 1, "за последним разворотом — стоп");
    }

    // ---- 2. Полка: прочитанная книга открывается с неё ----
    {
        UiRig rig(2400, 1080, 420);
        check(rig.sys.bookshelfLayout(0u, 0u).books.size() == 1 &&
                  rig.sys.bookshelfLayout(0u, 0u).books[0].id == books::BOOK_GUIDE,
              "не прочитано ничего — на полке одна книга-гайд");
        rig.reg.get<books::Library>(rig.pl.entity())->add(books::BOOK_RECIPES);
        const u32 shelf = rig.reg.get<books::Library>(rig.pl.entity())->shelf;
        const ui::BookshelfLayout L = rig.sys.bookshelfLayout(shelf, 0u);
        check(L.books.size() == 2 && L.books[0].id == books::BOOK_GUIDE &&
                  L.books[1].id == books::BOOK_RECIPES && !L.planks.empty(),
              "прочитанная книга — на полке, после книги-гайда");
        rig.sys.enterGame();
        rig.sys.openScreen(ui::Screen::PauseMenu);
        rig.sys.openScreen(ui::Screen::Bookshelf);
        rig.tap([&] { return rig.sys.bookshelfLayout(shelf, 0u).books[1].r; });
        check(rig.sys.screen == ui::Screen::Book && rig.sys.openBookId() == books::BOOK_RECIPES,
              "плитка полки открывает книгу");
        rig.sys.onBackPressed();
        check(rig.sys.screen == ui::Screen::Bookshelf, "«назад» из книги — снова к полке");
    }

    // ---- 2а. Названия книг на полке — подписью, не мельче (аудит новых
    // экранов, Н2): ужатые до ширины плитки, они выходили в пиксель
    // шрифта. Переносом — в одну-две строки, в своей плитке. ----
    {
        struct Sz { i32 w, h, dpi; bool pc; const char* name; };
        const Sz SIZES[] = { { 2400, 1080, 420, false, "телефон" }, { 1280, 720, 320, false, "тесный" },
                             { 1366, 768, 160, true, "ноутбук" } };
        const config::Settings saved = config::settingsConst();
        const config::Language savedLang = config::L().language();
        u32 small = 0, outside = 0, titles = 0;
        for (int lang = 0; lang < 2; ++lang) {
            config::settings().language = lang ? config::Language::Russian : config::Language::English;
            config::L().setLanguage(config::settings().language);
            for (const Sz& sz : SIZES) {
                UiRig rig(sz.w, sz.h, sz.dpi, sz.pc);
                rig.reg.get<books::Library>(rig.pl.entity())->add(books::BOOK_RECIPES);
                const u32 shelf = rig.reg.get<books::Library>(rig.pl.entity())->shelf;
                rig.sys.enterGame();
                rig.sys.openScreen(ui::Screen::Bookshelf);
                rig.frame();
                std::vector<ui::UiContext::TextRun> runs;
                rig.sys.setTextRunSink(&runs);
                rig.frame();
                rig.sys.setTextRunSink(nullptr);
                const ui::BookshelfLayout L = rig.sys.bookshelfLayout(shelf, 0u);
                const f32 labelG = rig.sys.glyphPx(ui::theme::TEXT_LABEL);
                for (const auto& r : runs)
                    for (const auto& b : L.books) {
                        if (!b.r.contains(r.x + r.w * 0.5f, r.y + r.h * 0.5f)) continue;
                        ++titles;
                        small += r.g + 0.01f < labelG ? 1u : 0u;
                        outside += (r.x < b.r.x || r.x + r.w > b.r.x + b.r.w ||
                                    r.y + r.h > b.r.y + b.r.h) ? 1u : 0u;
                    }
            }
        }
        config::settings() = saved;
        config::L().setLanguage(savedLang);
        std::snprintf(m, sizeof(m), "строк названий на полке %u (два языка, три экрана): мельче подписи %u, "
                      "вне плитки %u", titles, small, outside);
        check(titles >= 12 && small == 0 && outside == 0, m);
    }

    // ---- 3. Чтение из сумки: на полку и сразу открыть ----
    {
        UiRig rig(2400, 1080, 420);
        rig.pl.inventory()->addItem(items::ITEM_RECIPE_BOOK, 1);
        const i32 slot = rig.pl.inventory()->findItem(items::ITEM_RECIPE_BOOK);
        player::ScreenAction a;
        a.kind = player::ScreenActionKind::UseItem;
        a.slot = (u32)slot;
        rig.sys.screen = ui::Screen::Inventory;
        rig.frame();
        // Тем путём, что в игре: такт исполняет действие, итог —
        // интерфейсу участника.
        const player::ScreenOutcome o = player::perform({ rig.reg, rig.wd }, rig.pl, a);
        rig.sys.showOutcome(rig.pl, o);
        rig.frame();
        check(rig.sys.screen == ui::Screen::Book && rig.pl.inventory()->countOf(items::ITEM_RECIPE_BOOK) == 0 &&
                  rig.reg.get<books::Library>(rig.pl.entity())->has(books::BOOK_RECIPES),
              "«Читать» в сумке: книга открылась, из сумки ушла на полку");
    }

    // ---- 4. Ремесло сеткой: только то, что можно сделать сейчас ----
    {
        UiRig rig(2400, 1080, 420);
        rig.sys.openCrafting(crafting::StationType::None);
        const auto empty = seenOn(rig);
        check(rig.sys.craftCellCount() == 0 && hasText(empty, "книге рецептов") &&
                  hasText(empty, "староста") && rig.sys.craftBookButton().w == 0.f,
              "ничего не сделать — подсказка: книга рецептов у старосты любой деревни");

        auto* inv = rig.pl.inventory();
        inv->addItem(items::ITEM_WOOD, 12);
        inv->addItem(items::ITEM_STICK, 8);
        inv->addItem(items::ITEM_FLINT, 6);
        // Лыко из листвы: без него кремнёвых не сделать, а без топора —
        // палок и досок; иначе сделать сейчас нечего вовсе.
        inv->addItem(items::ITEM_LEAVES, 4);
        rig.frame();
        crafting::CraftContext ctx{};
        ctx.inventory = inv;
        ctx.skillTree = rig.pl.skillTree();
        ctx.playerLevel = rig.pl.progression() ? rig.pl.progression()->level : 1;
        ctx.nearbyStation = crafting::StationType::None;
        ctx.craftTierBonus = rig.pl.derived().craftTierBonus;
        ctx.hand = rig.reg.get<combat::EquippedWeapon>(rig.pl.entity());
        std::vector<crafting::AvailableRecipe> all;
        crafting::gatherAvailable(ctx, all);
        u32 ok = 0, notNow = 0;
        for (const auto& a : all) (a.status == crafting::CraftStatus::Ok ? ok : notNow) += 1;
        std::snprintf(m, sizeof(m), "в сетке %u клеток: можно сейчас %u, нельзя %u",
                      rig.sys.craftCellCount(), ok, notNow);
        check(ok > 0 && notNow > 0 && rig.sys.craftCellCount() == ok, m);
        bool square = true, big = true;
        for (u32 i = 0; i < rig.sys.craftCellCount(); ++i) {
            const ui::Rect c = rig.sys.craftCell(i);
            square = square && std::fabs(c.w - c.h) < 0.5f;
            big = big && c.w >= rig.sys.layout().dp(ui::theme::TOUCH_MIN_DP) - 0.5f;
        }
        check(square && big, "клетки квадратные и не мельче цели касания");

        // Выбор — справа, и держится за рецептом.
        rig.tap([&] { return rig.sys.craftCell(0); });
        const auto chosen = seenOn(rig);
        check(rig.sys.selectedRecipeIdx == 0 && hasText(chosen, "нужно") &&
                  hasText(chosen, "СОЗДАТЬ"),
              "выбранное — подробностями справа, с кнопкой «Создать»");

        // Книга на полке — кнопка открыть её прямо из ремесла.
        rig.reg.get<books::Library>(rig.pl.entity())->add(books::BOOK_RECIPES);
        rig.frame();
        check(rig.sys.craftBookButton().w > 0.f, "книга есть — её значок в заголовке ремесла");
        rig.tap([&] { return rig.sys.craftBookButton(); });
        check(rig.sys.screen == ui::Screen::Book && rig.sys.openBookId() == books::BOOK_RECIPES,
              "значок книги в ремесле открывает книгу рецептов");
    }
}

// ------------------------------------------------------------
// Записки путника — книга-гайд, она же справка (ROADMAP 3.3.5,
// решение автора 17 октября 2026): в сумке нового мира, с полки —
// кнопкой «Книги» в паузе; одна книга — один текст в одном месте.
// ------------------------------------------------------------
void testGuideBook() {
    group("книги: Записки путника — гайд нового мира, он же справка");

    // ---- 1. Книга из файла: предмет, главы, перевод ----
    const books::BookDef& def = books::bookRegistry().get(books::BOOK_GUIDE);
    check(def.item == items::ITEM_GUIDE_BOOK &&
              books::bookRegistry().byItem(items::ITEM_GUIDE_BOOK) == books::BOOK_GUIDE &&
              items::items().get(items::ITEM_GUIDE_BOOK).category == items::ItemCategory::Book &&
              def.generator == books::Generator::None,
          "Записки путника — книга из файла со своим предметом");
    bool full = def.chapters.size() >= 10;
    for (const books::Chapter& c : def.chapters) full = full && !c.title.empty() && !c.blocks.empty();
    check(full, "глав не меньше десяти, у каждой — заголовок и текст");
    {
        RussianForTest ru;
        const books::Book b = books::compose(books::BOOK_GUIDE);
        // Латиница — только в разметке значков и в подписях клавиш и
        // кнопок геймпада, какими их пишет экран «Клавиши и кнопки»
        // («M», «Tab», «R3»): всё прочее, что читает игрок, переведено.
        std::vector<std::string> keyNames;
        for (u16 k = 1; k < (u16)platform::KeyCode::Count; ++k)
            keyNames.push_back(ui::keyLabel((platform::KeyCode)k));
        for (u8 k = (u8)platform::Key::PadA; k <= (u8)platform::Key::PadThumbR; ++k)
            keyNames.emplace_back(ui::padLabel((platform::Key)k));
        auto isAscii = [](char ch) {
            return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9');
        };
        auto latin = [&](const std::string& s) {
            for (const books::Run& r : books::parseRuns(s)) {
                if (r.icon) continue;
                const std::string& t = r.text;
                for (usize i = 0; i < t.size();) {
                    if (!isAscii(t[i])) { ++i; continue; }
                    usize j = i;
                    bool letter = false;
                    while (j < t.size() && isAscii(t[j])) letter |= !(t[j] >= '0' && t[j] <= '9'), ++j;
                    const std::string word = t.substr(i, j - i);
                    if (letter && std::find(keyNames.begin(), keyNames.end(), word) == keyNames.end())
                        return true;
                    i = j;
                }
            }
            return false;
        };
        std::string left;
        if (latin(b.title)) left = b.title;
        usize icons = 0;
        for (const books::Chapter& c : b.chapters) {
            if (latin(c.title) && left.empty()) left = c.title;
            for (const books::Block& k : c.blocks) {
                if (latin(k.text) && left.empty()) left = k.text;
                for (const books::Run& r : books::parseRuns(k.text)) icons += r.icon ? 1u : 0u;
            }
        }
        char m[200];
        std::snprintf(m, sizeof(m), "по-русски — без английских слов%s%.80s",
                      left.empty() ? "" : "; осталось: ", left.c_str());
        check(left.empty(), m);
        check(icons >= 20, "значки предметов стоят прямо в тексте");
    }
    {
        // Финишер — чем бить на каждом устройстве (поручение автора 19
        // октября 2026): на компьютере его иначе не найти. «Справки» в
        // паузе нет — книга на полке.
        const books::Book b = books::compose(books::BOOK_GUIDE);
        bool mouse = false, pad = false, shelf = false, help = false;
        for (const books::Chapter& c : b.chapters)
            for (const books::Block& k : c.blocks) {
                mouse |= k.text.find("middle mouse button") != std::string::npos;
                pad   |= k.text.find("R3") != std::string::npos;
                shelf |= k.text.find("Books button") != std::string::npos;
                help  |= k.text.find("Help button") != std::string::npos;
            }
        check(mouse && pad, "книга говорит, чем бить финишер мышью и геймпадом");
        check(shelf && !help, "книга зовёт к полке «Книги», а не к убранной «Справке»");
    }

    // ---- 2. В сумке нового участника — один раз ----
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        books::giveGuide(reg, pl.entity());
        books::giveGuide(reg, pl.entity());
        items::Inventory* inv = pl.inventory();
        check(inv->countOf(items::ITEM_GUIDE_BOOK) == 1, "новый участник — Записки путника в сумке, одни");
        // Прочитал — книга ушла из сумки на полку (как книга рецептов), и
        // вторая уже не кладётся.
        i32 slot = -1;
        for (u32 i = 0; i < items::INV_MAIN_SLOTS + items::INV_HOTBAR_SLOTS && slot < 0; ++i)
            if (inv->at(i).itemId == items::ITEM_GUIDE_BOOK) slot = (i32)i;
        const items::UseResult r = slot >= 0 ? items::useItemFromSlot(reg, pl.entity(), (u32)slot)
                                             : items::UseResult::Failed;
        books::giveGuide(reg, pl.entity());
        const auto* lib = reg.get<books::Library>(pl.entity());
        check(r == items::UseResult::Read && inv->countOf(items::ITEM_GUIDE_BOOK) == 0 &&
                  lib && lib->has(books::BOOK_GUIDE),
              "прочитал — на полке, из сумки ушла, и второй не кладётся");
    }
    // Выдаёт создание участника — и при первом запуске, и в новом мире
    // (makeWorld): в мире первого запуска книги иначе не было бы
    // (находка проверяющего PR #195). Загрузка заменяет сумку и полку
    // целиком — у сохранённого мира они свои. Участника заводит сеанс
    // (WorldSession::enter) — одной дорогой для игры и проверок.
    {
        const std::string src = readSource("app/src/main/cpp/src/main.cpp");
        u32 enters = 0;
        for (usize at = src.find("session_->enter(*player);"); at != std::string::npos;
             at = src.find("session_->enter(*player);", at + 1))
            ++enters;
        const std::string ws = readSource("app/src/main/cpp/src/game/world_session.cpp");
        const usize at = ws.find("void WorldSession::enter(player::Player& who, u32 participant) {");
        const usize end = at == std::string::npos ? std::string::npos : ws.find("\n}\n", at);
        const std::string body = at == std::string::npos || end == std::string::npos
                                     ? std::string() : ws.substr(at, end - at);
        const usize init = body.find("who.init(registry, playerSpawn, participant);");
        const usize give = body.find("books::giveGuide(registry, who.entity());");
        char m[160];
        std::snprintf(m, sizeof(m), "Записки кладёт каждое создание участника (созданий в игре — %u)", enters);
        check(enters >= 2 && src.find("player->init(") == std::string::npos &&
                  init != std::string::npos && give != std::string::npos && init < give, m);
    }

    // ---- 3. «Книги» в паузе: полка, и Записки из сумки — на неё ----
    // Справки отдельной кнопкой нет (поручение автора 19 октября 2026,
    // ROADMAP 3.3.9): она повторяла книгу-гайд на полке.
    {
        UiRig rig(2400, 1080, 420);
        rig.pl.inventory()->addItem(items::ITEM_GUIDE_BOOK, 1);
        const auto& items = ui::menuEntries();
        usize booksIdx = items.size();
        for (usize k = 0; k < items.size(); ++k) {
            if (items[k].target == ui::Screen::Bookshelf) booksIdx = k;
            check(items[k].target != ui::Screen::Book, "в паузе нет кнопки, открывающей книгу сразу");
        }
        check(booksIdx < items.size() && items[booksIdx].label == config::StrKey::Menu_Books &&
                  items[booksIdx].group == ui::MenuGroup::Library,
              "в паузе — «Книги» в группе «Библиотека»");
        {
            // По-английски, без учёта регистра: «ИГРА» и «Игра» — одно имя.
            const config::Language was = config::settingsConst().language;
            auto low = [](std::string t) {
                for (char& c : t) c = (char)std::tolower((unsigned char)c);
                return t;
            };
            // Группа не повторяет свою единственную кнопку и не зовётся
            // как вкладка настроек — ни на одном языке (проверяющий
            // PR #197: по-английски группа и кнопка были «HELP»).
            bool distinct = true;
            for (config::Language lang : { config::Language::English, config::Language::Russian }) {
                config::L().setLanguage(lang);
                const std::string g = low(config::T(config::StrKey::Menu_GroupLibrary));
                distinct = distinct && g != low(config::T(config::StrKey::Menu_Books)) &&
                           g != low(config::T(config::StrKey::Settings_Game));
            }
            check(distinct, "группа «Библиотека», кнопка «Книги» и вкладка «Игра» называются по-разному");
            config::L().setLanguage(was);
        }
        if (booksIdx < items.size()) {
            rig.sys.enterGame();
            rig.sys.openScreen(ui::Screen::PauseMenu);
            rig.frame();
            rig.tap([&] { return rig.sys.pauseLayout().entries[booksIdx]; });
            check(rig.sys.screen == ui::Screen::Bookshelf, "«Книги» открывают полку, а не книгу");
            // Записки в сумке: на полке — первыми, с пометкой «не прочитана».
            const u32 bag = 1u << books::BOOK_GUIDE;
            const ui::BookshelfLayout L = rig.sys.bookshelfLayout(0u, bag);
            check(L.books.size() == 1 && L.books[0].id == books::BOOK_GUIDE,
                  "Записки из сумки — на полке");
            rig.tap([&] { return rig.sys.bookshelfLayout(0u, bag).books[0].r; });
            check(rig.sys.screen == ui::Screen::Book && rig.sys.openBookId() == books::BOOK_GUIDE,
                  "с полки Записки открываются");
            check(rig.pl.inventory()->countOf(items::ITEM_GUIDE_BOOK) == 0 &&
                      rig.reg.get<books::Library>(rig.pl.entity())->has(books::BOOK_GUIDE),
                  "и перекладываются из сумки в библиотеку");
            rig.sys.onBackPressed();
            check(rig.sys.screen == ui::Screen::Bookshelf, "«назад» — снова к полке");
            rig.sys.onBackPressed();
            check(rig.sys.screen == ui::Screen::PauseMenu, "ещё «назад» — в паузу");

            // Ни в сумке, ни в библиотеке — Записки всё равно на полке:
            // справка доступна всегда.
            UiRig bare(2400, 1080, 420);
            bare.sys.enterGame();
            bare.sys.openScreen(ui::Screen::PauseMenu);
            bare.sys.openScreen(ui::Screen::Bookshelf);
            bare.tap([&] { return bare.sys.bookshelfLayout(0u, 0u).books[0].r; });
            check(bare.sys.screen == ui::Screen::Book && bare.sys.openBookId() == books::BOOK_GUIDE,
                  "Записок нет нигде — с полки они открываются всё равно");
        }
    }

    // ---- 4. Пауза и полка влезают (находка проверяющего) ----
    // 960×540 dp — самый тесный холст.
    {
        UiRig rig(1920, 1080, 320);
        rig.sys.enterGame();
        rig.sys.openScreen(ui::Screen::PauseMenu);
        rig.frame();
        const ui::PauseLayout L = rig.sys.pauseLayout();
        char m[200];
        std::snprintf(m, sizeof(m), "960x540 dp: пауза влезает (%.0f из %.0f px)",
                      (double)L.contentH, (double)L.area.h);
        check(L.columns && L.contentH <= L.area.h + 0.5f && L.block.w > 0.f, m);
        const u32 all = books::LIBRARY_ALL;
        const ui::BookshelfLayout S = rig.sys.bookshelfLayout(all, 0u);
        const ui::Rect area = rig.sys.layout().menuArea();
        bool inside = S.panel.y + S.panel.h <= area.y + area.h + 0.5f &&
                      S.panel.x >= area.x - 0.5f && S.panel.x + S.panel.w <= area.x + area.w + 0.5f;
        for (const auto& b : S.books)
            inside = inside && b.r.x >= S.panel.x && b.r.x + b.r.w <= S.panel.x + S.panel.w + 0.5f;
        check(inside, "960x540 dp: полка со всеми книгами влезает");
    }
}

// ------------------------------------------------------------
// Привязанное не бросается — и кнопки «Выбросить» у него нет
// (проверяющий PR #195): прежде после подтверждения звучал бросок, а
// вещь оставалась в сумке.
// ------------------------------------------------------------
void testBoundItemsHaveNoDrop() {
    group("сумка: у привязанного нет «Выбросить»");
    const config::Language wasLanguage = config::settingsConst().language;
    config::L().setLanguage(config::Language::Russian);
    UiRig rig(2400, 1080, 420);
    auto* inv = rig.pl.inventory();
    check(inv != nullptr, "сумка есть");
    if (!inv) return;
    rig.sys.openScreen(ui::Screen::Inventory);
    auto cardSays = [&](u16 item) {
        inv->at(0) = items::ItemStack{};
        inv->at(0).itemId = item;
        inv->at(0).count = 1;
        rig.sys.selectedInvSlot = 0;
        std::vector<std::string> sink;
        rig.sys.setTextSink(&sink);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        inv->at(0) = items::ItemStack{};
        rig.sys.selectedInvSlot = -1;
        return onScreen(sink, config::T(config::StrKey::Inv_Drop));
    };
    check(items::items().get(items::ITEM_GUIDE_BOOK).bound, "Записки привязаны");
    check(!cardSays(items::ITEM_GUIDE_BOOK), "у привязанной книги в карточке нет «Выбросить»");
    check(cardSays(items::ITEM_IRON_INGOT), "у слитка железа — есть");
    config::L().setLanguage(wasLanguage);
}

// ------------------------------------------------------------
// Оглавление (решение автора 18 октября 2026): у книги с главами
// первый разворот — список глав, касание строки открывает главу. Где
// строки высотой в палец все не помещаются (телефон), список
// продолжается на следующем развороте.
// ------------------------------------------------------------
void testBookContents() {
    group("книги: оглавление на первом развороте");
    const RussianForTest ru;
    char m[192];
    struct Sz { i32 w, h, dpi; bool pc; const char* name; };
    const Sz SIZES[] = { { 2400, 1080, 420, false, "телефон" }, { 1280, 720, 320, false, "мелкий" },
                         { 1920, 1080, 96, true, "монитор" } };
    const books::BookId BOOKS[] = { books::BOOK_GUIDE, books::BOOK_RECIPES };
    for (const Sz& sz : SIZES) {
        for (const books::BookId id : BOOKS) {
            UiRig rig(sz.w, sz.h, sz.dpi, sz.pc);
            rig.sys.openBook(id);
            std::vector<std::string> seen;
            rig.sys.setTextSink(&seen);
            rig.frame();
            rig.sys.setTextSink(nullptr);
            const books::Book book = books::compose(id);
            const u32 n = (u32)book.chapters.size();
            const ui::BookLayout L = rig.sys.bookLayout();
            const u32 per = L.twoPages ? 2u : 1u;
            const f32 minTouch = rig.sys.layout().dp(ui::theme::TOUCH_MIN_DP);
            const u32 tocSpreads = (rig.sys.bookChapterPage(0) + per - 1u) / per;
            check(n >= 2 && hasTextOn(seen, "Содержание") && rig.sys.bookChapterPage(0) >= 1,
                  "у книги с главами впереди — «Содержание»");

            // Каждая глава — одной строкой оглавления, не ниже пальца,
            // в поле страницы и не налезая на соседнюю; первый разворот
            // — уже список.
            std::vector<u32> times(n, 0u);
            u32 onFirst = 0;
            bool tall = true, inside = true, apart = true;
            for (u32 s = 0; s < tocSpreads; ++s) {
                rig.sys.turnBookPage((i32)s - (i32)rig.sys.bookSpread());
                rig.frame();
                for (u32 i = 0; i < n; ++i) {
                    const ui::Rect r = rig.sys.bookContentsEntry(i);
                    if (r.w <= 0.f) continue;
                    ++times[i];
                    if (s == 0) ++onFirst;
                    tall = tall && r.h >= minTouch - 0.5f;
                    bool onPage = false;
                    for (u32 k = 0; k < per; ++k) {
                        const ui::Rect& p = L.page[k];
                        onPage = onPage || (r.x >= p.x - 0.5f && r.x + r.w <= p.x + p.w + 0.5f &&
                                            r.y >= p.y - 0.5f && r.y + r.h <= L.prev.y + 0.5f);
                    }
                    inside = inside && onPage;
                    for (u32 j = 0; j < i; ++j)
                        apart = apart && !rectsOverlap(r, rig.sys.bookContentsEntry(j));
                }
            }
            bool once = true;
            for (u32 t : times) once = once && t == 1u;
            std::snprintf(m, sizeof(m), "%s, %s: глав %u, на первом развороте %u, разворотов оглавления %u",
                          sz.name, book.title.c_str(), n, onFirst, tocSpreads);
            check(once && onFirst >= 1 && tocSpreads <= 2, m);
            check(tall && inside && apart,
                  "строка оглавления — не ниже пальца, в поле страницы, не на соседней");

            // Касание последней главы — её разворот, её заголовок.
            const u32 last = n - 1u;
            const std::string title = book.chapters[last].title;
            rig.tap([&] { return rig.sys.bookContentsEntry(last); });
            seen.clear();
            rig.sys.setTextSink(&seen);
            rig.frame();
            rig.sys.setTextSink(nullptr);
            std::snprintf(m, sizeof(m), "%s, %s: касание «%s» открывает разворот %u",
                          sz.name, book.title.c_str(), title.c_str(), rig.sys.bookChapterPage(last) / per);
            check(rig.sys.bookSpread() == rig.sys.bookChapterPage(last) / per &&
                      hasTextOn(seen, title.c_str()) && rig.sys.bookContentsEntry(last).w <= 0.f, m);
        }
    }
}
