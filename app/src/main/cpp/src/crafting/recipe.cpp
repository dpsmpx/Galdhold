/**
 * @file recipe.cpp
 * @brief Крафт: рецепты, станции, проверка требований.
 */
#include "recipe.h"
#include "../config/localization.h"
#include "../core/log.h"
#include "../items/item_def.h"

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

RecipeRegistry::RecipeRegistry() {
    recipes_.reserve(64);

    auto add = [&](const char* name, StationType st,
                   u16 level, bool needsMaster,
                   std::vector<RecipeIngredient> inputs,
                   u16 outItem, u16 outCount)
    {
        Recipe r;
        r.id = (u16)recipes_.size() + 1;
        r.name = name;
        r.station = st;
        r.requiredLevel = level;
        r.requiresCraftMaster = needsMaster;
        r.inputs = std::move(inputs);
        r.output.itemId = outItem;
        r.output.count  = outCount;
        recipes_.push_back(std::move(r));
    };
    // Чем работают над последним добавленным рецептом.
    auto withTool = [&](world::Tool tool, u8 tier) {
        recipes_.back().tool     = tool;
        recipes_.back().toolTier = tier;
    };

    // ============ None (крафт на ходу) ============
    //
    // Сюда идёт то, для чего довольно рук, костра и ножа из кремня:
    // первые инструменты, еда, простые вещи. Плавка, оружие и зелья
    // остаются за станками — иначе деревня перестанет быть нужна.
    //
    // Игра начинается с пустыми руками, и дорога от них к железу
    // обязана быть пройдена без единой покупки:
    //   листва → палки; щебень → кремень;
    //   палки + кремень → кремнёвый топорик и кирка;
    //   топорик → дерево; кирка → камень;
    //   камень + палки → каменная кирка → железная руда;
    //   руда → слитки у горна → железо.

    // ---- Дерево ----
    // Палки колют из полена топором. С кроны они и так падают, но
    // мастерской нужен ровный запас.
    add("Sticks", StationType::None, 1, false,
        { { ITEM_WOOD, 1 } },
        ITEM_STICK, 4);
    withTool(world::Tool::Axe, 1);

    // Доски тешут топором: из полена — две.
    add("Planks", StationType::None, 1, false,
        { { ITEM_WOOD, 1 } },
        ITEM_PLANK, 2);
    withTool(world::Tool::Axe, 1);

    // ---- Первые инструменты ----
    // Кремень на палке, примотанный лыком из листвы.
    add("Flint Hatchet", StationType::None, 1, false,
        { { ITEM_FLINT, 1 }, { ITEM_STICK, 2 }, { ITEM_LEAVES, 1 } },
        ITEM_FLINT_HATCHET, 1);
    add("Flint Pickaxe", StationType::None, 1, false,
        { { ITEM_FLINT, 2 }, { ITEM_STICK, 2 }, { ITEM_LEAVES, 1 } },
        ITEM_FLINT_PICKAXE, 1);
    // Лопату вытёсывают из доски.
    add("Wooden Shovel", StationType::None, 1, false,
        { { ITEM_PLANK, 1 }, { ITEM_STICK, 1 } },
        ITEM_WOODEN_SHOVEL, 1);
    withTool(world::Tool::Axe, 1);

    // Каменные — из того, что добыто кремнёвой киркой.
    add("Stone Pickaxe", StationType::None, 1, false,
        { { ITEM_STONE, 3 }, { ITEM_STICK, 2 } },
        ITEM_STONE_PICKAXE, 1);
    add("Stone Axe", StationType::None, 1, false,
        { { ITEM_STONE, 3 }, { ITEM_STICK, 2 } },
        ITEM_STONE_AXE, 1);
    add("Stone Shovel", StationType::None, 1, false,
        { { ITEM_STONE, 1 }, { ITEM_STICK, 2 } },
        ITEM_STONE_SHOVEL, 1);

    // ---- Свет ----
    // Лучина: полено колют топором на щепу — четыре факела. Без
    // крафта на ходу факел бесполезен: темнота застаёт в пещере, а не
    // в деревне.
    add("Torches", StationType::None, 1, false,
        { { ITEM_WOOD, 1 } },
        ITEM_TORCH, 4);
    withTool(world::Tool::Axe, 1);

    // ---- Верстак ----
    // Свой верстак — из досок, и тешут его на месте топором. Кузница и
    // алхимия собираются уже на нём (раздел Workbench ниже).
    add("Workbench", StationType::None, 1, false,
        { { ITEM_PLANK, 6 }, { ITEM_STICK, 2 } },
        ITEM_WORKBENCH, 1);
    withTool(world::Tool::Axe, 1);

    // ---- Еда и простые вещи ----
    // Мясо на костре. Полено — дрова.
    add("Cooked Meat", StationType::None, 1, false,
        { { ITEM_MEAT_RAW, 1 }, { ITEM_WOOD, 1 } },
        ITEM_MEAT_COOKED, 1);

    // Полосы ткани из кожи. Ткань нужна зельям, а выпадает она редко
    // и не оттуда, откуда кожа.
    add("Cloth Strips", StationType::None, 1, false,
        { { ITEM_LEATHER, 1 } },
        ITEM_CLOTH, 2);

    // Батут: кожа на полотно, палки на раму. Кидается под ноги и
    // подбрасывает — им перепрыгивают монстра и разгоняются.
    add("Trampoline", StationType::None, 1, false,
        { { ITEM_LEATHER, 2 }, { ITEM_STICK, 4 } },
        ITEM_TRAMPOLINE, 1);

    // Хлеба из дерева и листвы больше нет: зерна в мире нет, и
    // «лепёшка из полена» была единственным рецептом без смысла.
    // Хлеб продают торговцы.

    // ============ Workbench ============
    //
    // Верстак — дерево и сборка: лук, арбалет, другие станки.

    // Лук — из цельного полена, тетива — жила из кожи. Первое
    // оружие дальнего боя и первое, за чем идут к верстаку: уровня
    // для него не нужно.
    add("Hunting Bow", StationType::Workbench, 1, false,
        { { ITEM_WOOD, 2 }, { ITEM_LEATHER, 2 } },
        ITEM_HUNTING_BOW, 1);

    // Арбалет: ложе из досок, дуга и замок — железо.
    add("Heavy Crossbow", StationType::Workbench, 5, false,
        { { ITEM_IRON_INGOT, 3 }, { ITEM_PLANK, 3 }, { ITEM_LEATHER, 2 } },
        ITEM_HEAVY_CROSSBOW, 1);

    // Другие станки. Наковальня с горном — из камня и руды, без
    // слитков: плавить слитки она и нужна, и мир, где до деревни
    // далеко, больше не застревает на камне.
    add("Anvil and Forge", StationType::Workbench, 1, false,
        { { ITEM_STONE, 12 }, { ITEM_IRON_ORE, 3 }, { ITEM_WOOD, 2 } },
        ITEM_ANVIL, 1);
    withTool(world::Tool::Pickaxe, 2);
    add("Alchemy Table", StationType::Workbench, 2, false,
        { { ITEM_PLANK, 4 }, { ITEM_SAND, 3 }, { ITEM_LEAVES, 2 } },
        ITEM_ALCHEMY_TABLE, 1);

    // Кожаная броня: шьют на верстаке, ткань — на подкладку и завязки.
    // Первая защита, до которой доходят без железа: кожа падает со
    // зверя, которого бьют ещё кремнёвым топориком.
    add("Leather Cap", StationType::Workbench, 1, false,
        { { ITEM_LEATHER, 3 }, { ITEM_CLOTH, 1 } },
        ITEM_LEATHER_CAP, 1);
    add("Leather Tunic", StationType::Workbench, 2, false,
        { { ITEM_LEATHER, 6 }, { ITEM_CLOTH, 2 } },
        ITEM_LEATHER_TUNIC, 1);
    add("Leather Pants", StationType::Workbench, 2, false,
        { { ITEM_LEATHER, 5 }, { ITEM_CLOTH, 1 } },
        ITEM_LEATHER_PANTS, 1);
    add("Leather Boots", StationType::Workbench, 1, false,
        { { ITEM_LEATHER, 3 }, { ITEM_CLOTH, 1 } },
        ITEM_LEATHER_BOOTS, 1);

    // ============ Anvil ============
    //
    // Кузница: у наковальни стоит горн. Металл плавят и куют в одном
    // месте — плавка на верстаке была столярной работой с огнём.

    // Плавка: две руды на слиток, полено — топливо.
    add("Smelt Iron Ingot", StationType::Anvil, 1, false,
        { { ITEM_IRON_ORE, 2 }, { ITEM_WOOD, 1 } },
        ITEM_IRON_INGOT, 1);
    add("Smelt Gold Ingot", StationType::Anvil, 3, false,
        { { ITEM_GOLD_ORE, 2 }, { ITEM_WOOD, 1 } },
        ITEM_GOLD_INGOT, 1);

    // Инструменты: железо на рабочую часть, палки на рукоять.
    add("Iron Pickaxe", StationType::Anvil, 1, false,
        { { ITEM_IRON_INGOT, 3 }, { ITEM_STICK, 2 } },
        ITEM_IRON_PICKAXE, 1);
    add("Iron Shovel", StationType::Anvil, 1, false,
        { { ITEM_IRON_INGOT, 1 }, { ITEM_STICK, 2 } },
        ITEM_IRON_SHOVEL, 1);

    // Оружие. Металла — сколько в клинке: у меча длинный, у кинжала
    // короткий; у копья наконечник, а остальное — древко.
    add("Iron Sword", StationType::Anvil, 2, false,
        { { ITEM_IRON_INGOT, 3 }, { ITEM_STICK, 1 } },
        ITEM_IRON_SWORD, 1);
    add("Iron Axe", StationType::Anvil, 2, false,
        { { ITEM_IRON_INGOT, 3 }, { ITEM_STICK, 2 } },
        ITEM_IRON_AXE, 1);
    add("Iron Spear", StationType::Anvil, 3, false,
        { { ITEM_IRON_INGOT, 2 }, { ITEM_STICK, 3 } },
        ITEM_IRON_SPEAR, 1);
    add("Iron Dagger", StationType::Anvil, 2, false,
        { { ITEM_IRON_INGOT, 1 }, { ITEM_STICK, 1 } },
        ITEM_IRON_DAGGER, 1);

    // Метательные ножи — четвёркой из слитка.
    add("Throwing Knives", StationType::Anvil, 2, false,
        { { ITEM_IRON_INGOT, 1 }, { ITEM_STICK, 1 } },
        ITEM_THROWING_KNIFE, 4);

    // Сюрикены — тоже четвёркой. Железо куют у наковальни, а не на
    // коленке: слиток в поле не согнёшь.
    add("Shuriken", StationType::Anvil, 1, false,
        { { ITEM_IRON_INGOT, 1 } },
        ITEM_SHURIKEN, 4);

    // Железная броня: пластины на кожаной основе — кожа держит их на
    // теле. Уровень выше, чем у меча: доспех стоит полдюжины слитков.
    add("Iron Helmet", StationType::Anvil, 3, false,
        { { ITEM_IRON_INGOT, 3 }, { ITEM_LEATHER, 1 } },
        ITEM_IRON_HELMET, 1);
    add("Iron Chestplate", StationType::Anvil, 4, false,
        { { ITEM_IRON_INGOT, 6 }, { ITEM_LEATHER, 2 } },
        ITEM_IRON_CHESTPLATE, 1);
    add("Iron Greaves", StationType::Anvil, 4, false,
        { { ITEM_IRON_INGOT, 5 }, { ITEM_LEATHER, 1 } },
        ITEM_IRON_GREAVES, 1);
    add("Iron Boots", StationType::Anvil, 3, false,
        { { ITEM_IRON_INGOT, 3 }, { ITEM_LEATHER, 1 } },
        ITEM_IRON_BOOTS, 1);

    // Кольцо — из золотых слитков: руду для них отбивает только
    // железная кирка, и выплавить их можно лишь с третьего уровня.
    add("Gold Ring", StationType::Anvil, 4, false,
        { { ITEM_GOLD_INGOT, 2 } },
        ITEM_GOLD_RING, 1);

    // Посохи и браслет — золото и мастерство (Wis_CraftMaster).
    add("Fire Staff", StationType::Anvil, 6, true,
        { { ITEM_GOLD_INGOT, 3 }, { ITEM_WOOD, 2 }, { ITEM_IRON_INGOT, 1 } },
        ITEM_FIRE_STAFF, 1);
    add("Frost Wand", StationType::Anvil, 6, true,
        { { ITEM_GOLD_INGOT, 3 }, { ITEM_ICE, 5 }, { ITEM_IRON_INGOT, 1 } },
        ITEM_FROST_WAND, 1);
    add("Arcane Bracelet", StationType::Anvil, 8, true,
        { { ITEM_GOLD_INGOT, 5 }, { ITEM_ICE, 4 }, { ITEM_LEATHER, 3 } },
        ITEM_ARCANE_BRACELET, 1);

    // ============ Alchemy ============
    //
    // Зелья — из трав и того, что даёт тварь. Дерево в склянку не
    // идёт: полено в зелье здоровья и маны было единственным
    // «ингредиентом», которому там неоткуда взяться.

    // Отвар: листва — травы, яблоко — сладость и сила.
    add("Health Potion", StationType::Alchemy, 1, false,
        { { ITEM_APPLE, 1 }, { ITEM_LEAVES, 2 } },
        ITEM_POTION_HEALTH_SMALL, 1);
    add("Greater Health Potion", StationType::Alchemy, 4, false,
        { { ITEM_POTION_HEALTH_SMALL, 2 }, { ITEM_GOLD_ORE, 1 } },
        ITEM_POTION_HEALTH_LARGE, 1);

    // Мана: травы и костяная мука.
    add("Mana Potion", StationType::Alchemy, 1, false,
        { { ITEM_LEAVES, 3 }, { ITEM_BONE, 1 } },
        ITEM_POTION_MANA_SMALL, 1);
    add("Greater Mana Potion", StationType::Alchemy, 4, false,
        { { ITEM_POTION_MANA_SMALL, 2 }, { ITEM_GOLD_ORE, 1 } },
        ITEM_POTION_MANA_LARGE, 1);

    // Выносливость: крепкий мясной отвар с травами.
    add("Stamina Potion", StationType::Alchemy, 2, false,
        { { ITEM_MEAT_RAW, 1 }, { ITEM_LEAVES, 2 } },
        ITEM_POTION_STAMINA, 1);

    add("Elixir of Strength", StationType::Alchemy, 5, false,
        { { ITEM_IRON_INGOT, 1 }, { ITEM_MEAT_RAW, 3 }, { ITEM_BONE, 2 } },
        ITEM_ELIXIR_STRENGTH, 1);
    add("Elixir of Agility", StationType::Alchemy, 5, false,
        { { ITEM_LEATHER, 2 }, { ITEM_LEAVES, 3 }, { ITEM_BONE, 2 } },
        ITEM_ELIXIR_AGILITY, 1);
    add("Elixir of Intellect", StationType::Alchemy, 5, false,
        { { ITEM_GOLD_INGOT, 1 }, { ITEM_LEAVES, 4 }, { ITEM_BONE, 2 } },
        ITEM_ELIXIR_INTELLECT, 1);
    add("Elixir of Endurance", StationType::Alchemy, 5, false,
        { { ITEM_IRON_INGOT, 1 }, { ITEM_LEATHER, 2 }, { ITEM_BONE, 3 } },
        ITEM_ELIXIR_ENDURANCE, 1);

    // Оберег: кость на шнурке, заговорённая на столе алхимика. Не
    // зелье, но делается там же — чары варят, а не куют.
    add("Bone Amulet", StationType::Alchemy, 3, false,
        { { ITEM_BONE, 4 }, { ITEM_CLOTH, 1 }, { ITEM_GOLD_ORE, 1 } },
        ITEM_BONE_AMULET, 1);

    // Elixir of Oblivion — сердце хозяина подземелья, золото и зелень.
    add("Elixir of Oblivion", StationType::Alchemy, 1, false,
        { { ITEM_DEEP_HEART, 1 }, { ITEM_GOLD_INGOT, 2 }, { ITEM_LEAVES, 4 } },
        ITEM_ELIXIR_OBLIVION, 1);

    LOGI("RecipeRegistry: %zu рецептов", recipes_.size());
}

const RecipeRegistry& RecipeRegistry::instance() {
    static RecipeRegistry r;
    return r;
}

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

std::vector<const Recipe*> RecipeRegistry::findByStation(StationType s) const {
    std::vector<const Recipe*> out;
    for (const auto& r : recipes_) {
        if (r.station == s) out.push_back(&r);
    }
    return out;
}

} // namespace crafting
