/**
 * @file profession.cpp
 * @brief Поселение: профессии жителей, описания — из content/professions.toml.
 */
#include "profession.h"
#include "../config/localization.h"
#include "../data/toml.h"
#include "../items/item_def.h"
#include "../core/log.h"
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace settlement {

namespace {

/// Ключи профессий в файле контента. Порядок — как в Profession.
constexpr const char* KEYS[(u32)Profession::Count] = {
    "elder", "trader", "smith", "healer", "guard",
    "farmer", "woodcutter", "miner", "hunter",
    "innkeeper", "master",
};
static_assert(sizeof(KEYS) / sizeof(KEYS[0]) == (u32)Profession::Count,
              "у каждой профессии — свой ключ");
static_assert((u32)SiteKind::Count == 5, "имена мест в load() — по SiteKind");


/// Список ключей предметов: только существующие, каждый один раз.
std::vector<u16> itemList(data::Table& t, const char* key, data::Errors& err) {
    std::vector<u16> out;
    for (const std::string& item : t.strings(key, err)) {
        const u16 id = items::itemByKey(item);
        if (id == items::ITEM_NONE) {
            t.fail(err, key, "«" + item + "» — такого предмета нет");
            continue;
        }
        if (std::find(out.begin(), out.end(), id) != out.end()) {
            t.fail(err, key, "«" + item + "» в списке уже есть");
            continue;
        }
        out.push_back(id);
    }
    return out;
}

} // namespace

std::vector<Stock> stockList(data::Table& t, const char* key, data::Errors& err) {
    std::vector<Stock> out;
    for (data::Table& e : t.tables(key, err)) {
        Stock s;
        const std::string item = e.string("item", err);
        s.itemId = items::itemByKey(item);
        if (s.itemId == items::ITEM_NONE)
            e.fail(err, "item", "«" + item + "» — такого предмета нет");
        const i64 n = e.integer("count", err);
        if (n < 1) e.fail(err, "count", "хотя бы одна штука");
        s.count = (u32)std::max<i64>(0, n);
        e.finish(err);
        for (const Stock& o : out)
            if (o.itemId == s.itemId && s.itemId != items::ITEM_NONE)
                e.fail(err, "item", "«" + item + "» в списке уже есть");
        if (s.itemId != items::ITEM_NONE && s.count > 0) out.push_back(s);
    }
    return out;
}

const char* professionKey(Profession p) {
    return (u32)p < (u32)Profession::Count ? KEYS[(u32)p] : "";
}

ProfessionRegistry& ProfessionRegistry::mutableInstance() {
    static ProfessionRegistry r;
    return r;
}

const ProfessionRegistry& ProfessionRegistry::instance() { return mutableInstance(); }

const ProfessionDef& ProfessionRegistry::get(Profession p) const {
    return defs_[(u32)p < (u32)Profession::Count ? (u32)p : 0u];
}

const char* ProfessionRegistry::name(Profession p) const {
    return config::tr(get(p).name);
}

bool ProfessionRegistry::load(const platform::Assets& assets, data::Errors& err) {
    const usize before = err.count();
    data::Document doc;
    if (!doc.load(assets, "content/professions.toml", err)) return false;
    data::Table root = doc.root();

    ProfessionRegistry& r = mutableInstance();
    bool described[(u32)Profession::Count] = {};
    for (const std::string& k : root.keys()) {
        u32 id = (u32)Profession::Count;
        for (u32 i = 0; i < (u32)Profession::Count; ++i)
            if (k == KEYS[i]) { id = i; break; }
        data::Table t = root.table(k, err);
        if (id == (u32)Profession::Count) {
            root.fail(err, k, "такой профессии нет в settlement::Profession");
            continue;
        }
        if (!t.valid()) continue;

        ProfessionDef d;
        r.names_[id] = t.string("name", err);
        if (!t.has("reserve")) t.fail(err, "reserve", "обязательное поле не задано");
        d.reserve = stockList(t, "reserve", err);
        d.personal = stockList(t, "personal", err);
        d.site = (SiteKind)t.choice("site", { "none", "field", "forest", "mine", "hunt" },
                                    (u32)SiteKind::None, err);
        d.inputs  = stockList(t, "inputs", err);
        d.outputs = stockList(t, "outputs", err);
        if (d.outputs.empty() && (d.site != SiteKind::None || !d.inputs.empty()))
            t.fail(err, "outputs", "есть место или входы — должно быть и что приносит");
        for (data::Table& e : t.tables("also", err)) {
            ProfessionDef::Work w;
            w.inputs  = stockList(e, "inputs", err);
            w.outputs = stockList(e, "outputs", err);
            if (w.outputs.empty()) e.fail(err, "outputs", "запасная работа — что приносит");
            e.finish(err);
            if (!w.outputs.empty()) d.also.push_back(std::move(w));
        }
        if (!d.also.empty() && d.outputs.empty())
            t.fail(err, "also", "запасные работы — у профессии с основной (outputs)");
        d.deals = itemList(t, "deals", err);
        d.buys  = itemList(t, "buys", err);
        d.uses  = itemList(t, "uses", err);
        d.eveningShift = t.boolean("evening_shift", false, err);
        for (data::Table& e : t.tables("wares", err)) {
            ProfessionDef::Ware w;
            const std::string item = e.string("item", err);
            w.itemId = items::itemByKey(item);
            if (w.itemId == items::ITEM_NONE)
                e.fail(err, "item", "«" + item + "» — такого предмета нет");
            const i64 n = e.integer("count", err);
            const i64 wt = e.integer("weight", err);
            if (n < 1) e.fail(err, "count", "хотя бы одна штука");
            if (wt < 1) e.fail(err, "weight", "вес — хотя бы единица");
            w.count  = (u32)std::max<i64>(0, n);
            w.weight = (u32)std::max<i64>(0, wt);
            e.finish(err);
            if (w.itemId != items::ITEM_NONE && w.count > 0 && w.weight > 0) d.wares.push_back(w);
        }
        t.finish(err);
        r.defs_[id] = std::move(d);
        // Строка живёт в реестре: массив не переезжает, указатель верен.
        r.defs_[id].name = r.names_[id].c_str();
        described[id] = true;
    }
    for (u32 i = 0; i < (u32)Profession::Count; ++i)
        if (!described[i])
            err.add(doc.name() + ": профессия [" + KEYS[i] + "] не описана");

    const bool ok = err.count() == before;
    LOGI("ProfessionRegistry: из %s — %u профессий%s", doc.name().c_str(),
         (unsigned)Profession::Count, ok ? "" : ", с ошибками");
    return ok;
}

u32 feeds(Profession p) {
    i32 n = 0;
    for (const Stock& o : professions().get(p).outputs)
        if (items::items().isFood(o.itemId)) n += (i32)o.count;
    for (const Stock& in : professions().get(p).inputs)
        if (items::items().isFood(in.itemId)) n -= (i32)in.count;
    return n > 0 ? (u32)n : 0u;
}

} // namespace settlement
