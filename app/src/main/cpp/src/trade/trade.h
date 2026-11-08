/**
 * @file trade.h
 * @brief Торговля с NPC: прилавок над складом поселения, цены с учётом репутации.
 */
#pragma once
#include "../core/types.h"
#include "../items/inventory.h"
#include "../items/currency.h"
#include "../factions/faction.h"
#include "../ecs/registry.h"
#include "../settlement/settlement.h"

#include <vector>

namespace trade {

/// Позиция прилавка.
///   itemId          — чем торгует
///   basePrice       — стоимость предмета (value); цена у прилавка —
///                     от склада деревни (settlement::priceAt), а эта —
///                     только когда склада нет
///   isBuyable       — продаёт ли торговец этот предмет игроку
///   isSellable      — скупает ли торговец этот предмет у игрока
///
/// Запаса здесь нет: товар лежит на складе поселения.
///   fromStock       — со склада деревни; false — вещь самого торговца
///                     (книга): не со склада и по своей стоимости, одна
///                     штука тому, у кого её нет (offerBook)
///   fromOwn         — из личного запаса жителя (3.2.9): товар и выручка —
///                     его, цена — по складу деревни (settlement::priceAt)
struct TradeEntry {
    u16 itemId         = 0;
    u32 basePrice      = 1;
    bool isBuyable     = true;   // NPC → игрок
    bool isSellable    = true;   // игрок → NPC
    bool fromStock     = true;
    bool fromOwn       = false;
};

/// Прилавок. Живёт на NPC-торговце.
///
/// Прилавок — вид на склад поселения торговца (settlement::Settlement),
/// а не источник: товар — предметы его склада сверх того, что деревня
/// держит для себя, деньги — монеты того же склада (gold_coin). Здесь
/// только то, чем торговец торгует. Раньше у прилавка был свой запас
/// и свой кошелёк из воздуха, и раз в сутки запас сам собой
/// восстанавливался до полного; теперь склад пополняют только работа
/// жителей (settlement::advance) и торговля.
struct TradeInventory {
    settlement::SettlementId home = 0;   ///< чей склад
    /// Чей личный запас на прилавке (fromOwn) — ключ жителя; 0 — ничей.
    u64 owner = 0;
    std::vector<TradeEntry> entries;

    TradeEntry* find(u16 itemId);
    const TradeEntry* find(u16 itemId) const;
};

/// Прилавок жителя этой профессии (deals, buys и wares в
/// content/professions.toml); цены — стоимость предметов.
void setupCounter(TradeInventory& out, settlement::Profession job,
                  settlement::SettlementId home);

/// Книга на прилавке: не со склада деревни, по стоимости предмета
/// (у книги рецептов — около 15 монет), одна штука и только тому, у
/// кого её нет ни в сумке, ни на полке (решение автора 13 октября
/// 2026). Предлагают старосты всех деревень (npc_spawner; решение автора
/// 16 октября 2026).
void offerBook(TradeInventory& out, u16 bookItem);

/// Прилавок жителя к разговору (3.2.9): у торговца — его прилавок над
/// складом, у остальных — пустой над складом своей деревни; поверх —
/// личный запас жителя `residentKey` на продажу игроку, кроме монет и
/// того, что уже на прилавке. Запас меняется (житель ест, переселяется),
/// поэтому собирается при каждом открытии. false — жителя нет в записи.
bool prepareCounter(ecs::Registry& reg, ecs::Entity npcEntity,
                    settlement::SettlementId home, u64 residentKey);

/// Житель, чей личный запас на прилавке; nullptr — запаса на прилавке нет.
settlement::Resident* ownerOf(ecs::Registry& reg, ecs::Entity traderEntity);

/// Склад прилавка: поселение торговца, если оно построено. Поселения —
/// служба реестра (ecs::Registry::service<settlement::Settlements>).
settlement::Settlement* marketOf(ecs::Registry& reg, ecs::Entity traderEntity);

/// Сколько деревня держит для себя: половина норм запаса живых
/// жителей. Сверх этого — на продажу.
u32 kept(const settlement::Settlement& s, u16 itemId);

/// Сколько штук предмета торговец может продать прямо сейчас.
u32 available(ecs::Registry& reg, ecs::Entity traderEntity, u16 itemId);

/// Один запрос покупки/продажи.
enum class TradeResult : u8 {
    Ok = 0,
    NoEntry,
    NotEnoughStock,
    NotEnoughGold,
    NotEnoughItems,
    InventoryFull,
    NotAllowed,
    NoRoom,          ///< склад деревни по этому предмету полон
    AlreadyOwned,    ///< книга уже есть: в сумке или на полке
    TooFar,          ///< торговец дальше прилавка: отошёл он или участник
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
///
/// Цена — от склада деревни (шаг 4.6): чего у неё мало против того, что
/// она хочет держать, то дороже, чего много — дешевле
/// (settlement::priceAt), и поверх — репутация. Сделка из нескольких
/// штук считается поштучно: покупаемая штука — по запасу, который
/// останется после неё, продаваемая — по запасу до неё. Обе стороны
/// одной и той же штуки — по одному запасу, и купить, чтобы тут же
/// продать дороже, нельзя.
struct Quote {
    TradeResult result    = TradeResult::NoEntry;
    u32         unitPrice = 0;   ///< за первую штуку, в золоте
    u64         total     = 0;   ///< за всю сделку
};

/// Отношение фракции того, кто торгует, к игроку (SETL-001): по нему —
/// цена покупки и продажи и строка наценки на прилавке (UXF-008).
factions::ReputationTier tierOf(ecs::Registry& reg, ecs::Entity playerEntity, ecs::Entity traderEntity);

/// Сколько дадут и дадут ли: покупка игроком у торговца.
Quote quoteBuy(ecs::Registry& reg,
               ecs::Entity playerEntity,
               ecs::Entity traderEntity,
               u16 itemId, u16 count);

/// Ячейки не выбрали: продаётся первая такая вещь (с пояса, потом из
/// сумки), цена — как у новой.
constexpr u32 ANY_SLOT = 0xFFFFFFFFu;

/// Цена изношенной вещи (аудит AA-готовности, INTEG-006; решение автора
/// 2 ноября 2026): по доле оставшейся прочности, сломанная — почти
/// даром, но не бесплатно. Чары цену не меняют.
u32 wornPrice(u32 price, f32 durabilityFrac);

/// Сколько заплатят и заплатят ли: продажа игроком торговцу. `slot` —
/// ячейка сумки или пояса, которую продают (ANY_SLOT — первая такая):
/// цена — по износу этой вещи.
Quote quoteSell(ecs::Registry& reg,
                ecs::Entity playerEntity,
                ecs::Entity traderEntity,
                u16 itemId, u16 count, u32 slot = ANY_SLOT);

/// Купить: игрок покупает у торговца. Золото игрока — в монеты склада
/// деревни, предметы со склада — в сумку игрока.
TradeResult buy(ecs::Registry& reg,
                ecs::Entity playerEntity,
                ecs::Entity traderEntity,
                u16 itemId, u16 count);

/// Продать: игрок продаёт торговцу. Предметы из сумки — на склад
/// деревни, монеты склада — в кошелёк игрока. `slot` — ровно та ячейка,
/// которую выбрали (ANY_SLOT — первая такая): прежде уходила первая
/// такая вещь с пояса, даже если нажали на изношенную в сумке.
TradeResult sell(ecs::Registry& reg,
                 ecs::Entity playerEntity,
                 ecs::Entity traderEntity,
                 u16 itemId, u16 count, u32 slot = ANY_SLOT);

/// Цена с учётом репутации и типа операции.
///   buyPrice: сколько платит игрок.
///   sellPrice: сколько получает игрок — не больше buyPrice: продать
///              дороже, чем купить ту же штуку, нельзя.
struct PriceInfo {
    u32 buyPrice   = 0;   // за 1 штуку
    u32 sellPrice  = 0;   // за 1 штуку
};

PriceInfo priceFor(u16 itemId, u32 basePrice,
                   factions::ReputationTier tier,
                   bool buyable, bool sellable);


} // namespace trade
