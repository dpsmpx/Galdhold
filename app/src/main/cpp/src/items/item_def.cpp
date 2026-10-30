/**
 * @file item_def.cpp
 * @brief Предметы: реестр, описания — из content/items.toml.
 */
#include "item_def.h"
#include "../config/localization.h"
#include "../core/log.h"
#include "../data/toml.h"
#include <string>
#include <string_view>
#include <utility>

namespace items {

namespace {
constexpr u32 rarityColorValue(ItemRarity r) {
    switch (r) {
        case ItemRarity::Common:    return 0xCCCCCCFF;
        case ItemRarity::Uncommon:  return 0x60D060FF;
        case ItemRarity::Rare:      return 0x4090FFFF;
        case ItemRarity::Epic:      return 0xB060FFFF;
        case ItemRarity::Legendary: return 0xFFB040FF;
        default:                    return 0xFFFFFFFF;
    }
}
}

namespace {

/// Ключи предметов — разделы content/items.toml.
struct ItemKey { u16 id; const char* key; };
constexpr ItemKey KEYS[] = {
    { ITEM_STONE, "stone" },
    { ITEM_DIRT, "dirt" },
    { ITEM_GRASS, "grass" },
    { ITEM_SAND, "sand" },
    { ITEM_WOOD, "wood" },
    { ITEM_LEAVES, "leaves" },
    { ITEM_SNOW, "snow" },
    { ITEM_ICE, "ice" },
    { ITEM_IRON_ORE, "iron_ore" },
    { ITEM_GOLD_ORE, "gold_ore" },
    { ITEM_CACTUS, "cactus" },
    { ITEM_BRICK, "brick" },
    { ITEM_DRY_GRASS, "dry_grass" },
    { ITEM_DUNGEON_BRICK, "dungeon_brick" },
    { ITEM_MOSSY_BRICK, "mossy_brick" },
    { ITEM_BASALT, "basalt" },
    { ITEM_THATCH, "thatch" },
    { ITEM_LANTERN, "lantern" },
    { ITEM_GLASS, "glass" },
    { ITEM_PROP_SACK, "prop_sack" },
    { ITEM_PROP_BUCKET, "prop_bucket" },
    { ITEM_PROP_BOOKS, "prop_books" },
    { ITEM_PROP_DISHES, "prop_dishes" },
    { ITEM_PROP_CANDLE, "prop_candle" },
    { ITEM_PROP_HERBS, "prop_herbs" },
    { ITEM_PROP_SHEAF, "prop_sheaf" },
    { ITEM_PROP_ORE_BASKET, "prop_ore_basket" },
    { ITEM_PROP_PELTS, "prop_pelts" },
    { ITEM_PROP_CHAIN, "prop_chain" },
    { ITEM_TORCH, "torch" },
    { ITEM_PLANK, "plank" },
    { ITEM_WORKBENCH, "workbench" },
    { ITEM_ANVIL, "anvil" },
    { ITEM_ALCHEMY_TABLE, "alchemy_table" },
    { ITEM_ENCHANT_ALTAR, "enchant_altar" },
    { ITEM_IRON_INGOT, "iron_ingot" },
    { ITEM_GOLD_INGOT, "gold_ingot" },
    { ITEM_LEATHER, "leather" },
    { ITEM_BONE, "bone" },
    { ITEM_CLOTH, "cloth" },
    { ITEM_DEEP_HEART, "deep_heart" },
    { ITEM_STICK, "stick" },
    { ITEM_FLINT, "flint" },
    { ITEM_FIBER, "fiber" },
    { ITEM_TWINE, "twine" },
    { ITEM_FLOWER_RED, "flower_red" },
    { ITEM_FLOWER_YELLOW, "flower_yellow" },
    { ITEM_FLOWER_WHITE, "flower_white" },
    { ITEM_FLOWER_VIOLET, "flower_violet" },
    { ITEM_FLINT_HATCHET, "flint_hatchet" },
    { ITEM_FLINT_PICKAXE, "flint_pickaxe" },
    { ITEM_WOODEN_SHOVEL, "wooden_shovel" },
    { ITEM_STONE_PICKAXE, "stone_pickaxe" },
    { ITEM_STONE_AXE, "stone_axe" },
    { ITEM_STONE_SHOVEL, "stone_shovel" },
    { ITEM_IRON_PICKAXE, "iron_pickaxe" },
    { ITEM_IRON_SHOVEL, "iron_shovel" },
    { ITEM_GUST_SEAL, "gust_seal" },
    { ITEM_IRON_DART, "iron_dart" },
    { ITEM_IRON_SWORD, "iron_sword" },
    { ITEM_IRON_AXE, "iron_axe" },
    { ITEM_IRON_SPEAR, "iron_spear" },
    { ITEM_IRON_DAGGER, "iron_dagger" },
    { ITEM_HUNTING_BOW, "hunting_bow" },
    { ITEM_HEAVY_CROSSBOW, "heavy_crossbow" },
    { ITEM_THROWING_KNIFE, "throwing_knife" },
    { ITEM_FIRE_STAFF, "fire_staff" },
    { ITEM_FROST_WAND, "frost_wand" },
    { ITEM_ARCANE_BRACER, "arcane_bracer" },
    { ITEM_LEATHER_CAP, "leather_cap" },
    { ITEM_LEATHER_TUNIC, "leather_tunic" },
    { ITEM_LEATHER_PANTS, "leather_pants" },
    { ITEM_LEATHER_BOOTS, "leather_boots" },
    { ITEM_IRON_HELMET, "iron_helmet" },
    { ITEM_IRON_CHESTPLATE, "iron_chestplate" },
    { ITEM_IRON_GREAVES, "iron_greaves" },
    { ITEM_IRON_BOOTS, "iron_boots" },
    { ITEM_GOLD_RING, "gold_ring" },
    { ITEM_BONE_AMULET, "bone_amulet" },
    { ITEM_HOLLOW_BELL, "hollow_bell" },
    { ITEM_KEEPER_LANTERN, "keeper_lantern" },
    { ITEM_HUNTER_KNIFE, "hunter_knife" },
    { ITEM_RUNE_ICE_NEEDLES, "rune_ice_needles" },
    { ITEM_RUNE_FLAME, "rune_flame" },
    { ITEM_POTION_HEALTH_SMALL, "potion_health_small" },
    { ITEM_POTION_HEALTH_LARGE, "potion_health_large" },
    { ITEM_POTION_MANA_SMALL, "potion_mana_small" },
    { ITEM_POTION_MANA_LARGE, "potion_mana_large" },
    { ITEM_POTION_STAMINA, "potion_stamina" },
    { ITEM_ELIXIR_STRENGTH, "elixir_strength" },
    { ITEM_ELIXIR_AGILITY, "elixir_agility" },
    { ITEM_ELIXIR_INTELLECT, "elixir_intellect" },
    { ITEM_ELIXIR_ENDURANCE, "elixir_endurance" },
    { ITEM_ELIXIR_OBLIVION, "elixir_oblivion" },
    { ITEM_BANDAGE, "bandage" },
    { ITEM_BREAD, "bread" },
    { ITEM_MEAT_RAW, "meat_raw" },
    { ITEM_MEAT_COOKED, "meat_cooked" },
    { ITEM_APPLE, "apple" },
    { ITEM_BERRY_RED, "berry_red" },
    { ITEM_BERRY_BLUE, "berry_blue" },
    { ITEM_BERRY_YELLOW, "berry_yellow" },
    { ITEM_RECIPE_BOOK, "recipe_book" },
    { ITEM_GUIDE_BOOK, "guide_book" },
    { ITEM_GOLD_COIN, "gold_coin" },
};
constexpr usize KEY_COUNT = sizeof(KEYS) / sizeof(KEYS[0]);

ItemDef readItem(data::Table& t, std::string& name, data::Errors& err) {
    ItemDef d{};
    name = t.string("name", err);
    d.description = "";
    d.category = (ItemCategory)t.choice(
        "kind",
        { "block", "weapon", "tool", "potion", "material", "food", "key", "currency",
          "throwable", "armor", "book" },
        (u32)ItemCategory::Material, err);
    if (!t.has("kind")) t.fail(err, "kind", "обязательное поле не задано");
    d.rarity = (ItemRarity)t.choice(
        "rarity", { "common", "uncommon", "rare", "epic", "legendary" },
        (u32)ItemRarity::Common, err);
    d.maxStack = (u16)t.integer("stack", 1, err);
    d.value    = (u32)t.integer("value", err);

    // Значок рисуется моделью предмета (items/item_models), у блока —
    // самим блоком в миниатюре.
    if (d.category == ItemCategory::Block) {
        const std::string b = t.string("block", err);
        d.payload.blockId = world::blockByKey(b);
        if (d.payload.blockId == world::AIR && !b.empty())
            t.fail(err, "block", "«" + b + "» — такого блока нет");
    }
    if (d.category == ItemCategory::Weapon) {
        const std::string w = t.string("weapon", err);
        d.payload.weaponId = combat::weaponByName(w);
        if (d.payload.weaponId == combat::WEAPON_NONE && !w.empty())
            t.fail(err, "weapon", "«" + w + "» — такого оружия в реестре нет");
    }

    d.toolKind = (world::Tool)t.choice("tool", { "none", "pickaxe", "axe", "shovel" },
                                       (u32)world::Tool::None, err);
    d.toolTier = (u8)t.integer("tier", 0, err);
    if (d.toolKind != world::Tool::None && (d.toolTier < 1 || d.toolTier > 3))
        t.fail(err, "tier", "ступень инструмента — от 1 до 3");
    d.maxDurability = (u16)t.integer("durability", 0, err);

    d.equipSlot = (EquipSlot)t.choice(
        "slot", { "none", "head", "chest", "legs", "feet", "ring", "amulet", "belt" },
        (u32)EquipSlot::None, err);
    if ((d.category == ItemCategory::Armor) != (d.equipSlot != EquipSlot::None))
        t.fail(err, "slot", "место на теле есть у экипировки, и только у неё");
    d.equip.physical  = t.number("physical", 0.f, err);
    d.equip.magic     = t.number("magic", 0.f, err);
    d.equip.crit      = t.number("crit", 0.f, err);
    d.equip.dodge     = t.number("dodge", 0.f, err);
    d.equip.maxHealth = t.number("max_health", 0.f, err);
    d.equip.manaRegen = t.number("mana_regen", 0.f, err);
    d.equip.resonanceHold = t.number("resonance_hold", 0.f, err);
    if (d.equip.resonanceHold < 0.f || d.equip.resonanceHold > 10.f)
        t.fail(err, "resonance_hold", "от 0 до 10 секунд");
    if (t.has("light")) {
        const std::string lb = t.string("light", err);
        d.lightBlock = world::blockByKey(lb);
        if (d.lightBlock == world::AIR || !world::blocks().get(d.lightBlock).emitsLight)
            t.fail(err, "light", "«" + lb + "» — не светящийся блок");
        if (d.equipSlot == EquipSlot::None)
            t.fail(err, "light", "светит надетое — нужно место на теле (slot)");
    }

    d.restoreHealth  = t.number("heal", 0.f, err);
    d.restoreMana    = t.number("mana", 0.f, err);
    d.restoreStamina = t.number("stamina", 0.f, err);
    d.buffAttr = (BuffAttr)t.choice(
        "buff", { "none", "strength", "agility", "intelligence", "endurance" },
        (u32)BuffAttr::None, err);
    d.buffAmount     = (i32)t.integer("buff_amount", 0, err);
    d.effectDuration = t.number("duration", 0.f, err);
    d.throwKind = (ThrowKind)t.choice("throw", { "none", "gust_seal", "dart" },
                                      (u32)ThrowKind::None, err);
    if ((d.category == ItemCategory::Throwable) != (d.throwKind != ThrowKind::None))
        t.fail(err, "throw", "что выйдет из брошенного, говорит метательное, и только оно");

    d.bound             = t.boolean("bound", false, err);
    d.forgetsAttributes = t.boolean("forgets_attributes", false, err);

    if (d.maxStack < 1) t.fail(err, "stack", "в ячейке хотя бы одна штука");
    if (d.maxDurability > 0 && d.maxStack != 1)
        t.fail(err, "durability", "изнашиваемое не складывается в стопку");
    return d;
}

} // namespace

ItemRegistry& ItemRegistry::mutableInstance() {
    static ItemRegistry r;
    return r;
}

void ItemRegistry::define(u16 id, const ItemDef& def, std::string name) {
    if (id == ITEM_NONE || id >= ITEM_MAX_DEFS) return;
    ItemRegistry& r = mutableInstance();
    r.names_[id] = std::move(name);
    r.defs_[id] = def;
    r.defs_[id].name = r.names_[id].c_str();
    if (def.category == ItemCategory::Block && def.payload.blockId < world::BLOCK_COUNT)
        r.blockToItem_[def.payload.blockId] = id;
}

bool ItemRegistry::load(const platform::Assets& assets, data::Errors& err) {
    const usize before = err.count();
    data::Document doc;
    if (!doc.load(assets, "content/items.toml", err)) return false;
    data::Table root = doc.root();

    // Файл заменяет всё прежнее: перечитанный реестр не хранит
    // предметов, которых в файле больше нет.
    ItemRegistry& r = mutableInstance();
    for (u16 i = 0; i < ITEM_MAX_DEFS; ++i) {
        r.defs_[i] = ItemDef{};
        r.names_[i].clear();
        r.stories_[i].clear();
        r.abouts_[i].clear();
    }
    for (u16& b : r.blockToItem_) b = ITEM_NONE;

    bool described[KEY_COUNT] = {};
    for (const std::string& k : root.keys()) {
        usize at = KEY_COUNT;
        for (usize i = 0; i < KEY_COUNT; ++i)
            if (k == KEYS[i].key) { at = i; break; }
        data::Table t = root.table(k, err);
        if (at == KEY_COUNT) {
            root.fail(err, k, "такого предмета нет в items::ItemId");
            continue;
        }
        if (!t.valid()) continue;
        std::string name;
        const ItemDef d = readItem(t, name, err);
        // Добыча блока даёт один предмет: второй предмет того же блока
        // молча перебил бы первый.
        if (d.category == ItemCategory::Block && d.payload.blockId != world::AIR &&
            r.blockToItem_[d.payload.blockId] != ITEM_NONE)
            t.fail(err, "block", "этот блок уже даёт другой предмет");
        define(KEYS[at].id, d, std::move(name));
        // История предмета (предметы с историей, ROADMAP 3.2.10, Q8):
        // короткие строки через перевод строки — их и показывает
        // карточка предмета, и переводит словарь целиком.
        r.stories_[KEYS[at].id] = t.string("story", "", err);
        r.defs_[KEYS[at].id].description = r.stories_[KEYS[at].id].c_str();
        // Что это за вещь — одной фразой: у каждого предмета (ROADMAP
        // 3.3.2, решение автора 28 октября 2026).
        r.abouts_[KEYS[at].id] = t.string("about", err);
        r.defs_[KEYS[at].id].about = r.abouts_[KEYS[at].id].c_str();
        // В рецептах — наравне с другим предметом (ROADMAP 3.5.9).
        if (t.has("craft_as")) {
            const std::string as = t.string("craft_as", err);
            const u16 to = itemByKey(as);
            if (to == ITEM_NONE)
                t.fail(err, "craft_as", "«" + as + "» — такого предмета нет");
            else if (to == KEYS[at].id)
                t.fail(err, "craft_as", "предмет идёт за самого себя и так");
            else
                r.defs_[KEYS[at].id].craftAs = to;
        }
        // Блоки без своего предмета: щебень рассыпается кремнём,
        // ствол рубится древесиной.
        for (const std::string& b : t.strings("also_from", err)) {
            const u16 block = world::blockByKey(b);
            if (block == world::AIR) {
                t.fail(err, "also_from", "«" + b + "» — такого блока нет");
            } else if (r.blockToItem_[block] != ITEM_NONE) {
                t.fail(err, "also_from", "блок «" + b + "» уже даёт другой предмет");
            } else {
                r.blockToItem_[block] = KEYS[at].id;
            }
        }
        t.finish(err);
        described[at] = true;
    }
    for (usize i = 0; i < KEY_COUNT; ++i)
        if (!described[i])
            err.add(doc.name() + ": предмет [" + KEYS[i].key + "] не описан");
    // Цепочек нет: иначе «за что идёт» пришлось бы искать вглубь, и
    // круг из двух предметов шёл бы сам за себя.
    for (usize i = 0; i < KEY_COUNT; ++i) {
        const u16 to = r.defs_[KEYS[i].id].craftAs;
        if (to != ITEM_NONE && r.defs_[to].craftAs != ITEM_NONE)
            err.add(doc.name() + ": [" + KEYS[i].key + "] craft_as: «" + itemKey(to) +
                    "» сам идёт за другой предмет — цепочек нет");
    }

    const bool ok = err.count() == before;
    LOGI("ItemRegistry: из %s — %zu предметов%s", doc.name().c_str(), KEY_COUNT,
         ok ? "" : ", с ошибками");
    return ok;
}

const ItemRegistry& ItemRegistry::instance() { return mutableInstance(); }

u16 itemByKey(std::string_view key) {
    for (const ItemKey& k : KEYS)
        if (key == k.key) return k.id;
    return ITEM_NONE;
}

const char* itemKey(u16 id) {
    for (const ItemKey& k : KEYS)
        if (k.id == id) return k.key;
    return "";
}

const char* ItemRegistry::name(u16 id) const {
    return config::tr(get(id).name);
}

const ItemDef& ItemRegistry::get(u16 id) const {
    if (id >= ITEM_MAX_DEFS) return defs_[ITEM_NONE];
    return defs_[id];
}

u16 ItemRegistry::blockToItem(u16 blockId) const {
    if (blockId >= world::BLOCK_COUNT) return ITEM_NONE;
    return blockToItem_[blockId];
}

u16 ItemRegistry::itemForWeapon(u16 weaponId) const {
    if (weaponId == 0) return ITEM_NONE;
    for (u16 id = 1; id < ITEM_MAX_DEFS; ++id) {
        const ItemDef& d = defs_[id];
        if (d.name && d.category == ItemCategory::Weapon &&
            d.payload.weaponId == weaponId) return id;
    }
    return ITEM_NONE;
}

f32 toolSpeed(u8 tier) {
    switch (tier) {
        case 0:  return 1.f;
        case 1:  return 2.f;
        case 2:  return 3.f;
        default: return 5.f;
    }
}

const char* rarityName(ItemRarity r) {
    switch (r) {
        case ItemRarity::Common:    return config::tr("Common");
        case ItemRarity::Uncommon:  return config::tr("Uncommon");
        case ItemRarity::Rare:      return config::tr("Rare");
        case ItemRarity::Epic:      return config::tr("Epic");
        case ItemRarity::Legendary: return config::tr("Legendary");
        default:                    return "?";
    }
}

u32 rarityColor(ItemRarity r) {
    return rarityColorValue(r);
}

} // namespace items
