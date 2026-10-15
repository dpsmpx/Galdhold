/**
 * @file prop_catalog.cpp
 * @brief Вещи интерьеров: каталог из content/props.toml.
 */
#include "prop_catalog.h"
#include "block.h"
#include "../core/log.h"
#include "../data/toml.h"
#include <string>
#include <string_view>
#include <vector>

namespace world {

namespace {

/// Ключи вещей в файле контента — по порядку PROP_*.
constexpr const char* KEYS[PROP_COUNT] = {
    "table", "chair", "bench", "bed", "chest", "shelf", "barrel", "crate",
    "sack", "bucket", "hearth", "books", "dishes", "candle", "herbs", "tool_rack",
    "sheaf", "log_stack", "ore_basket", "pelts",
    "iron_bars", "chain", "cobweb", "bones", "coffin",
};

constexpr std::string_view PLACE_KEYS[] = { "floor", "wall", "table", "corner" };
constexpr std::string_view MEANING_KEYS[] = {
    "home", "kitchen", "forge", "store", "trade", "books", "magic", "herbs",
    "farm", "hunt", "guard", "dungeon", "ruin",
};

/// Список ключей поля → биты; неизвестный ключ — ошибка.
template <usize N>
u32 bitsOf(data::Table& t, const char* field, const std::string_view (&keys)[N], data::Errors& err) {
    u32 bits = 0;
    for (const std::string& v : t.strings(field, err)) {
        bool known = false;
        for (usize i = 0; i < N; ++i)
            if (v == keys[i]) { bits |= 1u << i; known = true; }
        if (!known) t.fail(err, field, "«" + v + "» — такого значения нет");
    }
    if (!bits && t.has(field)) t.fail(err, field, "пустой список");
    if (!t.has(field)) t.fail(err, field, "обязательное поле не задано");
    return bits;
}

} // namespace

PropRegistry::PropRegistry() {
    for (u16 i = 0; i < PROP_COUNT; ++i) defs_[i].name = names_[i].c_str();
}

PropRegistry& PropRegistry::mutableInstance() {
    static PropRegistry r;
    return r;
}

const PropRegistry& PropRegistry::instance() { return mutableInstance(); }

const PropDef& PropRegistry::get(u16 block) const {
    return isPropBlock(block) ? defs_[block - PROP_TABLE] : defs_[PROP_COUNT];
}

bool PropRegistry::load(const platform::Assets& assets, data::Errors& err) {
    const usize before = err.count();
    data::Document doc;
    if (!doc.load(assets, "content/props.toml", err)) return false;
    data::Table root = doc.root();
    PropRegistry& r = mutableInstance();

    bool described[PROP_COUNT] = {};
    for (const std::string& k : root.keys()) {
        const u16 block = propByKey(k);
        data::Table t = root.table(k, err);
        if (block == AIR) { root.fail(err, k, "такой вещи нет в world::PROP_*"); continue; }
        if (!t.valid()) continue;
        const u16 i = (u16)(block - PROP_TABLE);
        PropDef d{};
        r.names_[i] = t.string("name", err);
        d.name = r.names_[i].c_str();
        d.category = (PropCategory)t.choice("category", { "furniture", "decor" }, 1, err);
        if (!t.has("category")) t.fail(err, "category", "обязательное поле не задано");
        d.places = (u8)bitsOf(t, "place", PLACE_KEYS, err);
        d.meanings = bitsOf(t, "meaning", MEANING_KEYS, err);
        t.finish(err);
        // Столкновение — у блока (world/block_types.cpp): мир по зерну
        // один, загружено содержимое или нет. Здесь — сверка с ним.
        d.solid = blocks().get(block).isSolid != 0;
        if (d.solid != (d.category == PropCategory::Furniture))
            t.fail(err, "category", d.solid ? "блок вещи твёрдый — это мебель (furniture)"
                                            : "блок вещи сквозной — это мелочь (decor)");
        r.defs_[i] = d;
        described[i] = true;
    }
    for (u16 i = 0; i < PROP_COUNT; ++i)
        if (!described[i]) err.add(doc.name() + ": вещь [" + KEYS[i] + "] не описана");

    const bool ok = err.count() == before;
    LOGI("PropRegistry: из %s — %u вещей%s", doc.name().c_str(), (unsigned)PROP_COUNT,
         ok ? "" : ", с ошибками");
    return ok;
}

u16 propByKey(std::string_view key) {
    for (u16 i = 0; i < PROP_COUNT; ++i)
        if (key == KEYS[i]) return (u16)(PROP_TABLE + i);
    return AIR;
}

const char* propKey(u16 block) {
    return isPropBlock(block) ? KEYS[block - PROP_TABLE] : "";
}

} // namespace world
