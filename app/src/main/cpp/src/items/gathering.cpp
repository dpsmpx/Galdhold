/**
 * @file gathering.cpp
 * @brief Предметы: собирательство — что с растения берут, чем, что
 * падает и когда оно отрастает.
 */
#include "gathering.h"
#include "item_def.h"
#include "../combat/weapon.h"
#include "../core/log.h"
#include "../data/toml.h"
#include "../sim/keyed_random.h"
#include "../world/day_cycle.h"
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace items {

using world::FloraKind;

namespace {

GatheringDef makeDefault() {
    GatheringDef d;
    d.berry  = { ITEM_BERRY_RED, ITEM_BERRY_BLUE, ITEM_BERRY_YELLOW };
    d.flower = { ITEM_FLOWER_RED, ITEM_FLOWER_YELLOW, ITEM_FLOWER_WHITE, ITEM_FLOWER_VIOLET };
    return d;
}

GatheringDef& mutableGathering() {
    static GatheringDef d = makeDefault();
    return d;
}

/// Растения файла — по ключу раздела.
struct PlantKey { const char* key; FloraKind kind; };
constexpr PlantKey PLANTS[] = {
    { "bush",       FloraKind::Bush },
    { "dry_bush",   FloraKind::DryBush },
    { "berry_bush", FloraKind::BerryBush },
    { "flowers",    FloraKind::Flowers },
    { "grass",      FloraKind::Grass },
    { "tall_grass", FloraKind::TallGrass },
    { "fern",       FloraKind::Fern },
};

bool plantByKey(const std::string& key, FloraKind& out) {
    for (const PlantKey& p : PLANTS)
        if (key == p.key) { out = p.kind; return true; }
    return false;
}

/// Рвут ли растение рукой хоть в каком-то виде — у ягодного куста
/// вариант «с ягодами».
bool pickableKind(FloraKind k) {
    return plantPickable(k, k == FloraKind::BerryBush ? world::berryBushVariant(world::Berry::Red, false)
                                                      : 0);
}

/// Список drops раздела; "berries" и "flower" — подстановки, где они
/// к месту.
LootTable readDrops(data::Table& t, FloraKind kind, data::Errors& err) {
    LootTable table;
    for (data::Table& e : t.tables("drops", err)) {
        LootEntry le;
        const std::string item = e.string("item", err);
        if (item == "berries" && kind == FloraKind::BerryBush) {
            le.itemId = GatheringDef::BERRIES;
        } else if (item == "flower" && kind == FloraKind::Flowers) {
            le.itemId = GatheringDef::FLOWER;
        } else {
            le.itemId = itemByKey(item);
            if (le.itemId == ITEM_NONE)
                e.fail(err, "item", "«" + item + "» — такого предмета нет (или подстановка не к месту)");
        }
        le.minCount = (u16)e.integer("min", 1, err);
        le.maxCount = (u16)e.integer("max", (i64)le.minCount, err);
        le.chance   = e.number("chance", 1.f, err);
        if (le.minCount < 1 || le.maxCount < le.minCount)
            e.fail(err, "max", "сколько — от min до max, и хотя бы одна штука");
        if (le.chance <= 0.f || le.chance > 1.f)
            e.fail(err, "chance", "вероятность — больше 0 и не больше 1");
        e.finish(err);
        table.entries.push_back(le);
    }
    t.finish(err);
    if (table.entries.empty()) t.fail(err, "drops", "растение без добычи");
    return table;
}

/// Бросить таблицу растения и подставить ягоды и цветок; одинаковое —
/// одной стопкой: горсть ягод — одна горсть, а не три.
void rollPlant(const LootTable& t, u8 variant, bool berriesOn, std::vector<ItemStack>& out,
               u64 key) {
    static thread_local std::vector<ItemStack> rolled;
    rolled.clear();
    t.roll(rolled, 1.f, key);
    const GatheringDef& d = gathering();
    for (ItemStack s : rolled) {
        if (s.itemId == GatheringDef::BERRIES) {
            if (!berriesOn) continue;
            s.itemId = d.berry[(usize)world::berryOf(variant)];
        } else if (s.itemId == GatheringDef::FLOWER) {
            s.itemId = d.flower[variant & 3u];
        }
        if (s.itemId == ITEM_NONE || s.count == 0) continue;
        auto same = std::find_if(out.begin(), out.end(),
                                 [&](const ItemStack& o) { return o.itemId == s.itemId && !o.wears(); });
        if (same != out.end() && !s.wears())
            same->count = (u16)std::min<u32>(0xFFFFu, (u32)same->count + s.count);
        else
            out.push_back(s);
    }
}

/// Ступень лезвия для куста: топор — своя, короткий клинок — вторая;
/// −1 — не лезвие.
i32 bladeTier(u16 itemId) {
    if (itemId == ITEM_NONE) return -1;
    const ItemDef& d = items().get(itemId);
    if (d.toolKind == world::Tool::Axe) return std::max<i32>(1, d.toolTier);
    if (d.category == ItemCategory::Weapon &&
        combat::weapons().get(d.payload.weaponId).shortBlade) return 2;
    return -1;
}

constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;

} // namespace

const GatheringDef& gathering() { return mutableGathering(); }

bool loadGathering(const platform::Assets& assets, data::Errors& err) {
    const usize before = err.count();
    data::Document doc;
    if (!doc.load(assets, "content/gathering.toml", err)) return false;
    data::Table root = doc.root();

    GatheringDef d = makeDefault();
    d.bladeSeconds = root.number("blade_seconds", err);
    d.regrowSpread = root.number("regrow_spread", err);
    if (!(d.bladeSeconds > 0.f)) root.fail(err, "blade_seconds", "время — больше нуля");
    if (!(d.regrowSpread >= 0.f && d.regrowSpread < 0.5f))
        root.fail(err, "regrow_spread", "разброс — от 0 до 0,5");

    data::Table rg = root.table("regrow", err);
    if (rg.valid()) {
        d.regrowBerries = rg.number("berries", err);
        d.regrowBush    = rg.number("bush", err);
        d.regrowFlower  = rg.number("flower", err);
        d.regrowGrass   = rg.number("grass", err);
        const std::pair<const char*, f32> days[] = { { "berries", d.regrowBerries },
                                                     { "bush", d.regrowBush },
                                                     { "flower", d.regrowFlower },
                                                     { "grass", d.regrowGrass } };
        for (const auto& [k, v] : days)
            if (!(v > 0.f)) rg.fail(err, k, "срок — больше нуля");
        rg.finish(err);
    }

    data::Table br = root.table("berries", err);
    if (br.valid()) {
        constexpr const char* BERRY_KEYS[(usize)world::Berry::Count] = { "red", "blue", "yellow" };
        for (usize i = 0; i < d.berry.size(); ++i) {
            const std::string item = br.string(BERRY_KEYS[i], err);
            d.berry[i] = itemByKey(item);
            if (d.berry[i] == ITEM_NONE) br.fail(err, BERRY_KEYS[i], "«" + item + "» — такого предмета нет");
        }
        br.finish(err);
    }
    data::Table fl = root.table("flowers", err);
    if (fl.valid()) {
        const std::vector<std::string> colors = fl.strings("colors", err);
        if (colors.size() != d.flower.size()) fl.fail(err, "colors", "цветов — ровно четыре");
        for (usize i = 0; i < colors.size() && i < d.flower.size(); ++i) {
            d.flower[i] = itemByKey(colors[i]);
            if (d.flower[i] == ITEM_NONE) fl.fail(err, "colors", "«" + colors[i] + "» — такого предмета нет");
        }
        fl.finish(err);
    }

    // Разделы pick и cut — по растениям; что правило велит рвать или
    // срезать, обязано быть в файле, и только оно.
    for (const char* group : { "pick", "cut" }) {
        const bool picking = std::string(group) == "pick";
        data::Table g = root.table(group, err);
        if (!g.valid()) continue;
        std::array<bool, (usize)FloraKind::Count> seen{};
        for (const std::string& k : g.keys()) {
            FloraKind kind{};
            if (!plantByKey(k, kind)) { g.fail(err, k, "такого растения нет"); continue; }
            if (picking ? !pickableKind(kind) : !plantCuttable(kind)) {
                g.fail(err, k, picking ? "это растение рукой не рвут" : "это растение не срезают");
                continue;
            }
            data::Table t = g.table(k, err);
            if (!t.valid()) continue;
            (picking ? d.pick : d.cut)[(usize)kind] = readDrops(t, kind, err);
            seen[(usize)kind] = true;
        }
        g.finish(err);
        for (const PlantKey& p : PLANTS)
            if ((picking ? pickableKind(p.kind) : plantCuttable(p.kind)) && !seen[(usize)p.kind])
                g.fail(err, p.key, "раздела нет — с растения ничего не падало бы");
    }
    root.finish(err);

    const bool ok = err.count() == before;
    if (ok) mutableGathering() = std::move(d);
    LOGI("Собирательство: из %s%s", doc.name().c_str(), ok ? "" : " — с ошибками, прежние числа");
    return ok;
}

bool plantPickable(FloraKind kind, u8 variant) {
    if (variant == world::FLORA_GONE) return false;
    switch (kind) {
        case FloraKind::BerryBush: return !world::berriesPicked(variant);
        case FloraKind::Flowers:
        case FloraKind::Grass:
        case FloraKind::TallGrass:
        case FloraKind::Fern:      return true;
        default:                   return false;
    }
}

bool plantCuttable(FloraKind kind) { return world::isBush(kind); }

HarvestPlan planPlantCut(const Inventory& inv, const combat::EquippedWeapon* hand, FloraKind kind) {
    HarvestPlan plan;
    if (!plantCuttable(kind)) return plan;

    auto consider = [&](u16 itemId, ToolPlace place, u32 slot) {
        const i32 tier = bladeTier(itemId);
        if (tier < 0) return false;
        const f32 t = gathering().bladeSeconds / toolSpeed((u8)tier);
        if (plan.possible && t >= plan.seconds) return false;
        plan.possible = true;
        plan.seconds  = t;
        plan.toolItem = itemId;
        plan.place    = place;
        plan.slot     = slot;
        return true;
    };

    const u32 active = INV_HOTBAR_OFFSET + inv.activeHotbar;
    const ItemStack& a = inv.at(active);
    if (!a.empty() && !a.broken() && consider(a.itemId, ToolPlace::Slot, active)) return plan;
    for (u32 i = 0; i < INV_TOTAL_SLOTS; ++i) {
        const ItemStack& s = inv.at(i);
        if (s.empty() || s.broken()) continue;
        consider(s.itemId, ToolPlace::Slot, i);
    }
    if (hand && hand->weaponId != 0 && !wieldedBroken(*hand))
        consider(items().itemForWeapon(hand->weaponId), ToolPlace::Wielded, 0);
    return plan;
}

void plantCutDrops(FloraKind kind, u8 variant, std::vector<ItemStack>& out, u64 key) {
    if (!plantCuttable(kind)) return;
    // Срезанный с ягодами — и ягоды: не пропадать же им.
    rollPlant(gathering().cut[(usize)kind], variant,
              kind == FloraKind::BerryBush && !world::berriesPicked(variant), out, key);
}

void plantPickDrops(FloraKind kind, u8 variant, std::vector<ItemStack>& out, u64 key) {
    if (!plantPickable(kind, variant)) return;
    rollPlant(gathering().pick[(usize)kind], variant, true, out, key);
}

u8 plantAfterPick(FloraKind kind, u8 variant) {
    if (kind == FloraKind::BerryBush) return world::berryBushVariant(world::berryOf(variant), true);
    return world::FLORA_GONE;
}

f64 plantRegrowSeconds(FloraKind kind, bool cut, u64 key) {
    const GatheringDef& d = gathering();
    f32 days = kind == FloraKind::Flowers ? d.regrowFlower : d.regrowGrass;
    if (plantCuttable(kind)) days = cut ? d.regrowBush : d.regrowBerries;
    return (f64)days * DAY * (f64)sim::rangeOf(key, 1.f - d.regrowSpread, 1.f + d.regrowSpread);
}

u16 plantPickItem(FloraKind kind, u8 variant) {
    if (!plantPickable(kind, variant)) return ITEM_NONE;
    if (kind == FloraKind::BerryBush) return berryItem(world::berryOf(variant));
    if (kind == FloraKind::Flowers) return flowerItem(variant);
    return ITEM_FIBER;
}

u16 berryItem(world::Berry b) {
    const usize i = (usize)b < (usize)world::Berry::Count ? (usize)b : 0;
    return gathering().berry[i];
}

u16 flowerItem(u8 variant) { return gathering().flower[variant & 3u]; }

} // namespace items
