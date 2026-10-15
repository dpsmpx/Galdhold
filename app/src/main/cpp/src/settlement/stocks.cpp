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

/// Список `[{ item, count, weight }]`: предметы — только существующие и
/// каждый один раз, штук и веса — хотя бы по одному.
std::vector<SpecialGood> goodsList(data::Table& t, const char* key, data::Errors& err) {
    std::vector<SpecialGood> out;
    for (data::Table& e : t.tables(key, err)) {
        SpecialGood g;
        const std::string item = e.string("item", err);
        g.itemId = items::itemByKey(item);
        if (g.itemId == items::ITEM_NONE && e.has("item"))
            e.fail(err, "item", "«" + item + "» — такого предмета нет");
        const i64 n = e.integer("count", err);
        const i64 wt = e.integer("weight", err);
        if (n < 1) e.fail(err, "count", "хотя бы одна штука");
        if (wt < 1) e.fail(err, "weight", "вес — хотя бы единица");
        for (const SpecialGood& o : out)
            if (o.itemId == g.itemId && g.itemId != items::ITEM_NONE)
                e.fail(err, "item", "«" + item + "» в списке уже есть");
        e.finish(err);
        g.count  = (u32)std::max<i64>(0, n);
        g.weight = (u32)std::max<i64>(0, wt);
        if (g.itemId != items::ITEM_NONE && g.count > 0 && g.weight > 0) out.push_back(g);
    }
    return out;
}

/// Один из списка по весу; `taken` — уже выбранные, их не берём.
/// Нечего брать — размер списка.
usize pickByWeight(const std::vector<SpecialGood>& list, const std::vector<bool>& taken, u64 key) {
    u32 total = 0;
    for (usize i = 0; i < list.size(); ++i)
        if (!taken[i]) total += list[i].weight;
    if (total == 0) return list.size();
    u32 roll = sim::belowOf(key, total);
    for (usize i = 0; i < list.size(); ++i) {
        if (taken[i]) continue;
        if (roll < list[i].weight) return i;
        roll -= list[i].weight;
    }
    return list.size();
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
        r.special = goodsList(sp, "goods", err);
        if (lo < 0)
            sp.fail(err, "min", "не меньше нуля");
        else if (hi < lo || (u64)hi > r.special.size())
            sp.fail(err, "max", "от min до числа товаров в goods");
        else
            r.specialMin = (u32)lo, r.specialMax = (u32)hi;
        sp.finish(err);
    }

    data::Table pe = root.table("personal", err);
    if (pe.valid()) {
        if (!pe.has("food")) pe.fail(err, "food", "обязательное поле не задано");
        r.personalFood = stockList(pe, "food", err);
        const i64 lo = pe.integer("coins_min", err);
        const i64 hi = pe.integer("coins_max", err);
        if (lo < 0)
            pe.fail(err, "coins_min", "не меньше нуля");
        else if (hi < lo || hi > 10000)
            pe.fail(err, "coins_max", "от coins_min до 10000");
        else
            r.coinsMin = (u32)lo, r.coinsMax = (u32)hi;
        const i64 pct = pe.integer("trinket_percent", err);
        if (pct < 0 || pct > 100) pe.fail(err, "trinket_percent", "от 0 до 100");
        else r.trinketPercent = (u32)pct;
        r.trinkets = goodsList(pe, "trinkets", err);
        pe.finish(err);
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
        const usize i = pickByWeight(
            r.special, taken, settlementKey(worldSeed, content::RAND_SPECIAL_GOODS, settlementId, k + 1));
        if (i == r.special.size()) break;
        taken[i] = true;
        out.push_back(Stock{ r.special[i].itemId, r.special[i].count });
    }
}

void startingOwn(Profession job, u64 worldSeed, u64 residentKey, u32 wealth,
                 std::vector<Stock>& out) {
    const StockRules& r = stockRules();
    // Сложить одинаковые и держать по возрастанию предмета: запас
    // сравнивают целиком (догон, сохранение).
    auto add = [&](u16 itemId, u32 count) {
        if (itemId == 0 || count == 0) return;
        auto it = std::lower_bound(out.begin(), out.end(), itemId,
                                   [](const Stock& s, u16 id) { return s.itemId < id; });
        if (it != out.end() && it->itemId == itemId) it->count += count;
        else out.insert(it, Stock{ itemId, count });
    };
    auto key = [&](u64 what) {
        return sim::randomKey(worldSeed, content::RAND_PERSONAL_STOCK, residentKey, 0, what);
    };
    for (const Stock& s : r.personalFood) add(s.itemId, scaledCount(s.count, wealth));
    for (const Stock& s : professions().get(job).personal) add(s.itemId, scaledCount(s.count, wealth));
    if (r.coinsMax > 0) {
        const u32 coins = r.coinsMin + sim::belowOf(key(0), r.coinsMax - r.coinsMin + 1);
        add(items::ITEM_GOLD_COIN, scaledCount(coins, wealth));
    }
    if (!r.trinkets.empty() && sim::belowOf(key(1), 100) < r.trinketPercent) {
        const std::vector<bool> none(r.trinkets.size(), false);
        const usize i = pickByWeight(r.trinkets, none, key(2));
        if (i < r.trinkets.size()) add(r.trinkets[i].itemId, r.trinkets[i].count);
    }
}

} // namespace settlement
