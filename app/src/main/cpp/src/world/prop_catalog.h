/**
 * @file prop_catalog.h
 * @brief Вещи интерьеров: что вещь такое — каталог из content/props.toml.
 *
 * Вещь стоит в сетке мира блоком world::PROP_* и рисуется своей
 * моделью (items::propModel). Здесь — что она значит: имя, мебель или
 * мелочь, столкновение, где может стоять и о чём говорит. Как вещи
 * расставлены — генератор (world/interiors.h): мир по зерну один и тот
 * же, загружено содержимое или нет (DECISIONS, Р2), а поле «где может
 * стоять» проверяет, что генератор ставит вещь только туда. Смысл
 * (meaning) находит вещь для заданий и событий.
 */
#pragma once
#include "../core/types.h"
#include "block_types.h"
#include <string>
#include <string_view>

namespace platform { class Assets; }
namespace data { class Errors; }

namespace world {

enum class PropCategory : u8 { Furniture = 0, Decor };

/// Где вещь может стоять — битами.
enum PropPlace : u8 {
    PLACE_FLOOR  = 1u << 0,   ///< на полу посреди комнаты
    PLACE_WALL   = 1u << 1,   ///< у стены, спиной к ней
    PLACE_TABLE  = 1u << 2,   ///< на столе — в блоке над ним
    PLACE_CORNER = 1u << 3,   ///< в углу
};

/// О чём вещь говорит — битами.
enum PropMeaning : u32 {
    MEAN_HOME    = 1u << 0,
    MEAN_KITCHEN = 1u << 1,
    MEAN_FORGE   = 1u << 2,
    MEAN_STORE   = 1u << 3,
    MEAN_TRADE   = 1u << 4,
    MEAN_BOOKS   = 1u << 5,
    MEAN_MAGIC   = 1u << 6,
    MEAN_HERBS   = 1u << 7,
    MEAN_FARM    = 1u << 8,
    MEAN_HUNT    = 1u << 9,
    MEAN_GUARD   = 1u << 10,
    MEAN_DUNGEON = 1u << 11,
    MEAN_RUIN    = 1u << 12,
};

struct PropDef {
    /// Английское имя, оно же ключ словаря перевода. Строку держит
    /// реестр.
    const char*  name = "";
    PropCategory category = PropCategory::Decor;
    bool         solid = false;   ///< столкновение блока вещи
    u8           places = 0;      ///< PropPlace
    u32          meanings = 0;    ///< PropMeaning
};

class PropRegistry {
public:
    static const PropRegistry& instance();
    /// Вещь по блоку; не вещь — пустая запись.
    const PropDef& get(u16 block) const;

    /// Каталог из content/props.toml. Каждая вещь из PROP_* описана
    /// ровно один раз; неизвестная вещь, поле и значение — ошибки в
    /// `err`. Столкновение задаёт блок вещи, а категория из файла с ним
    /// сверяется: мебель — твёрдая, мелочь — сквозная. Возвращает, всё
    /// ли прочтено без ошибок.
    static bool load(const platform::Assets& assets, data::Errors& err);

private:
    PropRegistry();
    static PropRegistry& mutableInstance();
    PropDef     defs_[PROP_COUNT + 1];   ///< последний — пустой
    std::string names_[PROP_COUNT];
};

inline const PropRegistry& props() { return PropRegistry::instance(); }

/// Блок вещи по ключу файла ("table"); нет такой — AIR.
u16 propByKey(std::string_view key);
/// Ключ вещи; не вещь — пустая строка.
const char* propKey(u16 block);

} // namespace world
