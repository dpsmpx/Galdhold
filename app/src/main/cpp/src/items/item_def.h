/**
 * @file item_def.h
 * @brief Предметы: определения, инвентарь, лут, подбор, использование.
 */
#pragma once
#include "../core/types.h"
#include "../world/block_types.h"
#include "../combat/weapon.h"
#include "../combat/enchantment.h"
#include <string>
#include <string_view>

namespace platform { class Assets; }
namespace data { class Errors; }

namespace items {

/// Категория предмета. Определяет, как UI его отображает
/// и как логика с ним обращается.
enum class ItemCategory : u8 {
    Block = 0,       // ставится в мир
    Weapon,          // экипируется как оружие
    Tool,            // кирка, топор, лопата: добыча блоков
    Potion,          // расходник
    Material,        // ресурс для крафта
    Food,            // восстанавливает HP/SP
    Key,             // открывает что-то
    Currency,        // золото и подобное
    Throwable,       // бросается перед собой: печать вихря, дротик
    Armor,           // надевается в ячейку экипировки: броня, кольцо, амулет
    Book,            // читается: прочитанная уходит в библиотеку (books/book.h)
    Count
};

/// Куда надевается предмет категории Armor. Ячейки — в сумке
/// (items::equipSlotIndex): четыре брони и два украшения.
enum class EquipSlot : u8 {
    None = 0,
    Head,
    Chest,
    Legs,
    Feet,
    Ring,
    Amulet,
    /// Пояс: то, что висит на нём, — фонарь смотрителя (ROADMAP 3.2.11).
    Belt,
};

/// Что даёт надетое. Складывается по всем ячейкам экипировки и
/// прибавляется к производным характеристикам (progression) поверх
/// атрибутов и Древа; сломанное не даёт ничего.
///
/// Защита — доля снимаемого урона, как damageResistPhysical у
/// производных: 0.06 — шесть процентов. Потолки у суммы те же, что у
/// Древа, — броня не делает неуязвимым.
struct EquipBonus {
    f32 physical  = 0.f;   ///< защита от оружия, когтей, падения камней
    f32 magic     = 0.f;   ///< защита от огня, холода, молнии, чар
    f32 crit      = 0.f;   ///< прибавка к шансу крита
    f32 dodge     = 0.f;   ///< прибавка к шансу уворота
    f32 maxHealth = 0.f;   ///< прибавка к запасу здоровья
    f32 manaRegen = 0.f;   ///< маны в секунду сверх обычного
    /// Сколько секунд Резонанс держится после последнего удара сверх
    /// обычного, прежде чем угасать (ROADMAP 3.2.10: колокольчик Полого
    /// Владыки — предмет с историей, связанный с Резонансом).
    f32 resonanceHold = 0.f;

    EquipBonus& operator+=(const EquipBonus& o) {
        physical += o.physical; magic += o.magic; crit += o.crit;
        dodge += o.dodge; maxHealth += o.maxHealth; manaRegen += o.manaRegen;
        resonanceHold += o.resonanceHold;
        return *this;
    }
};

/// Редкость. Определяет цвет иконки в UI и вес в дропе.
enum class ItemRarity : u8 {
    Common = 0,
    Uncommon,
    Rare,
    Epic,
    Legendary,
    Count
};

/// Что происходит, когда предмет бросают.
enum class ThrowKind : u8 {
    None = 0,
    GustSeal,   ///< ложится печатью и подбрасывает наступившего порывом
    Dart,       ///< летит остриём вперёд и бьёт того, в кого попал
};

/// Какой атрибут поднимает эликсир на время своего действия.
enum class BuffAttr : u8 {
    None = 0,
    Strength,
    Agility,
    Intelligence,
    Endurance,
};

/// Одно определение предмета. Числа и свойства — из файла
/// content/items.toml (ItemRegistry::load).
struct ItemDef {
    const char*  name;
    const char*  description;
    /// Что это за вещь — одной фразой (поле about; английский текст —
    /// ключ перевода). Есть у каждого предмета (ROADMAP 3.3.2).
    const char*  about;
    ItemCategory category;
    ItemRarity   rarity;

    u16  maxStack;         // 1 для оружия/брони, 64 для блоков
    u32  value;            // базовая цена в золоте

    /// Ссылка на игровой объект — интерпретируется по категории
    union {
        u16 blockId;       // для Block
        u16 weaponId;      // для Weapon
        u16 effectId;      // для Potion / Food
    } payload{};

    /// За какой предмет он идёт в рецептах (`craft_as` в items.toml):
    /// застывшая лава — за камень, кладка подземелья — за кирпич
    /// (ROADMAP 3.5.9, ответ автора). ITEM_NONE — только за себя.
    /// Цепочек нет: тот, за кого идут, сам ни за кого не идёт.
    u16 craftAs = 0;

    /// Для Potion / Food — эффекты
    f32 restoreHealth  = 0.f;
    f32 restoreMana    = 0.f;
    f32 restoreStamina = 0.f;

    /// Временная прибавка к атрибуту и на сколько секунд.
    ///
    /// effectDuration лежало здесь с самого начала и не читал его
    /// никто, а четыре эликсира не восстанавливали ни здоровья, ни
    /// маны, ни выносливости: applyConsumable возвращал «эффекта
    /// нет», предмет даже не тратился. Четыре предмета в игре не
    /// делали ровно ничего.
    ///
    /// Какой атрибут — данные, а не разбор по номеру предмета:
    /// иначе таблица эликсиров жила бы в двух местах.
    /// Для Throwable — что из брошенного получится.
    ThrowKind throwKind = ThrowKind::None;

    BuffAttr buffAttr   = BuffAttr::None;
    i32      buffAmount = 0;
    f32 effectDuration = 0.f;

    /// Инструмент: чем он работает и какой ступени.
    ///
    /// Не только у категории Tool: железный топор — оружие, и он же
    /// рубит лес. Ступень — 1 кремень, 2 камень, 3 железо; во сколько
    /// раз она быстрее руки, решает toolSpeed().
    world::Tool toolKind = world::Tool::None;
    u8          toolTier = 0;

    /// Сколько работы предмет выдерживает до поломки: ударов,
    /// выстрелов, добытых блоков. 0 — не изнашивается (материалы,
    /// еда, руны).
    ///
    /// Сломанный предмет не исчезает: он лежит в сумке, пока его не
    /// починят (crafting::repairRuleFor), но работать им нельзя.
    u16 maxDurability = 0;

    /// Экипировка (категория Armor): куда надевается и что даёт.
    EquipSlot  equipSlot = EquipSlot::None;
    EquipBonus equip{};
    /// Надетое светит, как этот блок (world::blocks — цвет и сила его
    /// огня, render::wornLight); 0 — не светит. Фонарь
    /// смотрителя (ROADMAP 3.2.11).
    u16        lightBlock = 0;

    /// Привязан к навыку: выбросить или продать нельзя, появляется
    /// и уходит вместе с навыком. Так в сумке лежат руны заклинаний
    /// Древа — держать заклинание в руке больше нечем.
    bool bound = false;

    /// Выпитый — забывает всё вложенное в атрибуты и возвращает очки
    /// свободными (progression::forgetAttributes). Единственная
    /// дорога к другому распределению: кнопки «убавить» у вложенного
    /// очка нет.
    bool forgetsAttributes = false;
};

/// Предметы, на которые ссылается код. Описание каждого — раздел
/// content/items.toml с ключом-именем без ITEM_ строчными
/// (ITEM_IRON_SWORD — [iron_sword]), и файл обязан описать каждый
/// ровно один раз.
enum ItemId : u16 {
    ITEM_NONE = 0,

    // --- Материалы ---
    ITEM_STONE        = 1,
    ITEM_DIRT         = 2,
    ITEM_GRASS        = 3,
    ITEM_SAND         = 4,
    ITEM_WOOD         = 5,
    ITEM_LEAVES       = 6,
    ITEM_SNOW         = 7,
    ITEM_ICE          = 8,
    ITEM_IRON_ORE     = 9,
    ITEM_GOLD_ORE     = 10,
    ITEM_IRON_INGOT   = 11,
    ITEM_GOLD_INGOT   = 12,
    ITEM_LEATHER      = 13,
    ITEM_BONE         = 14,
    ITEM_CLOTH        = 15,
    ITEM_CACTUS       = 16,
    ITEM_BRICK        = 17,
    ITEM_TORCH        = 18,
    /// Сердце глубин: падает только с хозяина подземелья или замка.
    /// Без него эликсира забвения не сварить.
    ITEM_DEEP_HEART   = 19,
    /// Палка: рукоять любого инструмента и древко факела. Отламывается
    /// с кроны голыми руками — с неё и начинается всё остальное.
    ITEM_STICK        = 20,
    /// Кремень: острый скол из щебня. Первое лезвие, которое можно
    /// найти без всякого инструмента.
    ITEM_FLINT        = 21,
    /// Тёсаная доска — ставящийся блок, стены деревенских домов.
    ITEM_PLANK        = 22,
    /// Станки ремесла — ставящиеся блоки (world::WORKBENCH и др.):
    /// свой верстак, кузница и алхимия там, где игрок живёт, а не
    /// только в деревне.
    ITEM_WORKBENCH    = 23,
    ITEM_ANVIL        = 24,
    ITEM_ALCHEMY_TABLE= 25,
    /// Алтарь зачарования (world::ENCHANT_ALTAR). В руки не даётся —
    /// алтарь не ломается; предмет нужен его модели в мире.
    ITEM_ENCHANT_ALTAR= 26,
    /// Собранное (ROADMAP 3.4.14): волокно — с травы и папоротника,
    /// бечёвка — из него; цветы четырёх цветов — сырьё алхимии.
    ITEM_FIBER         = 27,
    ITEM_TWINE         = 28,
    ITEM_FLOWER_RED    = 29,
    ITEM_FLOWER_YELLOW = 30,
    ITEM_FLOWER_WHITE  = 31,
    ITEM_FLOWER_VIOLET = 32,
    /// Блоки, что прежде добывались чужим предметом (травой, кирпичом,
    /// камнем): что добыл, то и поставишь (ROADMAP 3.5.9).
    ITEM_DRY_GRASS     = 33,
    ITEM_DUNGEON_BRICK = 34,
    ITEM_MOSSY_BRICK   = 35,
    ITEM_BASALT        = 36,
    /// Солома кровли и фонарь деревни (аудит связности, §3.8): прежде
    /// ломались без следа.
    ITEM_THATCH        = 37,
    ITEM_LANTERN       = 38,
    /// Стекло окон — просвечивает и предметом, как в мире (решение
    /// 17 октября 2026: «стекло — когда станет предметом»).
    ITEM_GLASS         = 39,

    // --- Инструменты ---
    //
    // Три ступени: кремень берётся руками, камень — кремнёвой
    // киркой, железо — плавкой руды, которую отбивает только каменная.
    ITEM_FLINT_HATCHET  = 70,
    ITEM_FLINT_PICKAXE  = 71,
    ITEM_WOODEN_SHOVEL  = 72,
    ITEM_STONE_PICKAXE  = 73,
    ITEM_STONE_AXE      = 74,
    ITEM_STONE_SHOVEL   = 75,
    ITEM_IRON_PICKAXE   = 76,
    ITEM_IRON_SHOVEL    = 77,

    // --- Метательное ---
    ITEM_GUST_SEAL      = 150,
    ITEM_IRON_DART      = 151,

    // --- Экипировка ---
    //
    // Кожа шьётся на верстаке и держит удар зверя; железо куют у
    // наковальни — вдвое крепче и тяжелее по цене. Украшения не
    // изнашиваются: кольцо не тупится о волка.
    ITEM_LEATHER_CAP      = 170,
    ITEM_LEATHER_TUNIC    = 171,
    ITEM_LEATHER_PANTS    = 172,
    ITEM_LEATHER_BOOTS    = 173,
    ITEM_IRON_HELMET      = 174,
    ITEM_IRON_CHESTPLATE  = 175,
    ITEM_IRON_GREAVES     = 176,
    ITEM_IRON_BOOTS       = 177,
    ITEM_GOLD_RING        = 178,
    ITEM_BONE_AMULET      = 179,
    /// Колокольчик Полого Владыки — предмет с историей, только с него
    /// (ROADMAP 3.2.10, Q8: «один — от босса»).
    ITEM_HOLLOW_BELL      = 180,
    /// Фонарь смотрителя — из клада под руиной среза; висит на поясе и
    /// светит (ROADMAP 3.2.11).
    ITEM_KEEPER_LANTERN   = 181,
    /// Нож пропавшего охотника — у логова среза; бьёт из засады втрое
    /// (ROADMAP 3.2.11).
    ITEM_HUNTER_KNIFE     = 182,

    // --- Руны заклинаний Древа ---
    ITEM_RUNE_ICE_NEEDLES = 160,
    ITEM_RUNE_FLAME       = 161,

    // --- Оружие ---
    ITEM_IRON_SWORD     = 50,
    ITEM_IRON_AXE       = 51,
    ITEM_IRON_SPEAR     = 52,
    ITEM_IRON_DAGGER    = 53,
    ITEM_HUNTING_BOW    = 54,
    ITEM_HEAVY_CROSSBOW = 55,
    ITEM_THROWING_KNIFE = 56,
    ITEM_FIRE_STAFF     = 57,
    ITEM_FROST_WAND     = 58,
    ITEM_ARCANE_BRACER  = 59,

    // --- Зелья ---
    ITEM_POTION_HEALTH_SMALL = 100,
    ITEM_POTION_HEALTH_LARGE = 101,
    ITEM_POTION_MANA_SMALL   = 102,
    ITEM_POTION_MANA_LARGE   = 103,
    ITEM_POTION_STAMINA      = 104,
    ITEM_ELIXIR_STRENGTH     = 105,
    ITEM_ELIXIR_AGILITY      = 106,
    ITEM_ELIXIR_INTELLECT    = 107,
    ITEM_ELIXIR_ENDURANCE    = 108,
    ITEM_ELIXIR_OBLIVION     = 109,
    /// Повязка из бечёвки и белого цветка — лечит понемногу.
    ITEM_BANDAGE             = 110,

    // --- Еда ---
    ITEM_BREAD      = 200,
    ITEM_MEAT_RAW   = 201,
    ITEM_MEAT_COOKED= 202,
    ITEM_APPLE      = 203,
    /// Ягоды с куста — три вида по биому (решение автора 14 октября
    /// 2026): красные — лес и луг, синие — тайга и холодные склоны,
    /// жёлтые — степь и болото.
    ITEM_BERRY_RED    = 204,
    ITEM_BERRY_BLUE   = 205,
    ITEM_BERRY_YELLOW = 206,

    // --- Книги (books/book.h) ---
    /// Книга рецептов: продают старосты всех деревень (ROADMAP 3.3.7).
    ITEM_RECIPE_BOOK = 220,
    /// Записки путника — книга-гайд, она же справка (ROADMAP 3.3.5).
    ITEM_GUIDE_BOOK  = 221,

    // --- Мелкие вещи интерьеров ---
    //
    // Свой предмет (решение автора 22 октября 2026): прежде ломались без
    // следа. Мебель, очаг, решётка и кости дают материал (also_from в
    // content/items.toml) — у них свой предмет не нужен.
    ITEM_PROP_SACK = 225,
    ITEM_PROP_BUCKET = 226,
    ITEM_PROP_BOOKS = 227,
    ITEM_PROP_DISHES = 228,
    ITEM_PROP_CANDLE = 229,
    ITEM_PROP_HERBS = 230,
    ITEM_PROP_SHEAF = 231,
    ITEM_PROP_ORE_BASKET = 232,
    ITEM_PROP_PELTS = 233,
    ITEM_PROP_CHAIN = 234,
    // Паутины среди них нет: сторожевая нить рвётся и ничего не даёт —
    // своё выражение, а не нить соседних игр (ROADMAP/Защита проекта,
    // находка проверяющего #186).

    // --- Валюта ---
    ITEM_GOLD_COIN  = 250,

    ITEM_COUNT = 260,
    ITEM_MAX_DEFS = 512
};

class ItemRegistry {
public:
    static const ItemRegistry& instance();
    const ItemDef& get(u16 id) const;

    /// Описания из content/items.toml (DECISIONS Р8). Звать после
    /// блоков и оружия: предмет ссылается на них по ключу и имени.
    /// Файл заменяет всё прежнее; ошибки — в err.
    static bool load(const platform::Assets& assets, data::Errors& err);
    /// Задать предмет кодом — для генераторов: содержимое, созданное
    /// во время игры, идёт тем же путём, что и из файла. Предмет-блок
    /// становится тем, что даёт свой блок при добыче.
    static void define(u16 id, const ItemDef& def, std::string name);

    /// ---- Быстрые проверки ----
    bool   isBlock(u16 id)    const { return get(id).category == ItemCategory::Block; }
    bool   isWeapon(u16 id)   const { return get(id).category == ItemCategory::Weapon; }
    bool   isPotion(u16 id)   const { return get(id).category == ItemCategory::Potion; }
    bool   isFood(u16 id)     const { return get(id).category == ItemCategory::Food; }
    bool   isMaterial(u16 id) const { return get(id).category == ItemCategory::Material; }
    bool   isTool(u16 id)     const { return get(id).toolKind != world::Tool::None; }
    bool   isArmor(u16 id)    const { return get(id).category == ItemCategory::Armor; }
    /// Изнашивается ли предмет вообще.
    bool   wears(u16 id)      const { return get(id).maxDurability > 0; }

    u16    maxStack(u16 id) const { return get(id).maxStack; }
    u32    value(u16 id)    const { return get(id).value; }
    ItemRarity rarity(u16 id) const { return get(id).rarity; }
    /// Имя предмета на языке игрока.
    ///
    /// Поле `name` — английский текст, он же ключ словаря
    /// содержимого; читать его напрямую для показа нельзя, иначе в
    /// русской игре в сумке окажется «Iron Sword».
    const char* name(u16 id) const;

    /// ---- Обратные преобразования ----
    /// Для block id → item id.
    u16 blockToItem(u16 blockId) const;

    /// Предмет, которым является оружие: меч в руке стражника — это
    /// тот же «Iron Sword», что лежит на земле, и рисуется его же
    /// моделью. ITEM_NONE — у оружия нет предмета (кулак, заклинание).
    u16 itemForWeapon(u16 weaponId) const;

private:
    ItemRegistry() = default;
    static ItemRegistry& mutableInstance();

    /// Неописанный номер — пустой: name == nullptr.
    ItemDef defs_[ITEM_MAX_DEFS]{};
    std::string names_[ITEM_MAX_DEFS];
    /// История предмета (поле story): строки через перевод строки.
    std::string stories_[ITEM_MAX_DEFS];
    /// Описание одной фразой (поле about).
    std::string abouts_[ITEM_MAX_DEFS];

    /// Таблица block → item: свой блок предмета-блока и also_from.
    u16 blockToItem_[world::BLOCK_COUNT] = {};
};

inline const ItemRegistry& items() { return ItemRegistry::instance(); }

/// Предмет по ключу файла контента ("iron_sword"); нет такого —
/// ITEM_NONE.
u16 itemByKey(std::string_view key);
/// Ключ предмета; не из ItemId — пустая строка.
const char* itemKey(u16 id);

/// Во сколько раз инструмент ступени `tier` быстрее голой руки:
/// рука 1, кремень 2, камень 3, железо 5. Железо ощутимо быстрее
/// камня, а не на полшага: за него плавят руду и ходят к наковальне.
f32 toolSpeed(u8 tier);

/// Утилиты UI
const char* rarityName(ItemRarity r);
u32         rarityColor(ItemRarity r);   // RGBA packed

} // namespace items
