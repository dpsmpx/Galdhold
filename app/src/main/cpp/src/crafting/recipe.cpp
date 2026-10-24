/**
 * @file recipe.cpp
 * @brief Крафт: реестр рецептов, рецепты — из content/recipes.toml.
 */
#include "recipe.h"
#include "../config/localization.h"
#include "../core/log.h"
#include "../data/toml.h"
#include "../items/item_def.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace crafting {

using namespace items;

const char* stationName(StationType t) {
    switch (t) {
        case StationType::None:      return "-";
        case StationType::Workbench: return config::tr("Workbench");
        case StationType::Anvil:     return config::tr("Anvil");
        case StationType::Alchemy:   return config::tr("Alchemy Table");
        default:                     return "?";
    }
}

namespace {

/// Где делают или чинят — поле `station`: имена — по порядку StationType.
StationType readStation(data::Table& t, data::Errors& err) {
    return (StationType)t.choice("station", { "none", "workbench", "anvil", "alchemy" },
                                 (u32)StationType::None, err);
}

/// Работа — поле `work`: имена — по порядку Work.
Work readWork(data::Table& t, Work fallback, data::Errors& err) {
    return (Work)t.choice("work", { "knap", "hew", "roast", "bind", "whet", "stitch", "plane" },
                          (u32)fallback, err);
}

/// Один рецепт из файла.
Recipe readRecipe(data::Table& t, std::string& name, data::Errors& err) {
    Recipe r;
    name = t.string("name", err);
    r.station = readStation(t, err);
    r.requiredLevel       = (u16)t.integer("level", 1, err);
    r.requiresCraftMaster = t.boolean("craft_master", false, err);

    auto item = [&](const std::string& key, const char* field) -> u16 {
        const u16 id = itemByKey(key);
        if (id == ITEM_NONE) t.fail(err, field, "«" + key + "» — такого предмета нет");
        return id;
    };
    data::Table in = t.table("inputs", err);
    for (const std::string& k : in.keys()) {
        const i64 n = in.integer(k, err);
        if (n < 1) in.fail(err, k, "сколько — хотя бы одна штука");
        r.inputs.push_back({ item(k, "inputs"), (u16)n });
    }
    if (in.valid() && r.inputs.empty()) t.fail(err, "inputs", "рецепт из ничего");
    // Основа и то, что идёт за неё наравне (craft_as), — не в одном
    // рецепте: счёт у них общий, и второй вход списывался бы за счёт
    // первого. Наравне с основой вход и так принимает равное ей.
    auto group = [](u16 id) {
        const u16 as = id == ITEM_NONE ? ITEM_NONE : items::items().get(id).craftAs;
        return as != ITEM_NONE ? as : id;
    };
    for (usize a = 0; a < r.inputs.size(); ++a)
        for (usize b = a + 1; b < r.inputs.size(); ++b)
            if (r.inputs[a].itemId != ITEM_NONE && group(r.inputs[a].itemId) == group(r.inputs[b].itemId))
                t.fail(err, "inputs", std::string("«") + itemKey(r.inputs[a].itemId) + "» и «" +
                       itemKey(r.inputs[b].itemId) + "» идут друг за друга — это один вход");

    r.output.itemId = item(t.string("output", err), "output");
    r.output.count  = (u16)t.integer("count", 1, err);
    if (r.output.count < 1) t.fail(err, "count", "хотя бы одна штука");

    r.tool     = (world::Tool)t.choice("tool", { "none", "pickaxe", "axe", "shovel" },
                                       (u32)world::Tool::None, err);
    r.toolTier = (u8)t.integer("tool_tier", 0, err);
    if ((r.tool != world::Tool::None) != (r.toolTier > 0))
        t.fail(err, "tool_tier", "ступень задаётся вместе с инструментом, от 1 до 3");
    // Работа руками — у рецепта без станка: у станка слышен станок.
    r.work = readWork(t, Work::Knap, err);
    if (r.station != StationType::None && t.has("work"))
        t.fail(err, "work", "у станка слышен станок — работа руками только без него");
    t.finish(err);
    return r;
}

/// Одна запись починки; предмет — в `item`.
RepairRule readRepair(data::Table& t, u16& item, data::Errors& err) {
    RepairRule r;
    const std::string key = t.string("item", err);
    item = itemByKey(key);
    if (item == ITEM_NONE) t.fail(err, "item", "«" + key + "» — такого предмета нет");
    else if (!items::items().wears(item))
        t.fail(err, "item", "«" + key + "» не изнашивается — чинить нечего");
    const std::string with = t.string("with", err);
    r.material = itemByKey(with);
    if (r.material == ITEM_NONE) t.fail(err, "with", "«" + with + "» — такого предмета нет");
    const i64 cost = t.integer("cost", err);
    if (cost < 1 || cost > 64) t.fail(err, "cost", "от одной до 64 штук");
    r.fullCost = (u16)std::clamp<i64>(cost, 1, 64);
    r.station = readStation(t, err);
    r.work = readWork(t, Work::Whet, err);
    t.finish(err);
    return r;
}

} // namespace

RecipeRegistry& RecipeRegistry::mutableInstance() {
    static RecipeRegistry r;
    return r;
}

void RecipeRegistry::relinkNames() {
    for (usize i = 0; i < recipes_.size(); ++i) recipes_[i].name = names_[i].c_str();
}

u16 RecipeRegistry::define(Recipe r, std::string name) {
    RecipeRegistry& reg = mutableInstance();
    r.id = (u16)(reg.recipes_.size() + 1);
    reg.recipes_.push_back(std::move(r));
    reg.names_.push_back(std::move(name));
    reg.relinkNames();
    return reg.recipes_.back().id;
}

bool RecipeRegistry::load(const platform::Assets& assets, data::Errors& err) {
    const usize before = err.count();
    data::Document doc;
    if (!doc.load(assets, "content/recipes.toml", err)) return false;
    data::Table root = doc.root();

    RecipeRegistry& reg = mutableInstance();
    reg.recipes_.clear();
    reg.names_.clear();
    std::vector<data::Table> list = root.tables("recipe", err);
    reg.recipes_.reserve(list.size());
    reg.names_.reserve(list.size());
    for (data::Table& t : list) {
        std::string name;
        Recipe r = readRecipe(t, name, err);
        r.id = (u16)(reg.recipes_.size() + 1);
        reg.recipes_.push_back(std::move(r));
        reg.names_.push_back(std::move(name));
    }
    reg.relinkNames();

    reg.repairs_.assign(ITEM_MAX_DEFS, RepairRule{});
    for (data::Table& t : root.tables("repair", err)) {
        // Запись с ошибкой не берётся целиком: предмет без износа или
        // чужая станция иначе прошли бы с ошибкой в журнале.
        const usize had = err.count();
        u16 item = ITEM_NONE;
        const RepairRule r = readRepair(t, item, err);
        if (err.count() != had || item >= ITEM_MAX_DEFS) continue;
        if (reg.repairs_[item].material != ITEM_NONE) {
            t.fail(err, "item", std::string("«") + itemKey(item) + "» уже чинится по другой записи");
            continue;
        }
        reg.repairs_[item] = r;
    }
    root.finish(err);

    const bool ok = err.count() == before;
    usize repairs = 0;
    for (const RepairRule& r : reg.repairs_) repairs += r.material != ITEM_NONE;
    LOGI("RecipeRegistry: из %s — %zu рецептов, %zu починок%s", doc.name().c_str(),
         reg.recipes_.size(), repairs, ok ? "" : ", с ошибками");
    return ok;
}

const RecipeRegistry& RecipeRegistry::instance() { return mutableInstance(); }

const Recipe& RecipeRegistry::get(u16 id) const {
    if (id == 0 || id > recipes_.size()) return dummy_;
    return recipes_[id - 1];
}

std::vector<const Recipe*> RecipeRegistry::findByOutput(u16 itemId) const {
    std::vector<const Recipe*> out;
    for (const auto& r : recipes_) {
        if (r.output.itemId == itemId) out.push_back(&r);
    }
    return out;
}

const RepairRule& RecipeRegistry::repairFor(u16 itemId) const {
    return itemId < repairs_.size() ? repairs_[itemId] : noRepair_;
}

std::vector<const Recipe*> RecipeRegistry::findByStation(StationType s) const {
    std::vector<const Recipe*> out;
    for (const auto& r : recipes_) {
        if (r.station == s) out.push_back(&r);
    }
    return out;
}

} // namespace crafting
