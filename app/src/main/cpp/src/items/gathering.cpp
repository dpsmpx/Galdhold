/**
 * @file gathering.cpp
 * @brief Предметы: собирательство — что с растения берут, чем, что
 * падает и когда оно отрастает.
 */
#include "gathering.h"
#include "item_def.h"
#include "../combat/weapon.h"
#include "../sim/keyed_random.h"
#include "../world/day_cycle.h"
#include <algorithm>
#include <vector>

namespace items {

using world::FloraKind;

namespace {

void add(std::vector<ItemStack>& out, u16 itemId, u32 count) {
    if (itemId == ITEM_NONE || count == 0) return;
    ItemStack s;
    s.itemId = itemId;
    s.count  = (u16)std::min<u32>(count, 0xFFFFu);
    out.push_back(s);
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

bool plantCuttable(FloraKind kind) {
    return kind == FloraKind::Bush || kind == FloraKind::DryBush || kind == FloraKind::BerryBush;
}

HarvestPlan planPlantCut(const Inventory& inv, const combat::EquippedWeapon* hand, FloraKind kind) {
    HarvestPlan plan;
    if (!plantCuttable(kind)) return plan;

    auto consider = [&](u16 itemId, ToolPlace place, u32 slot) {
        const i32 tier = bladeTier(itemId);
        if (tier < 0) return false;
        const f32 t = PLANT_BLADE_SECONDS / toolSpeed((u8)tier);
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
    auto chance = [key](u32 which, f32 p) { return sim::chanceOf(sim::subKey(key, which), p); };
    switch (kind) {
        case FloraKind::Bush:
            add(out, ITEM_STICK, 2);
            add(out, ITEM_LEAVES, chance(0, 0.5f) ? 2 : 1);
            return;
        case FloraKind::BerryBush:
            add(out, ITEM_STICK, 2);
            add(out, ITEM_LEAVES, 1);
            // Срезанный с ягодами — и ягоды: не пропадать же им.
            if (!world::berriesPicked(variant))
                add(out, berryItem(world::berryOf(variant)), chance(1, 0.5f) ? 3 : 2);
            return;
        case FloraKind::DryBush:
            add(out, ITEM_STICK, chance(0, 0.5f) ? 3 : 2);
            return;
        default:
            return;
    }
}

void plantPickDrops(FloraKind kind, u8 variant, std::vector<ItemStack>& out, u64 key) {
    if (!plantPickable(kind, variant)) return;
    auto chance = [key](u32 which, f32 p) { return sim::chanceOf(sim::subKey(key, which), p); };
    switch (kind) {
        case FloraKind::BerryBush:
            // Горсть: две, а то и три-четыре.
            add(out, berryItem(world::berryOf(variant)),
                2u + (chance(0, 0.6f) ? 1u : 0u) + (chance(1, 0.25f) ? 1u : 0u));
            return;
        case FloraKind::Flowers:
            add(out, flowerItem(variant), 1);
            return;
        case FloraKind::Grass:
            add(out, ITEM_FIBER, 1);
            return;
        case FloraKind::TallGrass:
            add(out, ITEM_FIBER, chance(0, 0.5f) ? 2 : 1);
            return;
        case FloraKind::Fern:
            add(out, ITEM_FIBER, 2);
            return;
        default:
            return;
    }
}

u8 plantAfterPick(FloraKind kind, u8 variant) {
    if (kind == FloraKind::BerryBush) return world::berryBushVariant(world::berryOf(variant), true);
    return world::FLORA_GONE;
}

f64 plantRegrowSeconds(FloraKind kind, bool cut, u64 key) {
    f64 days = 3.0;                                      // цветок, трава, папоротник
    if (plantCuttable(kind)) days = cut ? 5.0 : 2.0;     // куст: срезан — пять, ягоды — две
    return days * DAY * (f64)sim::rangeOf(key, 0.9f, 1.1f);
}

u16 plantPickItem(FloraKind kind, u8 variant) {
    if (!plantPickable(kind, variant)) return ITEM_NONE;
    if (kind == FloraKind::BerryBush) return berryItem(world::berryOf(variant));
    if (kind == FloraKind::Flowers) return flowerItem(variant);
    return ITEM_FIBER;
}

u16 berryItem(world::Berry b) {
    switch (b) {
        case world::Berry::Blue:   return ITEM_BERRY_BLUE;
        case world::Berry::Yellow: return ITEM_BERRY_YELLOW;
        default:                   return ITEM_BERRY_RED;
    }
}

u16 flowerItem(u8 variant) {
    static const u16 BY_COLOR[4] = { ITEM_FLOWER_RED, ITEM_FLOWER_YELLOW, ITEM_FLOWER_WHITE,
                                     ITEM_FLOWER_VIOLET };
    return BY_COLOR[variant & 3u];
}

} // namespace items
