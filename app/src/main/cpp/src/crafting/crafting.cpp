/**
 * @file crafting.cpp
 * @brief Крафт: рецепты, станции, проверка требований.
 */
#include "crafting.h"
#include "../config/localization.h"
#include "../ecs/components.h"
#include "../world/block_types.h"
#include "../world/chunk_manager.h"
#include "../ecs/registry.h"
#include "../core/log.h"
#include "../items/tools.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace crafting {

using namespace items;

const char* statusString(CraftStatus s) {
    switch (s) {
        case CraftStatus::Ok:                return config::tr("OK");
        case CraftStatus::RecipeNotFound:    return config::tr("Recipe not found");
        case CraftStatus::MissingIngredients:return config::tr("Missing ingredients");
        case CraftStatus::MissingStation:    return config::tr("Requires station");
        case CraftStatus::LevelTooLow:       return config::tr("Level too low");
        case CraftStatus::MissingSkill:      return config::tr("Requires Craft Master");
        case CraftStatus::InventoryFull:     return config::tr("Inventory full");
        case CraftStatus::OutputBlocked:     return config::tr("No space for output");
        case CraftStatus::MissingTool:       return config::tr("Requires a tool");
    }
    return "?";
}

i32 findRecipeTool(const CraftContext& ctx, const Recipe& r) {
    if (r.tool == world::Tool::None) return -1;
    i32 best = -2;
    u8  bestTier = 0xFF;
    if (ctx.inventory) {
        for (u32 i = 0; i < INV_TOTAL_SLOTS; ++i) {
            const ItemStack& s = ctx.inventory->at(i);
            if (s.empty() || s.broken()) continue;
            const ItemDef& d = s.def();
            if (d.toolKind != r.tool || d.toolTier < r.toolTier) continue;
            if (d.toolTier < bestTier) { best = (i32)i; bestTier = d.toolTier; }
        }
    }
    if (best == -2 && ctx.hand && ctx.hand->weaponId != 0 &&
        !items::wieldedBroken(*ctx.hand))
    {
        const ItemDef& d = items::items().get(items::items().itemForWeapon(ctx.hand->weaponId));
        if (d.toolKind == r.tool && d.toolTier >= r.toolTier) best = -1;
    }
    return best;
}

u32 ingredientCount(const Inventory& inv, u16 itemId) {
    // У пустого номера равных нет: иначе им был бы всякий предмет, что
    // ни за кого не идёт (craftAs — тоже пустой).
    if (itemId == ITEM_NONE) return 0;
    u32 n = inv.countOf(itemId);
    for (u16 id = 1; id < ITEM_COUNT; ++id)
        if (items::items().get(id).craftAs == itemId) n += inv.countOf(id);
    return n;
}

u16 takeIngredient(Inventory& inv, u16 itemId, u16 count) {
    if (itemId == ITEM_NONE) return 0;
    u16 taken = inv.removeItem(itemId, count);
    for (u16 id = 1; id < ITEM_COUNT && taken < count; ++id)
        if (items::items().get(id).craftAs == itemId)
            taken = (u16)(taken + inv.removeItem(id, (u16)(count - taken)));
    return taken;
}

std::string ingredientLabel(u16 itemId) {
    std::string label = items::items().name(itemId);
    std::string also;
    for (u16 id = 1; id < ITEM_COUNT && itemId != ITEM_NONE; ++id) {
        if (items::items().get(id).craftAs != itemId) continue;
        if (!also.empty()) also += ", ";
        also += config::lowercase(items::items().name(id));
    }
    if (also.empty()) return label;
    char buf[192];
    std::snprintf(buf, sizeof(buf), config::tr("%s (or %s)"), label.c_str(), also.c_str());
    return buf;
}

CraftStatus canCraft(const CraftContext& ctx, const Recipe& r) {
    if (!ctx.inventory) return CraftStatus::InventoryFull;

    // Уровень. craftTierBonus считался в производных и не доходил
    // сюда: второй ранг «Craft Master» не делал ничего.
    const i32 effective = (i32)ctx.playerLevel + ctx.craftTierBonus;
    if (effective < (i32)r.requiredLevel) {
        return CraftStatus::LevelTooLow;
    }

    // Навык
    if (r.requiresCraftMaster) {
        if (!ctx.skillTree) return CraftStatus::MissingSkill;
        if (ctx.skillTree->rank(progression::SkillNodeId::Wis_CraftMaster) < 1) {
            return CraftStatus::MissingSkill;
        }
    }

    // Станция
    if (r.station != StationType::None && ctx.nearbyStation != r.station) {
        return CraftStatus::MissingStation;
    }

    // Ингредиенты — вместе с равными им (застывшая лава за камень).
    for (const auto& in : r.inputs) {
        if (ingredientCount(*ctx.inventory, in.itemId) < in.count) {
            return CraftStatus::MissingIngredients;
        }
    }

    // Инструмент — после ингредиентов: без досок о топоре говорить
    // рано, а «не хватает материалов» понятнее и чаще нужно.
    if (r.tool != world::Tool::None && findRecipeTool(ctx, r) == -2)
        return CraftStatus::MissingTool;

    // Место под output
    if (!ctx.inventory->hasSpaceFor(r.output.itemId, r.output.count)) {
        return CraftStatus::OutputBlocked;
    }

    return CraftStatus::Ok;
}

CraftStatus craft(const CraftContext& ctx, const Recipe& r) {
    CraftStatus st = canCraft(ctx, r);
    if (st != CraftStatus::Ok) return st;

    // ---- Списать ингредиенты ----
    // Сначала проверяем ещё раз (защита от гонки — на всякий случай).
    for (const auto& in : r.inputs) {
        if (ingredientCount(*ctx.inventory, in.itemId) < in.count) {
            return CraftStatus::MissingIngredients;
        }
    }
    for (const auto& in : r.inputs) {
        u16 removed = takeIngredient(*ctx.inventory, in.itemId, in.count);
        if (removed < in.count) {
            // Это не должно произойти после проверки — но если да,
            // возвращаем как есть, остаток «теряется». В реальной игре —
            // транзакция. Здесь — простая логика.
            LOGE("Craft: не удалось списать %u x itemId=%u",
                 (unsigned)in.count, (unsigned)in.itemId);
        }
    }

    // ---- Инструмент тупится ----
    if (r.tool != world::Tool::None) {
        const i32 at = findRecipeTool(ctx, r);
        if (at >= 0)                   items::wearStack(ctx.inventory->at((u32)at));
        else if (at == -1 && ctx.hand) items::wearWielded(*ctx.hand);
    }

    // ---- Добавить output ----
    auto res = ctx.inventory->addStack(r.output);
    if (res.leftover > 0) {
        // Инвентарь переполнился — output частично потерян.
        // Такое возможно только при race condition. Логируем.
        LOGW("Craft: output частично потерян (%u)", (unsigned)res.leftover);
    }

    LOGI("Craft: %s → itemId=%u x%u",
         r.name ? r.name : "?", (unsigned)r.output.itemId,
         (unsigned)r.output.count);

    return CraftStatus::Ok;
}

void gatherAvailable(const CraftContext& ctx,
                     std::vector<AvailableRecipe>& out)
{
    out.clear();
    const auto& all = recipes().all();
    out.reserve(all.size());

    for (const auto& r : all) {
        AvailableRecipe a;
        a.recipe = &r;
        a.status = canCraft(ctx, r);
        // «unlocked» — открыт ли вообще (станция+уровень+навык), вне
        // зависимости от ингредиентов.
        a.unlocked = (a.status != CraftStatus::LevelTooLow &&
                      a.status != CraftStatus::MissingSkill &&
                      a.status != CraftStatus::MissingStation);
        out.push_back(a);
    }
}

// ============================================================
// Починка
// ============================================================

RepairRule repairRuleFor(u16 itemId) {
    // Таблица рядом с рецептами, а не в реестре предметов: чем чинить,
    // решает то же ремесло, что решает, из чего делать.
    //                                           чем               полная  где
    switch (itemId) {
        case ITEM_FLINT_HATCHET:   return { ITEM_FLINT,       1, StationType::None };
        case ITEM_FLINT_PICKAXE:   return { ITEM_FLINT,       1, StationType::None };
        case ITEM_WOODEN_SHOVEL:   return { ITEM_PLANK,       1, StationType::None };
        case ITEM_STONE_PICKAXE:   return { ITEM_STONE,       2, StationType::None };
        case ITEM_STONE_AXE:       return { ITEM_STONE,       2, StationType::None };
        case ITEM_STONE_SHOVEL:    return { ITEM_STONE,       1, StationType::None };
        case ITEM_IRON_PICKAXE:    return { ITEM_IRON_INGOT,  2, StationType::Anvil };
        case ITEM_IRON_SHOVEL:     return { ITEM_IRON_INGOT,  1, StationType::Anvil };
        case ITEM_IRON_SWORD:      return { ITEM_IRON_INGOT,  2, StationType::Anvil };
        case ITEM_IRON_AXE:        return { ITEM_IRON_INGOT,  2, StationType::Anvil };
        case ITEM_IRON_SPEAR:      return { ITEM_IRON_INGOT,  1, StationType::Anvil };
        case ITEM_IRON_DAGGER:     return { ITEM_IRON_INGOT,  1, StationType::Anvil };
        case ITEM_THROWING_KNIFE:  return { ITEM_IRON_INGOT,  1, StationType::Anvil };
        // Нож охотника — один на мир (3.2.11): сломанный без починки
        // пропал бы вместе с засадой.
        case ITEM_HUNTER_KNIFE:    return { ITEM_IRON_INGOT,  1, StationType::Anvil };
        case ITEM_HUNTING_BOW:     return { ITEM_WOOD,        1, StationType::Workbench };
        case ITEM_HEAVY_CROSSBOW:  return { ITEM_IRON_INGOT,  2, StationType::Workbench };
        case ITEM_FIRE_STAFF:      return { ITEM_GOLD_INGOT,  2, StationType::Anvil };
        case ITEM_FROST_WAND:      return { ITEM_GOLD_INGOT,  2, StationType::Anvil };
        case ITEM_ARCANE_BRACER:   return { ITEM_GOLD_INGOT,  3, StationType::Anvil };
        // Броня: кожу латают кожей на верстаке, железо — у наковальни.
        case ITEM_LEATHER_CAP:     return { ITEM_LEATHER,     1, StationType::Workbench };
        case ITEM_LEATHER_TUNIC:   return { ITEM_LEATHER,     3, StationType::Workbench };
        case ITEM_LEATHER_PANTS:   return { ITEM_LEATHER,     2, StationType::Workbench };
        case ITEM_LEATHER_BOOTS:   return { ITEM_LEATHER,     1, StationType::Workbench };
        case ITEM_IRON_HELMET:     return { ITEM_IRON_INGOT,  1, StationType::Anvil };
        case ITEM_IRON_CHESTPLATE: return { ITEM_IRON_INGOT,  3, StationType::Anvil };
        case ITEM_IRON_GREAVES:    return { ITEM_IRON_INGOT,  2, StationType::Anvil };
        case ITEM_IRON_BOOTS:      return { ITEM_IRON_INGOT,  1, StationType::Anvil };
        default:                   return {};
    }
}

u16 repairCost(u16 itemId, u16 wear) {
    const RepairRule rule = repairRuleFor(itemId);
    const u16 maxD = items::items().get(itemId).maxDurability;
    if (rule.material == ITEM_NONE || maxD == 0 || wear == 0) return 0;
    const u32 w = std::min<u32>(wear, maxD);
    // Вверх: подточить почти целое всё равно стоит единицу.
    return (u16)((w * rule.fullCost + maxD - 1) / maxD);
}

namespace {

RepairOption repairOptionFor(const CraftContext& ctx, i32 slot,
                             u16 itemId, u16 wear)
{
    RepairOption o;
    o.slot   = slot;
    o.itemId = itemId;
    o.wear   = wear;
    const RepairRule rule = repairRuleFor(itemId);
    o.material = rule.material;
    o.station  = rule.station;
    o.cost     = repairCost(itemId, wear);
    if (rule.station != StationType::None && ctx.nearbyStation != rule.station)
        o.status = CraftStatus::MissingStation;
    else if (!ctx.inventory || ingredientCount(*ctx.inventory, rule.material) < o.cost)
        o.status = CraftStatus::MissingIngredients;
    else
        o.status = CraftStatus::Ok;
    return o;
}

} // namespace

void gatherRepairs(const CraftContext& ctx, std::vector<RepairOption>& out) {
    out.clear();
    if (ctx.hand && ctx.hand->weaponId != 0 && ctx.hand->wear > 0) {
        const u16 id = items::items().itemForWeapon(ctx.hand->weaponId);
        if (repairRuleFor(id).material != ITEM_NONE)
            out.push_back(repairOptionFor(ctx, REPAIR_HAND, id, ctx.hand->wear));
    }
    if (!ctx.inventory) return;
    for (u32 i = 0; i < INV_TOTAL_SLOTS; ++i) {
        const ItemStack& s = ctx.inventory->at(i);
        if (s.empty() || s.wear == 0) continue;
        if (repairRuleFor(s.itemId).material == ITEM_NONE) continue;
        out.push_back(repairOptionFor(ctx, (i32)i, s.itemId, s.wear));
    }
}

CraftStatus repair(const CraftContext& ctx, i32 slot) {
    if (!ctx.inventory) return CraftStatus::InventoryFull;

    u16* wear = nullptr;
    u16  itemId = ITEM_NONE;
    if (slot == REPAIR_HAND) {
        if (!ctx.hand || ctx.hand->weaponId == 0) return CraftStatus::RecipeNotFound;
        wear   = &ctx.hand->wear;
        itemId = items::items().itemForWeapon(ctx.hand->weaponId);
    } else {
        if (slot < 0 || slot >= (i32)INV_TOTAL_SLOTS) return CraftStatus::RecipeNotFound;
        ItemStack& s = ctx.inventory->at((u32)slot);
        if (s.empty()) return CraftStatus::RecipeNotFound;
        wear   = &s.wear;
        itemId = s.itemId;
    }
    if (*wear == 0 || repairRuleFor(itemId).material == ITEM_NONE)
        return CraftStatus::RecipeNotFound;

    const RepairOption o = repairOptionFor(ctx, slot, itemId, *wear);
    if (o.status != CraftStatus::Ok) return o.status;

    takeIngredient(*ctx.inventory, o.material, o.cost);
    *wear = 0;
    LOGI("Repair: itemId=%u за %u x itemId=%u",
         (unsigned)itemId, (unsigned)o.cost, (unsigned)o.material);
    return CraftStatus::Ok;
}

StationType stationOfBlock(u16 blockId) {
    switch (blockId) {
        case world::WORKBENCH:     return StationType::Workbench;
        case world::ANVIL:         return StationType::Anvil;
        case world::ALCHEMY_TABLE: return StationType::Alchemy;
        default:                   return StationType::None;
    }
}

u16 stationBlock(StationType t) {
    switch (t) {
        case StationType::Workbench: return world::WORKBENCH;
        case StationType::Anvil:     return world::ANVIL;
        case StationType::Alchemy:   return world::ALCHEMY_TABLE;
        default:                     return world::AIR;
    }
}

StationType detectNearbyStation(world::ChunkManager& world,
                                const glm::vec3& pos, f32 radius, StationType only,
                                glm::vec3* where)
{
    StationType best = StationType::None;
    f32 bestD2 = radius * radius;

    // Блоки: коробка вокруг ступней — радиус по горизонтали, от шага
    // вниз до роста вверх (станок стоит на полу, а игрок — рядом).
    const i32 r = (i32)std::ceil(radius);
    const i32 px = (i32)std::floor(pos.x), py = (i32)std::floor(pos.y),
              pz = (i32)std::floor(pos.z);
    world::VoxelReader rd(world);
    for (i32 y = py - 1; y <= py + 2; ++y)
        for (i32 z = pz - r; z <= pz + r; ++z)
            for (i32 x = px - r; x <= px + r; ++x) {
                const StationType t = stationOfBlock(rd.at(x, y, z));
                if (t == StationType::None || (only != StationType::None && t != only)) continue;
                // До ближней точки блока, а не до его середины: игрок
                // стоит у края станка, и «в трёх шагах» — от края.
                const f32 dx = std::clamp(pos.x, (f32)x, (f32)x + 1.f) - pos.x;
                const f32 dz = std::clamp(pos.z, (f32)z, (f32)z + 1.f) - pos.z;
                const f32 d2 = dx * dx + dz * dz;
                if (d2 < bestD2) {
                    bestD2 = d2;
                    best = t;
                    if (where) *where = glm::vec3((f32)x + 0.5f, (f32)y + 0.5f, (f32)z + 0.5f);
                }
            }
    return best;
}

} // namespace crafting
