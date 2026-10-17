/**
 * @file enchant_altar.h
 * @brief Алтарь зачарования: рецепты, наложение на оружие, алтарь рядом.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/registry.h"
#include "../items/item_stack.h"
#include "../items/inventory.h"
#include "../combat/enchantment.h"
#include "chunk_manager.h"
#include <glm/glm.hpp>
#include <vector>

namespace world {

/// Алтарь зачарования — блок world::ENCHANT_ALTAR у колодца каждой
/// деревни (world::stampCraftYard). Рядом с ним игрок приносит оружие,
/// ресурсы и золото, и алтарь накладывает зачарование.
///
/// Есть ли алтарь в radius от pos — тем же обходом блоков, что поиск
/// станка (crafting::detectNearbyStation): до ближней точки блока, от
/// шага вниз до роста вверх. `where` — середина алтаря: оттуда звучит
/// зачарование.
bool altarNearby(ChunkManager& world, const glm::vec3& pos, f32 radius,
                 glm::vec3* where = nullptr);

/// Рецепт зачарования. Применяется к экипированному оружию.
struct EnchantRecipe {
    combat::EnchantmentId enchantId;
    u8                    level;        // 1..3
    u32                   goldCost;
    std::vector<items::ItemStack> materials;

    const char* name;
};

/// Реестр рецептов зачарования. Singleton.
class EnchantRecipeRegistry {
public:
    static const EnchantRecipeRegistry& instance();

    const EnchantRecipe* get(u16 id) const;
    usize count() const { return recipes_.size(); }

    /// Все рецепты, применимые к текущему оружию (не None).
    const std::vector<EnchantRecipe>& all() const { return recipes_; }

private:
    EnchantRecipeRegistry();
    std::vector<EnchantRecipe> recipes_;
};

inline const EnchantRecipeRegistry& enchantRecipes() {
    return EnchantRecipeRegistry::instance();
}

/// Результат применения зачарования.
enum class EnchantResult : u8 {
    Ok = 0,
    NoWeapon,
    AlreadyThis,
    MissingMaterials,
    NotEnoughGold,
    UnknownRecipe,
    LowerLevel,
    /// Алтаря рядом нет: зачаровывают только у него.
    NoAltar,
};

/// Сообщение о результате зачарования — для строки статуса.
const char* enchantResultString(EnchantResult r);

/// Применить зачарование к экипированному оружию.
///   - Списывает материалы из инвентаря игрока
///   - Списывает золото из кошелька игрока
///   - Устанавливает enchantment на equipped weapon
EnchantResult applyEnchantment(ecs::Registry& reg,
                               ecs::Entity playerEntity,
                               u16 recipeId);

} // namespace world
