/**
 * @file tools.cpp
 * @brief Предметы: добыча блоков — время, выбор инструмента, выпадение, износ.
 */
#include "tools.h"
#include "item_def.h"
#include "../world/block_types.h"
#include "../sim/keyed_random.h"
#include <algorithm>
#include <vector>

namespace items {

namespace {

void add(std::vector<ItemStack>& out, u16 itemId, u32 count) {
    if (itemId == ITEM_NONE || count == 0) return;
    ItemStack s;
    s.itemId = itemId;
    s.count  = (u16)std::min<u32>(count, 0xFFFFu);
    out.push_back(s);
}

/// Годится ли предмет для блока и какой ступени он там.
/// -1 — не годится (не тот вид или ступень ниже нужной).
i32 fitTier(const world::BlockHarvest& b, u16 toolItem) {
    if (toolItem == ITEM_NONE) return b.minTier == 0 ? 0 : -1;
    const ItemDef& d = items().get(toolItem);
    if (d.toolKind == world::Tool::None || d.toolKind != b.tool)
        return b.minTier == 0 ? 0 : -1;          // бьёт как рука
    if (d.toolTier < b.minTier) return -1;
    return d.toolTier;
}

} // namespace

f32 harvestSeconds(u16 blockId, u16 toolItem) {
    const world::BlockDef& b = world::blocks().get(blockId);
    if (b.hardness < 0.f) return -1.f;
    const i32 tier = fitTier(world::harvestOf(blockId), toolItem);
    if (tier < 0) return -1.f;
    return b.hardness / toolSpeed((u8)tier);
}

u16 simplestToolFor(u16 blockId) {
    const world::BlockDef& b = world::blocks().get(blockId);
    const world::BlockHarvest& h = world::harvestOf(blockId);
    if (b.hardness < 0.f || h.minTier == 0) return ITEM_NONE;
    return simplestTool(h.tool, h.minTier);
}

u16 simplestTool(world::Tool kind, u8 tier) {
    if (kind == world::Tool::None) return ITEM_NONE;
    // Перебором реестра, а не таблицей: новый инструмент не должен
    // требовать второй записи ещё и здесь.
    u16 best = ITEM_NONE;
    u8  bestTier = 0xFF;
    for (u16 id = 1; id < ITEM_MAX_DEFS; ++id) {
        const ItemDef& d = items().get(id);
        if (!d.name || d.toolKind != kind || d.toolTier < tier) continue;
        // Из равных — рабочий инструмент, а не оружие.
        const bool better = d.toolTier < bestTier ||
            (d.toolTier == bestTier && d.category == ItemCategory::Tool);
        if (better) { best = id; bestTier = d.toolTier; }
    }
    return best;
}

HarvestPlan planHarvest(const Inventory& inv, const combat::EquippedWeapon* hand,
                        u16 blockId)
{
    HarvestPlan plan;
    const f32 bare = harvestSeconds(blockId, ITEM_NONE);
    if (bare >= 0.f) { plan.possible = true; plan.seconds = bare; }

    auto consider = [&](u16 itemId, ToolPlace place, u32 slot) {
        if (!items().isTool(itemId)) return false;
        const f32 t = harvestSeconds(blockId, itemId);
        if (t < 0.f) return false;
        // Инструмент, который не быстрее руки, — не инструмент для
        // этого блока: топор на песке не тратят.
        if (plan.possible && t >= plan.seconds) return false;
        plan.possible = true;
        plan.seconds  = t;
        plan.toolItem = itemId;
        plan.place    = place;
        plan.slot     = slot;
        return true;
    };

    // Выбранная ячейка — первым делом и без соперников.
    const u32 active = INV_HOTBAR_OFFSET + inv.activeHotbar;
    const ItemStack& a = inv.at(active);
    if (!a.empty() && !a.broken() && consider(a.itemId, ToolPlace::Slot, active))
        return plan;

    for (u32 i = 0; i < INV_TOTAL_SLOTS; ++i) {
        const ItemStack& s = inv.at(i);
        if (s.empty() || s.broken()) continue;
        consider(s.itemId, ToolPlace::Slot, i);
    }
    if (hand && hand->weaponId != 0 && !wieldedBroken(*hand))
        consider(items().itemForWeapon(hand->weaponId), ToolPlace::Wielded, 0);
    return plan;
}

void harvestDrops(u16 blockId, u32 felled, std::vector<ItemStack>& out, u64 key) {
    const u32 n = std::max(1u, felled);
    // У каждого случайного выпадения свой бросок того же ключа.
    auto chance = [key](u32 which, f32 p) { return sim::chanceOf(sim::subKey(key, which), p); };
    switch (blockId) {
        // Щебень — битый камень: из него выбирают острые сколы. Это
        // первое лезвие игры, и достаётся оно голыми руками.
        case world::GRAVEL:
            add(out, ITEM_FLINT, 1);
            return;

        // Земля — и изредка кремень в ней. Не щедро: в краю без осыпей
        // (степь, снега) это единственная дорога к первому лезвию, и
        // закрытой она быть не должна.
        case world::DIRT:
        case world::GRASS:
        case world::DRY_GRASS:
            add(out, items().blockToItem(blockId), 1);
            if (chance(0, 0.08f)) add(out, ITEM_FLINT, 1);
            return;

        // С кроны — листья, ветки и изредка яблоко; сам блок листвы в
        // руки не идёт. Ветки — рукояти всех инструментов, и
        // отламываются они голыми руками.
        case world::LEAVES:
            add(out, ITEM_LEAVES, 1);
            if (chance(0, 0.5f))  add(out, ITEM_STICK, 1);
            if (chance(1, 0.05f)) add(out, ITEM_APPLE, 1);
            return;

        // Срубленное дерево валится целиком: древесина по блоку
        // ствола, а с кроны — листва, сучья и что на ней росло. Дерево
        // не должно давать меньше, чем давало, пока было из блоков.
        case world::TRUNK:
            add(out, ITEM_WOOD, n);
            add(out, ITEM_LEAVES, 1 + n / 2);
            add(out, ITEM_STICK, 1 + n / 3);
            if (chance(0, 0.3f)) add(out, ITEM_APPLE, 1);
            return;

        default:
            add(out, items().blockToItem(blockId), n);
            return;
    }
}

void branchDrops(bool bush, std::vector<ItemStack>& out, u64 key) {
    // Палка — всегда: за ней и тянутся. Листья — через раз, с куста чаще:
    // он весь из листвы.
    add(out, ITEM_STICK, 1);
    if (sim::chanceOf(sim::subKey(key, 0), bush ? 0.6f : 0.4f)) add(out, ITEM_LEAVES, 1);
}

bool wearStack(ItemStack& s, u16 amount) {
    if (!s.wears() || amount == 0) return false;
    const u16 maxD = items().get(s.itemId).maxDurability;
    const bool wasWhole = s.wear < maxD;
    s.wear = (u16)std::min<u32>((u32)s.wear + amount, maxD);
    return wasWhole && s.wear >= maxD;
}

u16 wieldedMaxDurability(const combat::EquippedWeapon& eq) {
    if (eq.weaponId == 0) return 0;
    return items().get(items().itemForWeapon(eq.weaponId)).maxDurability;
}

bool wieldedBroken(const combat::EquippedWeapon& eq) {
    const u16 maxD = wieldedMaxDurability(eq);
    return maxD > 0 && eq.wear >= maxD;
}

bool wearWielded(combat::EquippedWeapon& eq, u16 amount) {
    const u16 maxD = wieldedMaxDurability(eq);
    if (maxD == 0 || amount == 0) return false;
    const bool wasWhole = eq.wear < maxD;
    eq.wear = (u16)std::min<u32>((u32)eq.wear + amount, maxD);
    return wasWhole && eq.wear >= maxD;
}

} // namespace items
