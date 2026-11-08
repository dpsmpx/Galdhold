/**
 * @file trade.cpp
 * @brief Торговля с NPC: ассортимент, цены с учётом репутации.
 */
#include "trade.h"
#include "../items/item_def.h"
#include "../books/book.h"
#include "../config/localization.h"
#include "../core/log.h"
#include "../npc/npc_def.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace trade {

using namespace items;

// ============================================================
// Прилавок
// ============================================================
TradeEntry* TradeInventory::find(u16 itemId) {
    for (auto& e : entries) if (e.itemId == itemId) return &e;
    return nullptr;
}

const TradeEntry* TradeInventory::find(u16 itemId) const {
    for (const auto& e : entries) if (e.itemId == itemId) return &e;
    return nullptr;
}

void setupCounter(TradeInventory& out, settlement::Profession job,
                  settlement::SettlementId home)
{
    const settlement::ProfessionDef& d = settlement::professions().get(job);
    out.home = home;
    out.entries.clear();
    auto add = [&](u16 itemId, bool buyable, bool sellable) {
        if (TradeEntry* e = out.find(itemId)) {
            e->isBuyable  = e->isBuyable || buyable;
            e->isSellable = e->isSellable || sellable;
            return;
        }
        TradeEntry e;
        e.itemId     = itemId;
        e.basePrice  = std::max<u32>(1, items::items().value(itemId));
        e.isBuyable  = buyable;
        e.isSellable = sellable;
        out.entries.push_back(e);
    };
    for (u16 id : d.deals) add(id, true, true);
    for (u16 id : d.buys) add(id, false, true);
    for (const auto& w : d.wares) add(w.itemId, true, false);
}

void offerBook(TradeInventory& out, u16 bookItem) {
    if (bookItem == ITEM_NONE || out.find(bookItem)) return;
    TradeEntry e;
    e.itemId     = bookItem;
    e.basePrice  = std::max<u32>(1, items::items().value(bookItem));
    e.isBuyable  = true;
    e.isSellable = false;
    e.fromStock  = false;
    out.entries.push_back(e);
}

settlement::Settlement* marketOf(ecs::Registry& reg, ecs::Entity traderEntity) {
    auto* tinv = reg.get<TradeInventory>(traderEntity);
    auto* all  = reg.service<settlement::Settlements>();
    return tinv && all ? all->find(tinv->home) : nullptr;
}

settlement::Resident* ownerOf(ecs::Registry& reg, ecs::Entity traderEntity) {
    auto* tinv = reg.get<TradeInventory>(traderEntity);
    if (!tinv || tinv->owner == 0) return nullptr;
    settlement::Settlement* s = marketOf(reg, traderEntity);
    settlement::Resident* r = s ? s->resident(tinv->owner) : nullptr;
    return r && r->alive ? r : nullptr;
}

bool prepareCounter(ecs::Registry& reg, ecs::Entity npcEntity,
                    settlement::SettlementId home, u64 residentKey) {
    auto* all = reg.service<settlement::Settlements>();
    settlement::Settlement* s = all ? all->find(home) : nullptr;
    const settlement::Resident* r = s ? s->resident(residentKey) : nullptr;
    if (!r || !r->alive) return false;
    if (!reg.get<TradeInventory>(npcEntity)) {
        TradeInventory empty;
        empty.home = home;
        reg.add(npcEntity, std::move(empty));
    }
    TradeInventory& t = *reg.get<TradeInventory>(npcEntity);
    // Прежние личные вещи — прочь: запас мог измениться с прошлого раза.
    t.entries.erase(std::remove_if(t.entries.begin(), t.entries.end(),
                                   [](const TradeEntry& e) { return e.fromOwn; }),
                    t.entries.end());
    t.owner = residentKey;
    for (const settlement::Stock& st : r->own) {
        // Монеты — не товар; что на прилавке над складом — продаётся оттуда.
        if (st.itemId == ITEM_GOLD_COIN || t.find(st.itemId)) continue;
        TradeEntry e;
        e.itemId     = st.itemId;
        e.basePrice  = std::max<u32>(1, items::items().value(st.itemId));
        e.isBuyable  = true;
        e.isSellable = false;
        e.fromStock  = false;
        e.fromOwn    = true;
        t.entries.push_back(e);
    }
    return true;
}

u32 kept(const settlement::Settlement& s, u16 itemId) {
    return (s.reserveOf(itemId) + 1) / 2;
}

u32 available(ecs::Registry& reg, ecs::Entity traderEntity, u16 itemId) {
    // Вещь самого торговца — одна, сколько бы её ни брали: у кого она
    // есть, тому её не продадут (quoteBuy).
    if (const auto* tinv = reg.get<TradeInventory>(traderEntity)) {
        const TradeEntry* e = tinv->find(itemId);
        // Личная вещь жителя — сколько её в его запасе.
        if (e && e->fromOwn) {
            const settlement::Resident* r = ownerOf(reg, traderEntity);
            if (!r) return 0;
            for (const settlement::Stock& st : r->own)
                if (st.itemId == itemId) return st.count;
            return 0;
        }
        if (e && !e->fromStock) return 1;
    }
    const settlement::Settlement* s = marketOf(reg, traderEntity);
    if (!s) return 0;
    const u32 have = s->stockOf(itemId);
    const u32 keep = kept(*s, itemId);
    return have > keep ? have - keep : 0;
}

// ============================================================
// Price
// ============================================================
PriceInfo priceFor(u16 itemId, u32 basePrice,
                   factions::ReputationTier tier,
                   bool buyable, bool sellable)
{
    PriceInfo p{};
    (void)itemId;

    auto mods = factions::modifiersFor(tier);

    // Покупка: player → trader. Чем выше репутация, тем дешевле.
    // Формула: base * priceMult.
    if (buyable) {
        f32 price = (f32)basePrice * mods.priceMult;
        if (price < 1.f) price = 1.f;
        p.buyPrice = (u32)price;
    }

    // Продажа: trader → player. Игрок получает меньшую сумму (спред).
    // Формула: base * 0.5 / priceMult (инвертируем: лучшая репутация —
    // лучше цена продажи).
    if (sellable) {
        f32 inv = 1.f;
        if (mods.priceMult > 0.1f) inv = 1.f / mods.priceMult;
        f32 price = (f32)basePrice * 0.5f * inv;
        if (price < 1.f) price = 1.f;
        p.sellPrice = (u32)price;
        // При лучшей репутации множители сходятся (0.7 на покупку и
        // 0.5 / 0.7 на продажу), и прилавок платил бы за круг «купил —
        // продал». Продать дороже, чем купить, нельзя.
        f32 buy = (f32)basePrice * mods.priceMult;
        if (buy < 1.f) buy = 1.f;
        p.sellPrice = std::min(p.sellPrice, (u32)buy);
    }

    return p;
}

/// Отказ словами — на языке игры.
///
/// Здесь стояли английские строки без перевода, и это видел игрок:
/// неудачная сделка отвечала «Out of stock» посреди русской игры.
/// Переводится в том же месте, где отказ крафта и зачарования, —
/// иначе перевод пришлось бы помнить каждому, кто это печатает.
const char* statusString(TradeResult r) {
    switch (r) {
        case TradeResult::Ok:              return config::tr("OK");
        case TradeResult::NoEntry:         return config::tr("Not traded");
        case TradeResult::NotEnoughStock:  return config::tr("Out of stock");
        case TradeResult::NotEnoughGold:   return config::tr("Not enough gold");
        case TradeResult::NotEnoughItems:  return config::tr("Not enough items");
        case TradeResult::InventoryFull:   return config::tr("Bag full");
        case TradeResult::NotAllowed:      return config::tr("Not taken here");
        case TradeResult::NoRoom:          return config::tr("Storehouse full");
        case TradeResult::AlreadyOwned:    return config::tr("You already have it");
        case TradeResult::TooFar:          return config::tr("The trader is too far");
    }
    return "?";
}

// ============================================================
// Одно место, где считается сделка
// ============================================================
/// Ступень репутации игрока у фракции того, кто торгует (SETL-001;
/// решение автора 30 октября 2026): у торговца — «Торговцы», у лекаря —
/// «Маги», у трактирщика — «Жители». Прежде цену везде считали по
/// «Жителям», и ссора с гильдией прилавка не касалась. Одно место на
/// покупку и продажу — иначе разойтись могли бы молча.
factions::ReputationTier tierOf(ecs::Registry& reg, ecs::Entity playerEntity,
                                ecs::Entity traderEntity) {
    factions::FactionId f = factions::FactionId::Villagers;
    if (const auto* tag = reg.get<npc::NpcTag>(traderEntity)) {
        const factions::FactionId own = npc::npcRegistry().get(tag->id).faction;
        if (own != factions::FactionId::None) f = own;
    }
    if (auto* rep = reg.get<factions::Reputation>(playerEntity))
        return rep->tier(f);
    return factions::ReputationTier::Neutral;
}

namespace {

/// Цена сделки штука за штукой (Quote): покупаемая — по запасу склада
/// после неё, продаваемая — по запасу до неё, поверх — репутация. Без
/// склада — стоимость предмета. `count` ноль — цена одной штуки.
Quote dealPrice(const settlement::Settlement* market, const TradeEntry& e,
                factions::ReputationTier tier, bool buying, u32 count) {
    Quote q;
    const u32 n = std::max(1u, count);
    const u32 have = market ? market->stockOf(e.itemId) : 0;
    for (u32 k = 0; k < n; ++k) {
        u32 base = e.basePrice;
        // Не со склада — по своей стоимости: деревне её не делать.
        // Личный запас жителя — по складу его деревни (3.2.9).
        if (market && (e.fromStock || e.fromOwn)) {
            const u32 level = buying ? (have > k ? have - k - 1 : 0) : have + k;
            base = settlement::priceAt(*market, e.itemId, level);
        }
        const PriceInfo p = priceFor(e.itemId, base, tier, true, true);
        const u32 unit = buying ? p.buyPrice : p.sellPrice;
        if (k == 0) q.unitPrice = unit;
        if (k < count) q.total += unit;
    }
    return q;
}

} // namespace

Quote quoteBuy(ecs::Registry& reg,
               ecs::Entity playerEntity,
               ecs::Entity traderEntity,
               u16 itemId, u16 count)
{
    Quote q;

    auto* inv  = reg.get<Inventory>(playerEntity);
    auto* wal  = reg.get<Wallet>(playerEntity);
    auto* tinv = reg.get<TradeInventory>(traderEntity);
    if (!inv || !wal || !tinv) return q;              // NoEntry

    auto* entry = tinv->find(itemId);
    if (!entry || !entry->isBuyable) return q;        // NoEntry
    const settlement::Settlement* market = marketOf(reg, traderEntity);

    // Цена считается ДО отказов: отказ надо показать с ценой, иначе
    // непонятно, чего именно не хватает.
    const Quote price = dealPrice(market, *entry, tierOf(reg, playerEntity, traderEntity), true, count);
    q.unitPrice = price.unitPrice;
    q.total     = price.total;

    if (count == 0) { q.result = TradeResult::Ok; return q; }

    if (!market) {
        q.result = TradeResult::NotAllowed;
        return q;
    }
    // Книга — одна на участника: есть — второй не продают.
    if (!entry->fromStock && !entry->fromOwn) {
        const books::BookId b = books::bookRegistry().byItem(itemId);
        if (b != books::BOOK_NONE && books::owns(reg, playerEntity, b)) {
            q.result = TradeResult::AlreadyOwned;
            return q;
        }
    }
    if (available(reg, traderEntity, itemId) < count) {
        q.result = TradeResult::NotEnoughStock;
        return q;
    }
    if (wal->gold < q.total) {
        q.result = TradeResult::NotEnoughGold;
        return q;
    }
    if (!inv->hasSpaceFor(itemId, count)) {
        q.result = TradeResult::InventoryFull;
        return q;
    }

    q.result = TradeResult::Ok;
    return q;
}

u32 wornPrice(u32 price, f32 durabilityFrac) {
    if (price == 0) return 0;
    const f32 frac = std::clamp(durabilityFrac, 0.f, 1.f);
    return std::max(1u, (u32)std::lround((f32)price * frac));
}

namespace {

/// Ячейку можно продать: сумка или пояс, а не надетое.
bool sellableSlot(u32 slot) {
    return slot < INV_HOTBAR_OFFSET + INV_HOTBAR_SLOTS;
}

} // namespace

Quote quoteSell(ecs::Registry& reg,
                ecs::Entity playerEntity,
                ecs::Entity traderEntity,
                u16 itemId, u16 count, u32 slot)
{
    Quote q;

    auto* inv  = reg.get<Inventory>(playerEntity);
    auto* wal  = reg.get<Wallet>(playerEntity);
    auto* tinv = reg.get<TradeInventory>(traderEntity);
    if (!inv || !wal || !tinv) return q;              // NoEntry

    auto* entry = tinv->find(itemId);
    const settlement::Settlement* market = marketOf(reg, traderEntity);
    if (!entry || !entry->isSellable || !market) {
        q.result = TradeResult::NotAllowed;
        return q;
    }

    const Quote price = dealPrice(market, *entry, tierOf(reg, playerEntity, traderEntity), false, count);
    q.unitPrice = price.unitPrice;
    q.total     = price.total;
    // Выбранная вещь — по её износу (INTEG-006): штучные вещи изнашиваются
    // поодиночке, и стопка у них — одна штука.
    if (slot != ANY_SLOT) {
        if (!sellableSlot(slot) || inv->at(slot).itemId != itemId || inv->at(slot).count < count) {
            q.result = TradeResult::NotEnoughItems;
            return q;
        }
        const f32 frac = inv->at(slot).durabilityFrac();
        if (frac < 1.f) {
            q.unitPrice = wornPrice(q.unitPrice, frac);
            q.total     = wornPrice((u32)std::min<u64>(q.total, 0xFFFFFFFFull), frac);
        }
    }

    if (count == 0) { q.result = TradeResult::Ok; return q; }

    if (inv->countOf(itemId) < count) {
        q.result = TradeResult::NotEnoughItems;
        return q;
    }
    // Платит деревня своими монетами, и кладёт туда, где есть место.
    if (market->stockOf(ITEM_GOLD_COIN) < q.total) {
        q.result = TradeResult::NotEnoughGold;
        return q;
    }
    if ((u64)market->stockOf(itemId) + count > market->capacityOf(itemId)) {
        q.result = TradeResult::NoRoom;
        return q;
    }

    q.result = TradeResult::Ok;
    return q;
}

// ============================================================
// Buy
// ============================================================
TradeResult buy(ecs::Registry& reg,
                ecs::Entity playerEntity,
                ecs::Entity traderEntity,
                u16 itemId, u16 count)
{
    if (count == 0) return TradeResult::Ok;

    const Quote q = quoteBuy(reg, playerEntity, traderEntity, itemId, count);
    if (q.result != TradeResult::Ok) return q.result;

    auto* inv  = reg.get<Inventory>(playerEntity);
    auto* wal  = reg.get<Wallet>(playerEntity);
    settlement::Settlement* market = marketOf(reg, traderEntity);
    if (!inv || !wal || !market) return TradeResult::NoEntry;

    // ---- Транзакция: предметы со склада — в сумку, золото — в монеты ----
    ItemStack s;
    s.itemId = itemId;
    s.count  = count;
    const auto addRes = inv->addStack(s);
    const u16 bought = (u16)addRes.added;
    // Влезло меньше, чем спрошено (сумка проверена, но на всякий
    // случай), — платят за то, что взято, теми же ценами по штукам.
    const u64 totalCost = bought == count
        ? q.total
        : dealPrice(market, *reg.get<TradeInventory>(traderEntity)->find(itemId),
                    tierOf(reg, playerEntity, traderEntity), true, bought).total;
    wal->spend(totalCost);
    const TradeEntry& sold = *reg.get<TradeInventory>(traderEntity)->find(itemId);
    if (sold.fromOwn) {
        // Личная вещь (3.2.9): из запаса жителя, монеты — ему же.
        if (settlement::Resident* owner = ownerOf(reg, traderEntity)) {
            settlement::takeStock(owner->own, itemId, bought);
            settlement::addStock(owner->own, ITEM_GOLD_COIN, (u32)totalCost);
        }
    } else {
        // Вещь торговца — не со склада: склад деревни её не теряет.
        if (sold.fromStock) market->take(itemId, bought);
        market->put(ITEM_GOLD_COIN, (u32)totalCost);
    }
    market->touched = true;

    LOGI("Trade: куплено %u x itemId=%u за %llu g",
         (unsigned)count, (unsigned)itemId,
         (unsigned long long)totalCost);

    return TradeResult::Ok;
}

// ============================================================
// Sell
// ============================================================
TradeResult sell(ecs::Registry& reg,
                 ecs::Entity playerEntity,
                 ecs::Entity traderEntity,
                 u16 itemId, u16 count, u32 slot)
{
    if (count == 0) return TradeResult::Ok;

    const Quote q = quoteSell(reg, playerEntity, traderEntity, itemId, count, slot);
    if (q.result != TradeResult::Ok) return q.result;

    auto* inv  = reg.get<Inventory>(playerEntity);
    auto* wal  = reg.get<Wallet>(playerEntity);
    settlement::Settlement* market = marketOf(reg, traderEntity);
    if (!inv || !wal || !market) return TradeResult::NoEntry;

    const u64 totalGain = q.total;

    // ---- Транзакция ----
    // Выбранная ячейка — она и уходит (INTEG-006); без выбора — первая
    // такая вещь.
    const ItemStack before = slot != ANY_SLOT ? inv->at(slot) : ItemStack{};
    u16 removed = slot != ANY_SLOT ? inv->removeFromSlot(slot, count) : inv->removeItem(itemId, count);
    if (removed < count) {
        // Не смогли удалить всё — вернём в инвентарь то, что удалили
        // (это не должно произойти после проверки, но защищаемся).
        if (slot != ANY_SLOT) {
            ItemStack back = before;
            back.count = removed;
            inv->putStack(slot, back);
        } else {
            ItemStack back;
            back.itemId = itemId;
            back.count  = removed;
            inv->addStack(back);
        }
        return TradeResult::NotEnoughItems;
    }

    // ---- Предметы — на склад, монеты склада — в кошелёк ----
    market->put(itemId, removed);
    market->take(ITEM_GOLD_COIN, (u32)totalGain);
    wal->receive(totalGain);
    market->touched = true;

    LOGI("Trade: продано %u x itemId=%u за %llu g",
         (unsigned)count, (unsigned)itemId,
         (unsigned long long)totalGain);

    return TradeResult::Ok;
}

} // namespace trade
