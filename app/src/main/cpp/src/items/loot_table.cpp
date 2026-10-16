/**
 * @file loot_table.cpp
 * @brief Предметы: таблицы добычи, описания — из content/loot.toml.
 */
#include "loot_table.h"
#include "item_def.h"
#include "../mobs/mob_def.h"
#include "../core/log.h"
#include "../data/toml.h"
#include "../sim/keyed_random.h"
#include <string>
#include <utility>
#include <vector>

namespace items {

void LootTable::roll(std::vector<ItemStack>& out, f32 chanceModifier, u64 key) const {
    // Три броска на запись: выпала ли, сколько, насколько ношена.
    // Номер броска — от номера записи, а не от счётчика выпавшего:
    // иначе добыча одной записи зависела бы от того, выпала ли
    // предыдущая.
    for (usize i = 0; i < entries.size(); ++i) {
        const auto& e = entries[i];
        if (e.itemId == 0) continue;
        f32 c = e.chance * chanceModifier;
        if (c > 1.f) c = 1.f;
        if (!sim::chanceOf(sim::subKey(key, i * 3), c)) continue;

        i32 n = sim::betweenOf(sim::subKey(key, i * 3 + 1), (i32)e.minCount, (i32)e.maxCount);
        if (n <= 0) continue;

        ItemStack s;
        s.itemId = e.itemId;
        s.count  = (u16)n;
        // Трофей — не с витрины: клинок с гоблина ношен, и чинить его
        // придётся. Новое оружие даёт наковальня, а не чужая рука.
        if (s.wears()) {
            const u16 maxD = s.def().maxDurability;
            s.wear = (u16)((f32)maxD * sim::rangeOf(sim::subKey(key, i * 3 + 2), 0.3f, 0.7f));
        }
        out.push_back(s);
    }
}

LootEntry readLootEntry(data::Table& e, std::string& item, data::Errors& err) {
    LootEntry le;
    item = e.string("item", err);
    // Поле есть, но пустое — ошибка здесь: вызывающие молчат о пустом
    // имени, чтобы не повторять сообщение о пропущенном поле, — и запись
    // с `item = ""` проходила молча (проверяющий #184).
    if (e.has("item") && item.empty()) e.fail(err, "item", "пустое имя предмета");
    // Сначала — как есть, без приведения: отрицательное в u16 стало бы
    // 65535 и прошло бы проверку.
    const i64 lo = e.integer("min", 1, err);
    const i64 hi = e.integer("max", lo, err);
    le.chance      = e.number("chance", 1.f, err);
    le.rarityBonus = e.number("rarity_bonus", 0.f, err);
    // Плохое число называется своим полем: min меньше одной штуки — на
    // min, max меньше min или больше предела стопки — на max.
    if (lo < 1)
        e.fail(err, "min", "хотя бы одна штука");
    else if (lo > 0xFFFF)
        e.fail(err, "min", "не больше 65535");   // без max ошибка звала бы max
    else if (hi < lo || hi > 0xFFFF)
        e.fail(err, "max", "от min до 65535");
    else
        le.minCount = (u16)lo, le.maxCount = (u16)hi;
    if (!(le.chance > 0.f && le.chance <= 1.f))
        e.fail(err, "chance", "вероятность — больше 0 и не больше 1");
    e.finish(err);
    return le;
}

LootRegistry& LootRegistry::mutableInstance() {
    static LootRegistry r;
    return r;
}

const LootRegistry& LootRegistry::instance() { return mutableInstance(); }

void LootRegistry::define(u16 mobId, LootTable table) {
    if (mobId >= 256) return;
    mutableInstance().tables_[mobId] = std::move(table);
}

bool LootRegistry::load(const platform::Assets& assets, data::Errors& err) {
    const usize before = err.count();
    data::Document doc;
    if (!doc.load(assets, "content/loot.toml", err)) return false;
    data::Table root = doc.root();

    LootRegistry& r = mutableInstance();
    for (LootTable& t : r.tables_) t.entries.clear();

    usize tables = 0;
    for (const std::string& k : root.keys()) {
        data::Table t = root.table(k, err);
        const u16 mob = mobs::mobByKey(k);
        if (mob == mobs::MOB_NONE) {
            root.fail(err, k, "такого вида нет в mobs::MobId");
            continue;
        }
        if (!t.valid()) continue;
        LootTable table;
        for (data::Table& e : t.tables("drops", err)) {
            std::string item;
            LootEntry le = readLootEntry(e, item, err);
            le.itemId    = itemByKey(item);
            if (le.itemId == ITEM_NONE && !item.empty())
                e.fail(err, "item", "«" + item + "» — такого предмета нет");
            table.entries.push_back(le);
        }
        t.finish(err);
        r.tables_[mob] = std::move(table);
        ++tables;
    }

    const bool ok = err.count() == before;
    LOGI("LootRegistry: из %s — %zu таблиц%s", doc.name().c_str(), tables,
         ok ? "" : ", с ошибками");
    return ok;
}

namespace {
LootTable g_treasures[(u32)TreasurePlace::Count];
} // namespace

const LootTable& treasureLoot(TreasurePlace place) {
    return g_treasures[(u32)place < (u32)TreasurePlace::Count ? (u32)place : 0];
}

bool loadTreasures(const platform::Assets& assets, data::Errors& err) {
    const usize before = err.count();
    data::Document doc;
    if (!doc.load(assets, "content/treasures.toml", err)) return false;
    data::Table root = doc.root();
    // Порядок — как у TreasurePlace: имя раздела — место.
    static const char* const PLACES[(u32)TreasurePlace::Count] = { "ruin", "slice_ruin", "cache" };
    for (u32 p = 0; p < (u32)TreasurePlace::Count; ++p) {
        g_treasures[p].entries.clear();
        data::Table t = root.table(PLACES[p], err);
        if (!t.valid()) continue;
        for (data::Table& e : t.tables("drops", err)) {
            std::string item;
            LootEntry le = readLootEntry(e, item, err);
            le.itemId    = itemByKey(item);
            if (le.itemId == ITEM_NONE && !item.empty())
                e.fail(err, "item", "«" + item + "» — такого предмета нет");
            g_treasures[p].entries.push_back(le);
        }
        t.finish(err);
    }
    root.finish(err);
    const bool ok = err.count() == before;
    LOGI("Клады: из %s%s", doc.name().c_str(), ok ? "" : ", с ошибками");
    return ok;
}

const LootTable& LootRegistry::get(u16 mobId) const {
    if (mobId >= 256) return tables_[0];
    return tables_[mobId];
}

} // namespace items
