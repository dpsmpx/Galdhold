/**
 * @file crafting.h
 * @brief Крафт: рецепты, станции, проверка требований.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/registry.h"
#include "../items/inventory.h"
#include "../combat/components.h"
#include "../progression/skill_tree.h"
#include "recipe.h"

namespace world { class ChunkManager; }
#include <string>
#include <vector>

namespace crafting {

/// Результат попытки крафта.
enum class CraftStatus : u8 {
    Ok = 0,
    RecipeNotFound,
    MissingIngredients,
    MissingStation,
    LevelTooLow,
    MissingSkill,
    InventoryFull,
    OutputBlocked,   // Нет места в инвентаре под output
    MissingTool,     // нет инструмента, которым это делают
};

/// Локализованное сообщение о результате крафта — для строки статуса.
const char* statusString(CraftStatus s);

/// Контекст крафта: что доступно игроку.
struct CraftContext {
    items::Inventory*           inventory = nullptr;
    const progression::SkillTree* skillTree = nullptr;
    u32                         playerLevel = 1;
    StationType                 nearbyStation = StationType::None;

    /// Прибавка к уровню ДЛЯ КРАФТА — узел «Craft Master».
    ///
    /// «Уровней крафта» отдельной шкалой в игре нет, и заводить её
    /// ради одного узла значило бы поставить рядом со шкалой уровня
    /// вторую, которая растёт от неё же. Прибавка идёт к тому
    /// уровню, по которому рецепт и проверяется: мастер берётся за
    /// рецепт на ранг раньше остальных.
    i32                         craftTierBonus = 0;

    /// Оружие в руке: железный топор рубит и тешет, и искать его
    /// приходится не только в сумке.
    combat::EquippedWeapon*     hand = nullptr;
};

/// Где инструмент, которым работает рецепт: ячейка сумки, -1 — в
/// руке, -2 — нигде. Из подходящих берётся самый простой: железо
/// берегут, тешут кремнём.
i32 findRecipeTool(const CraftContext& ctx, const Recipe& r);

/// Сколько в сумке того, что идёт за ингредиент `itemId`: сам предмет и
/// то, что рецепты принимают наравне с ним (items::ItemDef::craftAs:
/// застывшая лава — за камень). Так считают и проверка, и экран.
u32 ingredientCount(const items::Inventory& inv, u16 itemId);

/// Списать `count` за ингредиент `itemId`: сперва сам предмет, потом
/// равные ему по порядку номеров. Возвращает, сколько списано. Так же
/// считает и списывает материал починка: чем сделано, тем и чинят.
u16 takeIngredient(items::Inventory& inv, u16 itemId, u16 count);

/// Подпись ингредиента: имя, а если рецепты принимают наравне с ним
/// другое — и его: «Камень (или застывшая лава)». Переведена.
std::string ingredientLabel(u16 itemId);

/// Проверить, можно ли крафтить рецепт в данном контексте.
CraftStatus canCraft(const CraftContext& ctx, const Recipe& r);

/// Применить крафт: списать ингредиенты, добавить output.
/// Возвращает статус. Не выполняет списание, если вернул != Ok.
CraftStatus craft(const CraftContext& ctx, const Recipe& r);

/// Собрать все рецепты, доступные в данном контексте.
/// Полезно для UI-списка.
struct AvailableRecipe {
    const Recipe* recipe = nullptr;
    CraftStatus   status = CraftStatus::Ok;   // можно ли прямо сейчас
    bool          unlocked = false;           // открыт ли вообще (по уровню/станции)
};

void gatherAvailable(const CraftContext& ctx,
                     std::vector<AvailableRecipe>& out);

// ============================================================
// Починка
// ============================================================
//
// Износ (items::ItemStack::wear) без починки делал бы железо
// расходником, а оно дорогое: руда, горн, наковальня. Чинят тем же,
// из чего сделано, и там же, где сделано: кремень — кремнём в поле,
// железо — слитком у наковальни. Дешевле нового: полная починка
// стоит примерно половину металла изделия.

/// Как чинят предмет.
struct RepairRule {
    u16         material = 0;     ///< чем; ITEM_NONE — не чинится
    u16         fullCost = 0;     ///< сколько на починку совсем сломанного
    StationType station  = StationType::None;
};
RepairRule repairRuleFor(u16 itemId);

/// Сколько материала уйдёт на вещь с износом `wear`: доля износа от
/// полной цены, с округлением вверх. Целое — ноль.
u16 repairCost(u16 itemId, u16 wear);

/// Оружие в руке — не ячейка сумки, но чинится так же.
constexpr i32 REPAIR_HAND = -1;

/// Строка «починить» в экране ремесла.
struct RepairOption {
    i32         slot     = REPAIR_HAND;   ///< ячейка сумки или REPAIR_HAND
    u16         itemId   = 0;
    u16         wear     = 0;
    u16         material = 0;
    u16         cost     = 0;
    StationType station  = StationType::None;
    CraftStatus status   = CraftStatus::Ok;
};

/// Всё поношенное, что можно починить: оружие в руке первым, дальше
/// сумка по порядку ячеек.
void gatherRepairs(const CraftContext& ctx, std::vector<RepairOption>& out);

/// Починить вещь в ячейке `slot` (или в руке): списать материал,
/// обнулить износ. Не списывает ничего, если вернул не Ok.
CraftStatus repair(const CraftContext& ctx, i32 slot);

/// Станок рядом: ближайший блок WORKBENCH, ANVIL или ALCHEMY_TABLE в
/// радиусе; `only` — только станок этого вида (None — любой). Станки
/// деревни — те же блоки (их ставит генерация деревни), поэтому свой
/// верстак работает так же, как деревенский. `where` — середина
/// найденного станка: оттуда звучит работа у него.
StationType detectNearbyStation(world::ChunkManager& world,
                                const glm::vec3& pos, f32 radius,
                                StationType only = StationType::None,
                                glm::vec3* where = nullptr);

/// Какой станок этот блок (None — не станок).
StationType stationOfBlock(u16 blockId);
/// Блок станка: WORKBENCH, ANVIL, ALCHEMY_TABLE; None — AIR.
u16 stationBlock(StationType t);

} // namespace crafting
