/**
 * @file loot_table.h
 * @brief Предметы: таблицы добычи, описания — из content/loot.toml.
 */
#pragma once
#include "../core/types.h"
#include "item_stack.h"
#include <string>
#include <vector>

namespace platform { class Assets; }
namespace data { class Errors; class Table; }

namespace items {

/// Запись в таблице дропа.
///   itemId      — что дропает
///   minCount    — минимальное количество
///   maxCount    — максимальное количество
///   chance      — вероятность 0..1 (1.0 = 100%)
///   rarityBonus — шанс апгрейда редкости
struct LootEntry {
    u16 itemId    = 0;
    u16 minCount  = 1;
    u16 maxCount  = 1;
    f32 chance    = 1.0f;
    f32 rarityBonus = 0.0f;
};

/// Таблица дропа. Для каждого моба — свой набор записей.
/// Также используется для сундуков / структур (Phase 15).
struct LootTable {
    std::vector<LootEntry> entries;

    /// Бросить лут. Возвращает список стеков.
    /// chanceModifier позволяет бонусы от редкости/удачи игрока.
    /// key — ключ решения (sim/keyed_random.h): тот же ключ — та же
    /// добыча до штуки и до износа.
    void roll(std::vector<ItemStack>& out, f32 chanceModifier, u64 key) const;
};

/// Запись списка drops — как её пишут loot.toml и gathering.toml: min и
/// max (по умолчанию 1 и min), chance (1), rarity_bonus (0), с
/// проверками. Ключ предмета — в `item`: что он значит, решает
/// зовущий, itemId записи не заполнен.
LootEntry readLootEntry(data::Table& e, std::string& item, data::Errors& err);

/// Реестр лут-таблиц. Привязан к mob id (u16). Таблицы — из файла
/// content/loot.toml (DECISIONS Р8), по ключу вида.
class LootRegistry {
public:
    static const LootRegistry& instance();
    const LootTable& get(u16 mobId) const;

    /// Прочитать content/loot.toml. Звать после предметов: записи
    /// называют их ключами. Файл заменяет всё прежнее; вид без
    /// раздела не роняет ничего.
    static bool load(const platform::Assets& assets, data::Errors& err);
    /// Задать таблицу кодом — для генераторов.
    static void define(u16 mobId, LootTable table);

private:
    LootRegistry() = default;
    static LootRegistry& mutableInstance();
    LootTable tables_[256];
};

inline const LootRegistry& loot() { return LootRegistry::instance(); }

} // namespace items
