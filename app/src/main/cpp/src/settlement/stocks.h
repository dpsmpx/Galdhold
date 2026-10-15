/**
 * @file stocks.h
 * @brief Поселение: начальные запасы — достаток, уклад, особые товары
 *        (content/stocks.toml, ROADMAP 3.2.9).
 */
#pragma once
#include "profession.h"
#include <vector>

namespace platform { class Assets; }
namespace data { class Errors; }
namespace world { enum class VillageStyle : u8; }

namespace settlement {

/// Особый товар: что, сколько и как часто выпадает деревне.
struct SpecialGood {
    u16 itemId = 0;
    u32 count  = 0;
    u32 weight = 0;
};

/// Числа начальных запасов поселения. Склад в начале мира — нормы
/// профессий, перекос уклада и особые товары, всё — множителем
/// достатка деревни; нормы склада (Settlement::reserveOf) достаток не
/// меняет.
struct StockRules {
    /// Достаток, проценты норм: половина деревень — от wealthMin до 100,
    /// половина — от 100 до wealthMax.
    u32 wealthMin = 100;
    u32 wealthMax = 100;
    /// Что сверх норм лежит у деревни уклада — по world::VillageStyle.
    static constexpr u32 STYLES = 4;
    std::vector<Stock> style[STYLES];
    /// Сколько особых товаров у деревни и из чего выбирать.
    u32 specialMin = 0;
    u32 specialMax = 0;
    std::vector<SpecialGood> special;

    /// Личный запас жителя (Resident::own): еда, монеты — множителем
    /// достатка деревни; личная вещь — у trinketPercent жителей из ста.
    std::vector<Stock>       personalFood;
    u32                      coinsMin = 0;
    u32                      coinsMax = 0;
    u32                      trinketPercent = 0;
    std::vector<SpecialGood> trinkets;
};

const StockRules& stockRules();

/// Читает content/stocks.toml. При ошибке прежние числа остаются.
bool loadStockRules(const platform::Assets& assets, data::Errors& err);

/// Достаток поселения в процентах норм — ключом поселения: тот же мир —
/// тот же достаток в любом сеансе.
u32 wealthOf(u64 worldSeed, u64 settlementId);

/// Сколько штук при достатке `pct`: к ближнему целому, не меньше одной.
u32 scaledCount(u32 count, u32 pct);

/// Начальный склад поселения без достатка — сверх норм профессий:
/// перекос уклада и особые товары по зерну, в `out`.
void startingExtras(world::VillageStyle style, u64 worldSeed, u64 settlementId,
                    std::vector<Stock>& out);

/// Личный запас жителя в начале мира: еда, вещи ремесла
/// (ProfessionDef::personal) и монеты — множителем достатка `wealth`,
/// личная вещь — по ключу жителя. По возрастанию предмета.
void startingOwn(Profession job, u64 worldSeed, u64 residentKey, u32 wealth,
                 std::vector<Stock>& out);

} // namespace settlement
