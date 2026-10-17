/**
 * @file enchant_altar.cpp
 * @brief Алтарь зачарования: рецепты, наложение на оружие, алтарь рядом.
 */
#include "enchant_altar.h"
#include "block_types.h"
#include "../config/localization.h"
#include "../ecs/components.h"
#include "../items/currency.h"
#include "../items/item_def.h"
#include "../combat/components.h"
#include "../combat/weapon.h"
#include "../core/log.h"
#include <algorithm>
#include <cmath>
#include <vector>
#include <utility>

namespace world {

using namespace ecs;

// ============================================================
// Registry
// ============================================================
EnchantRecipeRegistry::EnchantRecipeRegistry() {
    auto add = [&](combat::EnchantmentId id, u8 lvl, u32 gold,
                   std::vector<items::ItemStack> mats, const char* name)
    {
        EnchantRecipe r{};
        r.enchantId  = id;
        r.level      = lvl;
        r.goldCost   = gold;
        r.materials  = std::move(mats);
        r.name       = name;
        recipes_.push_back(std::move(r));
    };

    auto mat = [](u16 id, u16 c) {
        items::ItemStack s;
        s.itemId = id;
        s.count  = c;
        return s;
    };

    // ---- Fire ----
    add(combat::EnchantmentId::Fire, 1, 100,
        { mat(items::ITEM_IRON_INGOT, 2), mat(items::ITEM_WOOD, 3) },
        "Fire I");
    add(combat::EnchantmentId::Fire, 2, 300,
        { mat(items::ITEM_IRON_INGOT, 5), mat(items::ITEM_GOLD_ORE, 3) },
        "Fire II");
    add(combat::EnchantmentId::Fire, 3, 900,
        { mat(items::ITEM_GOLD_INGOT, 4), mat(items::ITEM_IRON_INGOT, 8) },
        "Fire III");

    // ---- Frost ----
    add(combat::EnchantmentId::Frost, 1, 100,
        { mat(items::ITEM_ICE, 4), mat(items::ITEM_WOOD, 2) },
        "Frost I");
    add(combat::EnchantmentId::Frost, 2, 300,
        { mat(items::ITEM_ICE, 10), mat(items::ITEM_IRON_INGOT, 3) },
        "Frost II");
    add(combat::EnchantmentId::Frost, 3, 900,
        { mat(items::ITEM_ICE, 24), mat(items::ITEM_GOLD_INGOT, 3) },
        "Frost III");

    // ---- Lightning: магия грозы ----
    add(combat::EnchantmentId::Lightning, 1, 120,
        { mat(items::ITEM_IRON_INGOT, 3), mat(items::ITEM_BONE, 2) },
        "Lightning I");
    add(combat::EnchantmentId::Lightning, 2, 350,
        { mat(items::ITEM_IRON_INGOT, 6), mat(items::ITEM_GOLD_ORE, 2) },
        "Lightning II");
    add(combat::EnchantmentId::Lightning, 3, 1000,
        { mat(items::ITEM_GOLD_INGOT, 5), mat(items::ITEM_BONE, 10) },
        "Lightning III");

    // ---- Poison ----
    add(combat::EnchantmentId::Poison, 1, 80,
        { mat(items::ITEM_LEAVES, 6), mat(items::ITEM_MEAT_RAW, 2) },
        "Poison I");
    add(combat::EnchantmentId::Poison, 2, 240,
        { mat(items::ITEM_LEAVES, 12), mat(items::ITEM_BONE, 4) },
        "Poison II");

    // ---- Sharpness ----
    add(combat::EnchantmentId::Sharpness, 1, 150,
        { mat(items::ITEM_IRON_INGOT, 4) },
        "Sharpness I");
    add(combat::EnchantmentId::Sharpness, 2, 450,
        { mat(items::ITEM_GOLD_INGOT, 2), mat(items::ITEM_IRON_INGOT, 6) },
        "Sharpness II");

    // ---- Swift ----
    add(combat::EnchantmentId::Swift, 1, 150,
        { mat(items::ITEM_LEATHER, 5) },
        "Swift I");
    add(combat::EnchantmentId::Swift, 2, 450,
        { mat(items::ITEM_LEATHER, 10), mat(items::ITEM_GOLD_ORE, 2) },
        "Swift II");

    // ---- Vampiric ----
    add(combat::EnchantmentId::Vampiric, 1, 400,
        { mat(items::ITEM_BONE, 8), mat(items::ITEM_GOLD_INGOT, 2) },
        "Vampiric I");

    LOGI("EnchantRecipeRegistry: %zu рецептов", recipes_.size());
}

const EnchantRecipeRegistry& EnchantRecipeRegistry::instance() {
    static EnchantRecipeRegistry r;
    return r;
}

const EnchantRecipe* EnchantRecipeRegistry::get(u16 id) const {
    if (id >= recipes_.size()) return nullptr;
    return &recipes_[id];
}

const char* enchantResultString(EnchantResult r) {
    switch (r) {
        case EnchantResult::Ok:              return config::tr("Enchanted!");
        case EnchantResult::NoWeapon:        return config::tr("No weapon equipped");
        case EnchantResult::AlreadyThis:     return config::tr("Already enchanted this way");
        case EnchantResult::MissingMaterials:return config::tr("Missing materials");
        case EnchantResult::NotEnoughGold:   return config::tr("Not enough gold");
        case EnchantResult::UnknownRecipe:   return config::tr("Unknown recipe");
        case EnchantResult::LowerLevel:      return config::tr("Weaker than current");
        case EnchantResult::NoAltar:         return config::tr("No altar nearby");
    }
    return "?";
}

// ============================================================
// Применение зачарования
// ============================================================
EnchantResult applyEnchantment(ecs::Registry& reg,
                               ecs::Entity playerEntity,
                               u16 recipeId)
{
    const auto* r = enchantRecipes().get(recipeId);
    if (!r) return EnchantResult::UnknownRecipe;

    auto* eq = reg.get<combat::EquippedWeapon>(playerEntity);
    if (!eq || eq->weaponId == 0) return EnchantResult::NoWeapon;

    // Если уже такое же — не тратим ресурсы.
    if (eq->enchant.id == r->enchantId && eq->enchant.level >= r->level) {
        return EnchantResult::AlreadyThis;
    }
    // Не позволяем ухудшать зачарование.
    if (eq->enchant.id == r->enchantId && eq->enchant.level > r->level) {
        return EnchantResult::LowerLevel;
    }

    auto* inv = reg.get<items::Inventory>(playerEntity);
    auto* wal = reg.get<items::Wallet>(playerEntity);
    if (!inv) return EnchantResult::MissingMaterials;

    // Проверка материалов.
    for (const auto& m : r->materials) {
        if (inv->countOf(m.itemId) < m.count) {
            return EnchantResult::MissingMaterials;
        }
    }

    // Проверка золота.
    if (wal && wal->gold < r->goldCost) {
        return EnchantResult::NotEnoughGold;
    }

    // Списание.
    for (const auto& m : r->materials) {
        inv->removeItem(m.itemId, m.count);
    }
    if (wal) wal->spend(r->goldCost);

    // Применение.
    eq->enchant.id    = r->enchantId;
    eq->enchant.level = r->level;

    LOGI("Enchant: применение %s к weaponId=%u",
         r->name ? r->name : "?", (unsigned)eq->weaponId);

    return EnchantResult::Ok;
}

// ============================================================
// Алтарь рядом
// ============================================================
bool altarNearby(ChunkManager& world, const glm::vec3& pos, f32 radius, glm::vec3* where) {
    const i32 r = (i32)std::ceil(radius);
    const i32 px = (i32)std::floor(pos.x), py = (i32)std::floor(pos.y),
              pz = (i32)std::floor(pos.z);
    VoxelReader rd(world);
    for (i32 y = py - 1; y <= py + 2; ++y)
        for (i32 z = pz - r; z <= pz + r; ++z)
            for (i32 x = px - r; x <= px + r; ++x) {
                if (rd.at(x, y, z) != ENCHANT_ALTAR) continue;
                const f32 dx = std::clamp(pos.x, (f32)x, (f32)x + 1.f) - pos.x;
                const f32 dz = std::clamp(pos.z, (f32)z, (f32)z + 1.f) - pos.z;
                if (dx * dx + dz * dz >= radius * radius) continue;
                if (where) *where = glm::vec3((f32)x + 0.5f, (f32)y + 0.5f, (f32)z + 0.5f);
                return true;
            }
    return false;
}

} // namespace world
