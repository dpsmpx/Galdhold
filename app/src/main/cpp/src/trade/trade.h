/**
 * @file trade.h
 * @brief Торговля с NPC: ассортимент, цены с учётом репутации.
 */
#pragma once
#include "../core/types.h"
#include "../items/inventory.h"
#include "../items/currency.h"
#include "../factions/faction.h"
#include "../ecs/registry.h"

#include <vector>

namespace trade {

/// Запись ассортимента.
///   itemId          — что продаётся/покупается
///   basePrice       — базовая цена в золоте
///   stock           — сколько штук в наличии
///   maxStock        — максимальное (обновление восстанавливает до max)
///   isBuyable       — продаёт ли NPC этот предмет игроку
///   isSellable      — скупает ли NPC этот предмет у игрока
struct TradeEntry {
    u16 itemId         = 0;
    u32 basePrice      = 1;
    u16 stock          = 0;
    u16 maxStock       = 0;
    bool isBuyable     = true;   // NPC → игрок
    bool isSellable    = true;   // игрок → NPC
};

/// Компонент «ассортимент». Живёт на NPC-торговце.
struct TradeInventory {
    std::vector<TradeEntry> entries;
    u64 gold = 0;

    /// Обновление ассортимента — раз в игровой день (ТЗ 4.4). Зовёт
    /// игровой цикл по dayCycle.dayJustChanged(); своего таймера у
    /// ассортимента нет.
    ///
    /// Здесь он был: поле restockTimer, константа в пять минут и
    /// tick(dt), который его крутил. Крутить было некому — tick не
    /// звали ниоткуда, — так что пополнение всё это время держалось
    /// только на смене суток, а пятиминутный таймер существовал на
    /// бумаге. Заодно ушло описание поля restockInterval, которого в
    /// TradeEntry нет вовсе.
    void restock();

    TradeEntry* find(u16 itemId);
    const TradeEntry* find(u16 itemId) const;
};

/// Один запрос покупки/продажи.
enum class TradeResult : u8 {
    Ok = 0,
    NoEntry,
    NotEnoughStock,
    NotEnoughGold,
    NotEnoughItems,
    InventoryFull,
    NotAllowed,
};

/// Сообщение о результате сделки — для строки статуса.
const char* statusString(TradeResult r);

/// Что будет со сделкой, если совершить её прямо сейчас.
///
/// `result == Ok` — сделка пройдёт; `unitPrice` — цена за штуку, та
/// самая, по которой она и пройдёт.
///
/// Это одно место, где сделка считается. До этого экран считал цену
/// сам — «половина от `value` предмета», — а касса брала базовую
/// цену торговца и правила репутации. Два числа за одну сделку:
/// игрок видел на ярлыке одно, а в кошельке получал другое. И отказ
/// экран тоже угадывал: по деньгам смотрел, по ассортименту нет, —
/// поэтому предмет, которого торговец не берёт, рисовался с ценником
/// и нажатие по нему не делало ничего.
struct Quote {
    TradeResult result    = TradeResult::NoEntry;
    u32         unitPrice = 0;   ///< за 1 штуку, в золоте
};

/// Сколько дадут и дадут ли: покупка игроком у торговца.
Quote quoteBuy(ecs::Registry& reg,
               ecs::Entity playerEntity,
               ecs::Entity traderEntity,
               u16 itemId, u16 count);

/// Сколько заплатят и заплатят ли: продажа игроком торговцу.
Quote quoteSell(ecs::Registry& reg,
                ecs::Entity playerEntity,
                ecs::Entity traderEntity,
                u16 itemId, u16 count);

/// Купить: игрок покупает у торговца. Списывает золото игрока,
/// добавляет предметы, увеличивает золото торговца, уменьшает stock.
TradeResult buy(ecs::Registry& reg,
                ecs::Entity playerEntity,
                ecs::Entity traderEntity,
                u16 itemId, u16 count);

/// Продать: игрок продаёт торговцу. Уменьшает золото торговца,
/// добавляет предметы в inventory торговца (или удаляет из мира),
/// увеличивает золото игрока, увеличивает stock.
TradeResult sell(ecs::Registry& reg,
                 ecs::Entity playerEntity,
                 ecs::Entity traderEntity,
                 u16 itemId, u16 count);

/// Цена с учётом репутации и типа операции.
///   buyPrice: сколько платит игрок.
///   sellPrice: сколько получает игрок.
struct PriceInfo {
    u32 buyPrice   = 0;   // за 1 штуку
    u32 sellPrice  = 0;   // за 1 штуку
};

PriceInfo priceFor(u16 itemId, u32 basePrice,
                   factions::ReputationTier tier,
                   bool buyable, bool sellable);

/// Вспомогательное: подготовить ассортимент для NPC-роли.
/// Используется в npc_spawner при создании торговца.
void generateTraderInventory(TradeInventory& out, u64 seed);

} // namespace trade
