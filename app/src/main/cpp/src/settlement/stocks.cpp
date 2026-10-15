/**
 * @file stocks.cpp
 * @brief Поселение: начальные запасы — достаток, уклад, особые товары
 *        (content/stocks.toml, ROADMAP 3.2.9).
 */
#include "stocks.h"
#include "../content/random_streams.h"
#include "../core/log.h"
#include "../data/toml.h"
#include "../items/item_def.h"
#include "../sim/keyed_random.h"
#include "../world/features.h"
#include <algorithm>
#include <string>
#include <utility>

namespace settlement {

static_assert(StockRules::STYLES == (u32)world::VillageStyle::Count,
              "перекос — на каждый уклад деревни");

namespace {

/// Ключи укладов в файле. Порядок — как в world::VillageStyle.
constexpr const char* STYLE_KEYS[StockRules::STYLES] = {
    "farmstead", "stonemason", "garrison", "woodland",
};

StockRules& mutableRules() {
    static StockRules r;
    return r;
}

/// Ключ поселения для потока: поселение — «кто», номер выбора — «что».
u64 settlementKey(u64 worldSeed, content::RandomStream stream, u64 settlementId, u64 what) {
    return sim::randomKey(worldSeed, stream, settlementId, 0, what);
}

} // namespace

const StockRules& stockRules() { return mutableRules(); }

bool loadStockRules(const platform::Assets& assets, data::Errors& err) {
    const usize before = err.count();
    data::Document doc;
    if (!doc.load(assets, "content/stocks.toml", err)) return false;
    data::Table root = doc.root();

    StockRules r;
    data::Table w = root.table("wealth", err);
    if (w.valid()) {
        const i64 lo = w.integer("min_percent", err);
        const i64 hi = w.integer("max_percent", err);
        // Половина деревень беднее нормы, половина богаче: граница —
        // 100 % — должна лежать между пределами.
        if (lo < 1 || lo > 100)
            w.fail(err, "min_percent", "от 1 до 100");
        else if (hi < 100 || hi > 1000)
            w.fail(err, "max_percent", "от 100 до 1000");
        else
            r.wealthMin = (u32)lo, r.wealthMax = (u32)hi;
        w.finish(err);
    }

    data::Table st = root.table("style", err);
    if (st.valid()) {
        for (u32 i = 0; i < StockRules::STYLES; ++i) {
            if (!st.has(STYLE_KEYS[i])) {
                st.fail(err, STYLE_KEYS[i], "уклад не описан");
                continue;
            }
            data::Table one = st.table(STYLE_KEYS[i], err);
            if (!one.valid()) continue;
            if (!one.has("extra")) one.fail(err, "extra", "обязательное поле не задано");
            r.style[i] = stockList(one, "extra", err);
            one.finish(err);
        }
        st.finish(err);
    }

    data::Table sp = root.table("special", err);
    if (sp.valid()) {
        const i64 lo = sp.integer("min", err);
        const i64 hi = sp.integer("max", err);
        for (data::Table& e : sp.tables("goods", err)) {
            SpecialGood g;
            const std::string item = e.string("item", err);
            g.itemId = items::itemByKey(item);
            if (g.itemId == items::ITEM_NONE && e.has("item"))
                e.fail(err, "item", "«" + item + "» — такого предмета нет");
            const i64 n = e.integer("count", err);
            const i64 wt = e.integer("weight", err);
            if (n < 1) e.fail(err, "count", "хотя бы одна штука");
            if (wt < 1) e.fail(err, "weight", "вес — хотя бы единица");
            for (const SpecialGood& o : r.special)
                if (o.itemId == g.itemId && g.itemId != items::ITEM_NONE)
                    e.fail(err, "item", "«" + item + "» в списке уже есть");
            e.finish(err);
            g.count  = (u32)std::max<i64>(0, n);
            g.weight = (u32)std::max<i64>(0, wt);
            if (g.itemId != items::ITEM_NONE && g.count > 0 && g.weight > 0) r.special.push_back(g);
        }
        if (lo < 0)
            sp.fail(err, "min", "не меньше нуля");
        else if (hi < lo || (u64)hi > r.special.size())
            sp.fail(err, "max", "от min до числа товаров в goods");
        else
            r.specialMin = (u32)lo, r.specialMax = (u32)hi;
        sp.finish(err);
    }
    root.finish(err);

    const bool ok = err.count() == before;
    if (ok) mutableRules() = std::move(r);
    LOGI("StockRules: из %s — достаток %u–%u %%, особых товаров %zu%s", doc.name().c_str(),
         stockRules().wealthMin, stockRules().wealthMax, stockRules().special.size(),
         ok ? "" : ", с ошибками — прежние числа");
    return ok;
}

u32 wealthOf(u64 worldSeed, u64 settlementId) {
    const StockRules& r = stockRules();
    // Доля — в тысячных и целыми: база поселения — часть мира из зерна,
    // одинаковая на всех платформах (Р2), без libm. Нижняя половина
    // долей — от min до 100 %, верхняя — от 100 % до max: бедных
    // деревень столько же, сколько богатых.
    const u32 u = sim::belowOf(settlementKey(worldSeed, content::RAND_VILLAGE_WEALTH, settlementId, 0), 1001);
    if (u < 500) return r.wealthMin + (100 - r.wealthMin) * u / 500;
    return 100 + (r.wealthMax - 100) * (u - 500) / 500;
}

u32 scaledCount(u32 count, u32 pct) {
    if (count == 0) return 0;
    const u64 n = ((u64)count * pct + 50) / 100;
    return (u32)std::max<u64>(1, std::min<u64>(n, 0xFFFFFFFFu));
}

void startingExtras(world::VillageStyle style, u64 worldSeed, u64 settlementId,
                    std::vector<Stock>& out) {
    const StockRules& r = stockRules();
    const u32 si = (u32)style < StockRules::STYLES ? (u32)style : 0;
    for (const Stock& s : r.style[si]) out.push_back(s);

    // Особые товары: сколько — ключом поселения, какие — по весу, все
    // разные; номер выбора разводит броски.
    if (r.special.empty()) return;
    const u32 span = r.specialMax - r.specialMin + 1;
    const u32 n = r.specialMin +
                  sim::belowOf(settlementKey(worldSeed, content::RAND_SPECIAL_GOODS, settlementId, 0), span);
    std::vector<bool> taken(r.special.size(), false);
    for (u32 k = 0; k < n; ++k) {
        u32 total = 0;
        for (usize i = 0; i < r.special.size(); ++i)
            if (!taken[i]) total += r.special[i].weight;
        if (total == 0) break;
        u32 roll = sim::belowOf(settlementKey(worldSeed, content::RAND_SPECIAL_GOODS, settlementId, k + 1), total);
        for (usize i = 0; i < r.special.size(); ++i) {
            if (taken[i]) continue;
            if (roll < r.special[i].weight) {
                taken[i] = true;
                out.push_back(Stock{ r.special[i].itemId, r.special[i].count });
                break;
            }
            roll -= r.special[i].weight;
        }
    }
}

} // namespace settlement
