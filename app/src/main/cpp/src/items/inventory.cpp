/**
 * @file inventory.cpp
 * @brief Предметы: определения, инвентарь, лут, подбор, использование.
 */
#include "inventory.h"
#include "../core/log.h"
#include <algorithm>
#include <cstring>
#include <vector>

namespace items {

// ============================================================
// addStack — основная логика стакирования.
//
// Алгоритм:
//   1. Пройти по существующим стекам с тем же itemId и дозалить.
//   2. Если осталось — в пустые слоты (сначала хотбар).
// ============================================================
AddResult Inventory::addStack(const ItemStack& in) {
    AddResult res{};
    if (in.empty()) return res;

    u16 remaining = in.count;

    // Шаг 1 — существующие стеки.
    // Порядок: сначала хотбар, потом main, чтобы игрок видел свежие
    // предметы в хотбаре.
    auto tryMerge = [&](u32 idx) {
        if (remaining == 0) return;
        auto& s = slots[idx];
        if (s.empty()) return;
        if (s.itemId != in.itemId) return;
        if (!s.canStackWith(in)) return;
        u16 canAdd = s.accept(remaining);
        s.count += canAdd;
        remaining -= canAdd;
        res.added += canAdd;
    };

    for (u32 i = 0; i < INV_HOTBAR_SLOTS && remaining; ++i)
        tryMerge(INV_HOTBAR_OFFSET + i);
    for (u32 i = 0; i < INV_MAIN_SLOTS && remaining; ++i)
        tryMerge(INV_MAIN_OFFSET + i);

    // Шаг 2 — пустые слоты. Хотбар приоритетнее.
    auto tryFillEmpty = [&](u32 idx) {
        if (remaining == 0) return;
        auto& s = slots[idx];
        if (!s.empty()) return;
        u16 maxS = items().maxStack(in.itemId);
        if (maxS == 0) maxS = 1;
        u16 put = (remaining < maxS) ? remaining : maxS;
        s.itemId = in.itemId;
        s.count  = put;
        s.enchant = in.enchant;
        s.wear    = in.wear;
        remaining -= put;
        res.added += put;
    };

    for (u32 i = 0; i < INV_HOTBAR_SLOTS && remaining; ++i)
        tryFillEmpty(INV_HOTBAR_OFFSET + i);
    for (u32 i = 0; i < INV_MAIN_SLOTS && remaining; ++i)
        tryFillEmpty(INV_MAIN_OFFSET + i);

    res.leftover = remaining;
    return res;
}

AddResult Inventory::addItem(u16 itemId, u16 count) {
    ItemStack s;
    s.itemId = itemId;
    s.count  = count;
    return addStack(s);
}

// ============================================================
// removeItem — удалить N штук.
// Итерируем по хотбару + main. Не трогаем экипировку.
// ============================================================
u16 Inventory::removeItem(u16 itemId, u16 count) {
    u16 removed = 0;

    auto tryRemove = [&](u32 idx) {
        if (removed >= count) return;
        auto& s = slots[idx];
        if (s.empty() || s.itemId != itemId) return;
        u16 need = count - removed;
        u16 take = (s.count < need) ? s.count : need;
        s.count -= take;
        removed += take;
        if (s.count == 0) s.clear();
    };

    for (u32 i = 0; i < INV_HOTBAR_SLOTS && removed < count; ++i)
        tryRemove(INV_HOTBAR_OFFSET + i);
    for (u32 i = 0; i < INV_MAIN_SLOTS && removed < count; ++i)
        tryRemove(INV_MAIN_OFFSET + i);

    return removed;
}

u16 Inventory::removeFromSlot(u32 slotIndex, u16 count) {
    if (slotIndex >= INV_TOTAL_SLOTS) return 0;
    auto& s = slots[slotIndex];
    if (s.empty()) return 0;
    u16 take = (s.count < count) ? s.count : count;
    s.count -= take;
    if (s.count == 0) s.clear();
    return take;
}

u32 equipSlotIndex(EquipSlot slot) {
    switch (slot) {
        case EquipSlot::Head:   return INV_ARMOR_OFFSET + ARMOR_HEAD;
        case EquipSlot::Chest:  return INV_ARMOR_OFFSET + ARMOR_CHEST;
        case EquipSlot::Legs:   return INV_ARMOR_OFFSET + ARMOR_LEGS;
        case EquipSlot::Feet:   return INV_ARMOR_OFFSET + ARMOR_FEET;
        case EquipSlot::Ring:   return INV_ACC_OFFSET + ACC_RING;
        case EquipSlot::Amulet: return INV_ACC_OFFSET + ACC_AMULET;
        case EquipSlot::Belt:   return INV_ACC_OFFSET + ACC_BELT;
        default:                return INV_TOTAL_SLOTS;
    }
}

bool slotAccepts(u32 slot, u16 itemId) {
    if (slot >= INV_TOTAL_SLOTS) return false;
    if (!isEquipSlot(slot) || itemId == ITEM_NONE) return true;
    return equipSlotIndex(items().get(itemId).equipSlot) == slot;
}

bool Inventory::swapSlots(u32 a, u32 b) {
    if (a >= INV_TOTAL_SLOTS || b >= INV_TOTAL_SLOTS) return false;
    if (a == b) return true;
    // Обмен кладёт каждый предмет в чужую ячейку — проверяются обе.
    if (!slotAccepts(a, slots[b].itemId) || !slotAccepts(b, slots[a].itemId))
        return false;
    std::swap(slots[a], slots[b]);
    return true;
}

EquipBonus Inventory::wornBonus() const {
    EquipBonus sum;
    for (u32 i = INV_ARMOR_OFFSET; i < INV_TOTAL_SLOTS; ++i) {
        const ItemStack& s = slots[i];
        if (s.empty() || s.broken()) continue;
        sum += items().get(s.itemId).equip;
    }
    return sum;
}

u16 Inventory::wornLightBlock() const {
    for (u32 i = INV_ARMOR_OFFSET; i < INV_TOTAL_SLOTS; ++i) {
        const ItemStack& s = slots[i];
        if (s.empty() || s.broken()) continue;
        if (const u16 b = items().get(s.itemId).lightBlock) return b;
    }
    return 0;
}

u32 Inventory::equipmentSignature() const {
    // FNV-1a по номерам надетого и признаку поломки. Износ сам по
    // себе в отпечаток не входит: тупящаяся броня защищает так же,
    // пока не сломалась.
    u32 h = 2166136261u;
    for (u32 i = INV_ARMOR_OFFSET; i < INV_TOTAL_SLOTS; ++i) {
        const ItemStack& s = slots[i];
        const u32 v = s.empty() ? 0u : ((u32)s.itemId << 1) | (s.broken() ? 1u : 0u);
        h = (h ^ v) * 16777619u;
    }
    return h;
}

u32 Inventory::wearArmor() {
    u32 brokeNow = 0;
    for (u32 i = INV_ARMOR_OFFSET; i < INV_ARMOR_OFFSET + INV_ARMOR_SLOTS; ++i) {
        ItemStack& s = slots[i];
        if (!s.wears() || s.broken()) continue;
        ++s.wear;
        if (s.broken()) ++brokeNow;
    }
    return brokeNow;
}


ItemStack Inventory::takeStack(u32 slotIndex) {
    ItemStack out;
    if (slotIndex >= INV_TOTAL_SLOTS) return out;
    out = slots[slotIndex];
    slots[slotIndex].clear();
    return out;
}

AddResult Inventory::putStack(u32 slotIndex, const ItemStack& in) {
    AddResult res{};
    if (slotIndex >= INV_TOTAL_SLOTS) {
        res.leftover = in.count;
        return res;
    }
    if (in.empty()) return res;
    if (!slotAccepts(slotIndex, in.itemId)) {
        res.leftover = in.count;
        return res;
    }

    auto& s = slots[slotIndex];

    // Пустой слот — просто ставим.
    if (s.empty()) {
        u16 maxS = items().maxStack(in.itemId);
        if (maxS == 0) maxS = 1;
        u16 put = (in.count < maxS) ? in.count : maxS;
        s.itemId = in.itemId;
        s.count  = put;
        s.enchant = in.enchant;
        s.wear    = in.wear;
        res.added = put;
        res.leftover = in.count - put;
        return res;
    }

    // Занятый слот — только если совместим.
    if (!s.canStackWith(in)) {
        res.leftover = in.count;
        return res;
    }
    u16 canAdd = s.accept(in.count);
    s.count += canAdd;
    res.added = canAdd;
    res.leftover = in.count - canAdd;
    return res;
}

u32 Inventory::countOf(u16 itemId) const {
    u32 total = 0;
    for (u32 i = 0; i < INV_TOTAL_SLOTS; ++i) {
        const auto& s = slots[i];
        if (!s.empty() && s.itemId == itemId) total += s.count;
    }
    return total;
}

bool Inventory::has(u16 itemId, u16 amount) const {
    return countOf(itemId) >= (u32)amount;
}

bool Inventory::hasSpaceFor(u16 itemId, u16 amount) const {
    u16 maxS = items().maxStack(itemId);
    if (maxS == 0) maxS = 1;

    // Только сумка и пояс: туда кладёт addStack. Пустые ячейки
    // экипировки считались свободным местом, и шесть «лишних» ячеек
    // обещали место, которого у подбора нет.
    u32 free = 0;
    for (u32 i = 0; i < INV_ARMOR_OFFSET; ++i) {
        const auto& s = slots[i];
        if (s.empty()) { free += maxS; continue; }
        if (s.itemId == itemId && s.enchant.id == combat::EnchantmentId::None &&
            s.wear == 0) {
            free += s.space();
        }
    }
    return free >= (u32)amount;
}

i32 Inventory::findItem(u16 itemId) const {
    for (u32 i = 0; i < INV_TOTAL_SLOTS; ++i) {
        const auto& s = slots[i];
        if (!s.empty() && s.itemId == itemId) return (i32)i;
    }
    return -1;
}


void Inventory::clearAll() {
    for (auto& s : slots) s.clear();
    activeHotbar = 0;
}


bool Inventory::isEmpty() const {
    for (const auto& s : slots) if (!s.empty()) return false;
    return true;
}

void Inventory::sortMain() {
    // Собираем все непустые стеки из main-части.
    std::vector<ItemStack> stacks;
    stacks.reserve(INV_MAIN_SLOTS);

    for (u32 i = 0; i < INV_MAIN_SLOTS; ++i) {
        auto& s = slots[INV_MAIN_OFFSET + i];
        if (s.empty()) continue;
        stacks.push_back(s);
        s.clear();
    }

    std::sort(stacks.begin(), stacks.end(),
              [](const ItemStack& a, const ItemStack& b) {
                  const auto& da = items().get(a.itemId);
                  const auto& db = items().get(b.itemId);
                  if (da.category != db.category)
                      return (u8)da.category < (u8)db.category;
                  if (da.rarity != db.rarity)
                      return (u8)da.rarity > (u8)db.rarity;  // редкое — выше
                  return a.itemId < b.itemId;
              });

    // Кладём обратно, стакируя одинаковые.
    u32 write = 0;
    ItemStack carry;
    for (const auto& s : stacks) {
        if (carry.empty()) { carry = s; continue; }
        if (carry.itemId == s.itemId && carry.canStackWith(s))
        {
            u16 maxS = items().maxStack(carry.itemId);
            u16 need = maxS - carry.count;
            u16 take = (s.count < need) ? s.count : need;
            carry.count += take;
            u16 rem = s.count - take;
            if (rem > 0) {
                if (write < INV_MAIN_SLOTS) {
                    slots[INV_MAIN_OFFSET + write] = carry;
                    ++write;
                }
                carry = s;
                carry.count = rem;
            }
        } else {
            if (write < INV_MAIN_SLOTS) {
                slots[INV_MAIN_OFFSET + write] = carry;
                ++write;
            }
            carry = s;
        }
    }
    if (!carry.empty() && write < INV_MAIN_SLOTS) {
        slots[INV_MAIN_OFFSET + write] = carry;
        ++write;
    }
}


u32 Inventory::usedSlotCount() const {
    u32 n = 0;
    for (const auto& s : slots) if (!s.empty()) ++n;
    return n;
}


} // namespace items
