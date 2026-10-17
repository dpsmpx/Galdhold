/**
 * @file book.cpp
 * @brief Книги: разметка значков, книги из content/books.toml, книга рецептов.
 */
#include "book.h"
#include "../config/localization.h"
#include "../core/log.h"
#include "../crafting/recipe.h"
#include "../data/toml.h"
#include "../ecs/registry.h"
#include "../items/inventory.h"
#include "../items/item_def.h"
#include "../items/tools.h"
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace books {

namespace {

/// Ключи разделов content/books.toml по книгам кода.
struct BookKey { BookId id; const char* key; };
constexpr BookKey KEYS[] = {
    { BOOK_RECIPES, "recipes" },
    { BOOK_GUIDE,   "guide" },
};

constexpr std::string_view ICON_OPEN = "[item:";

/// Разметка без ошибок: каждый «[item:ключ]» называет предмет.
void checkMarkup(const std::string& text, data::Table& t, std::string_view field,
                 data::Errors& err) {
    usize at = 0;
    while ((at = text.find(ICON_OPEN, at)) != std::string::npos) {
        const usize end = text.find(']', at);
        if (end == std::string::npos) {
            t.fail(err, field, "«[item:» без закрывающей скобки");
            return;
        }
        const std::string key = text.substr(at + ICON_OPEN.size(), end - at - ICON_OPEN.size());
        if (items::itemByKey(key) == items::ITEM_NONE)
            t.fail(err, field, "значок «" + key + "» — такого предмета нет");
        at = end + 1;
    }
}

/// Глава из файла: заголовок, абзацы и записи.
Chapter readChapter(data::Table& t, data::Errors& err) {
    Chapter ch;
    ch.title = t.string("title", err);
    for (std::string& p : t.strings("text", err)) {
        checkMarkup(p, t, "text", err);
        ch.blocks.push_back({ BlockKind::Text, std::move(p), 0, {} });
    }
    for (data::Table& e : t.tables("entry", err)) {
        Block b;
        b.kind = BlockKind::Entry;
        const std::string icon = e.string("icon", err);
        b.icon = items::itemByKey(icon);
        if (b.icon == items::ITEM_NONE) e.fail(err, "icon", "«" + icon + "» — такого предмета нет");
        b.text   = e.string("title", err);
        b.detail = e.string("detail", "", err);
        checkMarkup(b.text, e, "title", err);
        checkMarkup(b.detail, e, "detail", err);
        e.finish(err);
        ch.blocks.push_back(std::move(b));
    }
    t.finish(err);
    return ch;
}

/// Название предмета со значком впереди — для собранных кодом глав.
std::string iconName(u16 itemId) {
    std::string s = std::string(ICON_OPEN) + items::itemKey(itemId) + "] ";
    s += items::items().name(itemId);
    return s;
}

/// Главы книги рецептов: по станкам, в порядке файла рецептов. Что
/// получится, из чего, где, с какого уровня и чем работают — то же,
/// что окно ремесла показывает о выбранном рецепте.
void appendRecipes(Book& b) {
    using crafting::StationType;
    const StationType order[] = { StationType::None, StationType::Workbench,
                                  StationType::Anvil, StationType::Alchemy };
    for (const StationType st : order) {
        Chapter ch;
        ch.title = st == StationType::None
                 ? config::L().get(config::StrKey::Craft_ByHand)
                 : crafting::stationName(st);
        for (const crafting::Recipe& r : crafting::recipes().all()) {
            if (r.station != st || r.output.itemId == items::ITEM_NONE) continue;
            Block e;
            e.kind = BlockKind::Entry;
            e.icon = r.output.itemId;
            e.text = items::items().name(r.output.itemId);
            if (r.output.count > 1) e.text += " x" + std::to_string(r.output.count);

            std::string from;
            for (const crafting::RecipeIngredient& in : r.inputs) {
                if (!from.empty()) from += ", ";
                // «палка x2», как в окне ремесла: «2 палка» не согласуется.
                from += iconName(in.itemId);
                if (in.count > 1) from += " x" + std::to_string(in.count);
            }
            char line[192];
            std::snprintf(line, sizeof(line), config::tr("Made from: %s"), from.c_str());
            e.detail = line;
            if (r.requiredLevel > 1) {
                std::snprintf(line, sizeof(line), config::tr("Level %u"),
                              (unsigned)r.requiredLevel);
                e.detail += std::string(". ") + line;
            }
            if (r.tool != world::Tool::None) {
                const u16 tool = items::simplestTool(r.tool, r.toolTier);
                std::snprintf(line, sizeof(line), config::tr("Tool: %s or better"),
                              iconName(tool).c_str());
                e.detail += std::string(". ") + line;
            }
            if (r.requiresCraftMaster)
                e.detail += std::string(". ") + config::tr("Requires Craft Master");
            ch.blocks.push_back(std::move(e));
        }
        if (!ch.blocks.empty()) b.chapters.push_back(std::move(ch));
    }
}

} // namespace

std::vector<Run> parseRuns(const std::string& text) {
    std::vector<Run> out;
    usize at = 0;
    while (at < text.size()) {
        const usize open = text.find(ICON_OPEN, at);
        const usize end = open == std::string::npos ? open : text.find(']', open);
        u16 icon = items::ITEM_NONE;
        if (end != std::string::npos)
            icon = items::itemByKey(std::string_view(text).substr(
                open + ICON_OPEN.size(), end - open - ICON_OPEN.size()));
        if (icon == items::ITEM_NONE) {
            // Нет разметки дальше или ключ незнаком — текстом до конца
            // или до следующей скобки.
            const usize stop = open == std::string::npos ? text.size()
                             : end == std::string::npos ? text.size() : end + 1;
            if (!out.empty() && out.back().icon == 0) out.back().text += text.substr(at, stop - at);
            else out.push_back({ text.substr(at, stop - at), 0 });
            at = stop;
            continue;
        }
        if (open > at) {
            if (!out.empty() && out.back().icon == 0) out.back().text += text.substr(at, open - at);
            else out.push_back({ text.substr(at, open - at), 0 });
        }
        out.push_back({ std::string(), icon });
        at = end + 1;
    }
    return out;
}

BookRegistry& BookRegistry::mutableInstance() {
    static BookRegistry r;
    return r;
}

const BookRegistry& BookRegistry::instance() { return mutableInstance(); }

const BookDef& BookRegistry::get(BookId id) const {
    return defs_[id < BOOK_COUNT ? id : BOOK_NONE];
}

BookId BookRegistry::byItem(u16 itemId) const {
    if (itemId == items::ITEM_NONE) return BOOK_NONE;
    for (u8 i = 1; i < BOOK_COUNT; ++i)
        if (defs_[i].item == itemId) return (BookId)i;
    return BOOK_NONE;
}

bool BookRegistry::load(const platform::Assets& assets, data::Errors& err) {
    const usize before = err.count();
    BookRegistry& r = mutableInstance();
    for (BookDef& d : r.defs_) d = BookDef{};

    data::Document doc;
    if (!doc.load(assets, "content/books.toml", err)) return false;
    data::Table root = doc.root();
    for (const std::string& key : root.keys()) {
        BookId id = BOOK_NONE;
        for (const BookKey& k : KEYS)
            if (key == k.key) id = k.id;
        data::Table t = root.table(key, err);
        if (id == BOOK_NONE) {
            t.fail(err, "", "книги «" + key + "» код не знает (books::BookId)");
            continue;
        }
        BookDef& d = r.defs_[id];
        d.key   = key;
        d.title = t.string("title", err);
        const std::string item = t.string("item", err);
        d.item = items::itemByKey(item);
        if (d.item == items::ITEM_NONE)
            t.fail(err, "item", "«" + item + "» — такого предмета нет");
        else if (items::items().get(d.item).category != items::ItemCategory::Book)
            t.fail(err, "item", "«" + item + "» — не книга (kind = \"book\")");
        d.generator = (Generator)t.choice("generator", { "none", "recipes" },
                                          (u32)Generator::None, err);
        for (data::Table& c : t.tables("chapter", err)) d.chapters.push_back(readChapter(c, err));
        t.finish(err);
    }
    root.finish(err);

    for (const BookKey& k : KEYS)
        if (r.defs_[k.id].key.empty())
            err.add(doc.name() + ": нет книги «" + k.key + "»");
    // Предмет-книга без книги открывал бы пустоту.
    for (u16 id = 1; id < items::ITEM_MAX_DEFS; ++id) {
        const items::ItemDef& d = items::items().get(id);
        if (d.name && d.category == items::ItemCategory::Book && r.byItem(id) == BOOK_NONE)
            err.add(doc.name() + ": у предмета «" + items::itemKey(id) + "» нет книги");
    }

    const bool ok = err.count() == before;
    LOGI("Книги: из %s — %u", doc.name().c_str(), (unsigned)(BOOK_COUNT - 1));
    return ok;
}

Book compose(BookId id) {
    Book b;
    b.id = id;
    const BookDef& d = bookRegistry().get(id);
    if (d.key.empty()) return b;
    b.title = config::tr(d.title.c_str());
    for (const Chapter& src : d.chapters) {
        Chapter ch;
        ch.title = config::tr(src.title.c_str());
        for (const Block& blk : src.blocks) {
            Block t = blk;
            t.text = config::tr(blk.text.c_str());
            if (!blk.detail.empty()) t.detail = config::tr(blk.detail.c_str());
            ch.blocks.push_back(std::move(t));
        }
        b.chapters.push_back(std::move(ch));
    }
    if (d.generator == Generator::Recipes) appendRecipes(b);
    return b;
}

bool owns(ecs::Registry& reg, ecs::Entity who, BookId b) {
    if (const Library* lib = reg.get<Library>(who); lib && lib->has(b)) return true;
    const u16 item = bookRegistry().get(b).item;
    const items::Inventory* inv = reg.get<items::Inventory>(who);
    return item != items::ITEM_NONE && inv && inv->countOf(item) > 0;
}

void shelve(ecs::Registry& reg, ecs::Entity who, BookId b) {
    if (b == BOOK_NONE || b >= BOOK_COUNT) return;
    if (!reg.get<Library>(who)) reg.add(who, Library{});
    if (Library* lib = reg.get<Library>(who)) lib->add(b);
    const u16 item = bookRegistry().get(b).item;
    if (items::Inventory* inv = reg.get<items::Inventory>(who); inv && item != items::ITEM_NONE)
        inv->removeItem(item, (u16)inv->countOf(item));
}

void giveGuide(ecs::Registry& reg, ecs::Entity who) {
    const u16 item = bookRegistry().get(BOOK_GUIDE).item;
    items::Inventory* inv = reg.get<items::Inventory>(who);
    if (!inv || item == items::ITEM_NONE || owns(reg, who, BOOK_GUIDE)) return;
    inv->addItem(item, 1);
}

} // namespace books
