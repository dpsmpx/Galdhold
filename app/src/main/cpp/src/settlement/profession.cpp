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

namespace settlement {

namespace {

/// Ключи профессий в файле контента. Порядок — как в Profession.
constexpr const char* KEYS[(u32)Profession::Count] = {
    "elder", "trader", "smith", "healer", "guard",
    "farmer", "woodcutter", "miner", "hunter",
};
static_assert(sizeof(KEYS) / sizeof(KEYS[0]) == (u32)Profession::Count,
              "у каждой профессии — свой ключ");

} // namespace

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
        for (data::Table& e : t.tables("reserve", err)) {
            Stock s;
            const std::string item = e.string("item", err);
            s.itemId = items::itemByKey(item);
            if (s.itemId == items::ITEM_NONE)
                e.fail(err, "item", "«" + item + "» — такого предмета нет");
            const i64 n = e.integer("count", err);
            if (n < 1) e.fail(err, "count", "хотя бы одна штука");
            s.count = (u32)std::max<i64>(0, n);
            e.finish(err);
            if (s.itemId != items::ITEM_NONE && s.count > 0) d.reserve.push_back(s);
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

} // namespace settlement
