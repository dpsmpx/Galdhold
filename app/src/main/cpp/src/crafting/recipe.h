/**
 * @file recipe.h
 * @brief Крафт: рецепты, станции, проверка требований.
 */
#pragma once
#include "../core/types.h"
#include "../items/item_stack.h"
#include <string>
#include <vector>

namespace platform { class Assets; }
namespace data { class Errors; }

namespace crafting {

/// Тип станции, необходимой для рецепта.
///   None      — крафт доступен в любом месте (базовые вещи).
///   Workbench — верстак (дерево + инструменты).
///   Anvil     — наковальня (металл, оружие).
///   Alchemy   — алхимический стол (зелья).
enum class StationType : u8 {
    None = 0,
    Workbench,
    Anvil,
    Alchemy,
    Count
};

/// Название станции крафта: верстак, наковальня, алхимический стол.
const char* stationName(StationType t);

/// Один ингредиент рецепта: конкретный itemId + количество.
struct RecipeIngredient {
    u16 itemId = 0;
    u16 count  = 1;
};

/// Рецепт: вход → выход.
///
///   - output всегда имеет count = 1..N
///   - станция определяется stationType
///   - requiredLevel — минимальный уровень игрока
///   - unlockNode — узел дерева (Wis_CraftMaster), если требуется
///   - tool/toolTier — инструмент, которым работают: он не тратится,
///     а изнашивается (доски тешут топором)
/// Что делают руками — от этого звук работы (ROADMAP 3.3.8): у рецепта
/// без станка и у починки. Станок звучит своим станком. Поле `work`
/// в content/recipes.toml, имена — по порядку.
enum class Work : u8 {
    Knap = 0,   ///< оббить кремень или камень — первые инструменты
    Hew,        ///< тесать дерево: палки, доски, рукояти
    Roast,      ///< жарить на огне
    Bind,       ///< вязать: волокно, ленты, бинт
    Whet,       ///< точить сталь бруском
    Stitch,     ///< латать кожу шилом и нитью
    Plane,      ///< строгать и подгонять дерево
    Count
};

struct Recipe {
    u16 id = 0;
    const char* name = nullptr;

    StationType station = StationType::None;
    u16         requiredLevel = 1;
    bool        requiresCraftMaster = false;   // узел Wis_CraftMaster >= 1

    std::vector<RecipeIngredient> inputs;
    items::ItemStack              output;

    /// Чем работают. Инструмент нужен при себе — в сумке или в руке —
    /// и не ниже ступени toolTier; за изделие он изнашивается на одну
    /// единицу, как за добытый блок.
    world::Tool tool     = world::Tool::None;
    u8          toolTier = 0;
    /// Работа руками (рецепт без станка) — её и слышно.
    Work        work     = Work::Knap;
};

/// Как чинят предмет — запись [[repair]] из content/recipes.toml.
struct RepairRule {
    u16         material = 0;     ///< чем; ITEM_NONE — не чинится
    u16         fullCost = 0;     ///< сколько на починку совсем сломанного
    StationType station  = StationType::None;
    /// Как латают — её и слышно: сталь точат, кожу шьют, дерево строгают.
    Work        work     = Work::Whet;
};

/// Реестр рецептов. Рецепты — из файла content/recipes.toml
/// (DECISIONS Р8); номер рецепта — его место в файле, с единицы.
/// Там же — чем чинят: то же ремесло решает, из чего делать и чем
/// латать.
class RecipeRegistry {
public:
    static const RecipeRegistry& instance();

    /// Прочитать content/recipes.toml. Звать после предметов: рецепт
    /// называет их ключами. Файл заменяет всё прежнее.
    static bool load(const platform::Assets& assets, data::Errors& err);
    /// Добавить рецепт кодом — для генераторов; номер — следующий.
    static u16 define(Recipe r, std::string name);

    const Recipe& get(u16 id) const;
    usize count() const { return recipes_.size(); }

    const std::vector<Recipe>& all() const { return recipes_; }

    /// ---- Поиск по выходному предмету ----
    /// Возвращает список рецептов, у которых output.itemId == itemId.
    std::vector<const Recipe*> findByOutput(u16 itemId) const;

    /// ---- Поиск по станции ----
    std::vector<const Recipe*> findByStation(StationType s) const;

    /// Как чинят предмет; не чинится — material == ITEM_NONE.
    const RepairRule& repairFor(u16 itemId) const;

private:
    RecipeRegistry() = default;
    static RecipeRegistry& mutableInstance();
    /// Имена живут здесь, у рецепта — указатель. Перестроить после
    /// каждого изменения: строки в векторе переезжают.
    void relinkNames();

    std::vector<Recipe> recipes_;
    std::vector<std::string> names_;
    /// По номеру предмета; пусто — ни одной записи [[repair]].
    std::vector<RepairRule> repairs_;
    Recipe dummy_{};
    RepairRule noRepair_{};
};

inline const RecipeRegistry& recipes() { return RecipeRegistry::instance(); }

} // namespace crafting
