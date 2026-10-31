/**
 * @file profession.h
 * @brief Поселение: профессии жителей, описания — из content/professions.toml.
 */
#pragma once
#include "../core/types.h"
#include <string>
#include <vector>

namespace platform { class Assets; }
namespace data { class Errors; class Table; }

namespace settlement {

/// Место жителя в хозяйстве поселения.
///
/// Роль жителя (npc::NpcRole) — что с ним может сделать игрок;
/// профессия — чем он кормит деревню. Старейшина, торговец, кузнец,
/// лекарь и стража — это и роль, и профессия; селянин — земледелец,
/// лесоруб, рудокоп или охотник, смотря по укладу деревни.
enum class Profession : u8 {
    Elder = 0,
    Trader,
    Smith,
    Healer,
    Guard,
    Farmer,
    Woodcutter,
    Miner,
    Hunter,
    /// Хозяева общих построек (3.2.6): трактир и мастерская.
    Innkeeper,
    Master,
    Count
};

/// Предмет на складе: сколько штук.
struct Stock {
    u16 itemId = 0;
    u32 count  = 0;
};

/// Список `[{ item = ключ, count = штук }]` из таблицы файла контента:
/// предметы — только существующие, штук — хотя бы одна, один предмет —
/// один раз; ошибка — на своём поле.
std::vector<Stock> stockList(data::Table& t, const char* key, data::Errors& err);

/// Где профессия добывает: место у деревни, которое истощается.
/// None — работа в мастерской, из склада.
enum class SiteKind : u8 {
    None = 0,
    Field,      ///< поле: сколько даёт за день, столько и отрастает
    Forest,     ///< лес: вырубается, отрастает медленно
    Mine,       ///< рудник: не восстанавливается
    Hunt,       ///< угодья: дичь выбивается, приплод понемногу
    Count
};

struct ProfessionDef {
    /// Английское имя, оно же ключ словаря перевода. Строку держит реестр.
    const char* name = "";
    /// Запас на складе деревни на одного жителя этой профессии в начале
    /// мира — настоящие предметы.
    std::vector<Stock> reserve;
    /// Личный запас жителя этой профессии по ремеслу (Resident::own);
    /// еда, монеты и личные вещи — content/stocks.toml (3.2.9).
    std::vector<Stock> personal;
    /// Рабочий день (settlement::advance): где добывает, что берёт со
    /// склада и что на него приносит. Без выходов профессия склад не
    /// пополняет.
    SiteKind           site = SiteKind::None;
    std::vector<Stock> inputs;
    std::vector<Stock> outputs;
    /// Запасные работы (SETL-003; решение автора 31 октября 2026): что
    /// ещё профессия делает, на том же месте или из склада, — так каждый
    /// товар прилавка кто-то делает, а скупаемое кто-то тратит. День —
    /// одна работа: чей выход складу нужнее или чьего сырья в излишке;
    /// запасная — пока склад по её выходу ниже нормы или её сырья
    /// больше нормы (settlement::workOnce).
    struct Work {
        std::vector<Stock> inputs;
        std::vector<Stock> outputs;
    };
    std::vector<Work>  also;
    /// Прилавок (trade::TradeInventory): что продаёт со склада деревни
    /// и скупает на него; что только скупает.
    std::vector<u16>   deals;
    std::vector<u16>   buys;
    /// Товар жителя этой профессии на складе в начале мира — один из
    /// списка, по весу (settlement::baseline).
    struct Ware {
        u16 itemId = 0;
        u32 count  = 0;
        u32 weight = 0;
    };
    std::vector<Ware>  wares;
    /// Работает и вечером — у себя, а не на миру у колодца: трактирщик в
    /// зале, пока в таверне сидят (3.2.6).
    bool               eveningShift = false;
    /// Что житель тратит в деле (SETL-003; решение автора 31 октября
    /// 2026): по штуке каждого в сутки со склада, пока там больше нормы
    /// (settlement::wantedOf), — склад сходит к норме, и скупка у
    /// игрока снова открыта.
    std::vector<u16>   uses;
};

/// Ключ профессии в файле контента.
const char* professionKey(Profession p);

class ProfessionRegistry {
public:
    static const ProfessionRegistry& instance();
    const ProfessionDef& get(Profession p) const;
    /// Имя на языке игрока.
    const char* name(Profession p) const;

    /// Описания из content/professions.toml: каждая профессия — ровно
    /// один раз, предметы запаса — только существующие.
    static bool load(const platform::Assets& assets, data::Errors& err);

private:
    ProfessionRegistry() = default;
    static ProfessionRegistry& mutableInstance();
    ProfessionDef defs_[(u32)Profession::Count];
    std::string   names_[(u32)Profession::Count];
};

inline const ProfessionRegistry& professions() { return ProfessionRegistry::instance(); }

/// Сколько человек кормит за сутки работник этой профессии: чистый
/// прирост еды — выход минус вход. Трактирщик жарит сырое мясо, и еды
/// от этого не прибавляется: кормильцем он не считается — в голод не
/// держится до последнего, и его смерть — не потеря кормильца
/// (проверяющий #184).
u32 feeds(Profession p);

} // namespace settlement
