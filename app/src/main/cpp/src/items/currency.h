/**
 * @file currency.h
 * @brief Предметы: определения, инвентарь, лут, подбор, использование.
 */
#pragma once
#include "../core/types.h"

namespace items {

/// Знак монеты после суммы: общий знак валюты Юникода (U+00A4), в
/// шрифте интерфейса — залитый диск. Одинаков на всех языках: буква
/// «з» в шрифте 5x7 читалась как цифра 3 (docs/audits/UI_UX_AUDIT_V1.md,
/// И3).
inline constexpr const char* COIN_MARK = "\xC2\xA4";

/// Компонент «кошелёк». У игрока — один.
/// У торговцев — тоже есть запас золота, для покупки у игрока.
struct Wallet {
    u64 gold = 0;

    bool canAfford(u64 amount) const { return gold >= amount; }

    /// Возвращает true, если списание прошло.
    bool spend(u64 amount) {
        if (amount > gold) return false;
        gold -= amount;
        return true;
    }

    void receive(u64 amount) {
        gold += amount;
    }

    /// Форматирование для UI: «1 234 ¤», где ¤ — знак монеты.
    void format(char* buf, usize bufSize) const;
};

} // namespace items
