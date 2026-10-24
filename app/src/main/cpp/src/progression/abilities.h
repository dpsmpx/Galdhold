/**
 * @file abilities.h
 * @brief Прогрессия: способности, которые получают, а не имеют с начала.
 *
 * Решение автора 8 октября 2026 (ROADMAP, «Первые пять минут»): «кнопки
 * — не просто интерфейс; многие функции даются сразу, и это нехорошо».
 * Движение, удар, добыча, взаимодействие, сумка и камера — с начала;
 * защита, парирование, финишер и рывок — получаются по ходу игры, и
 * кнопка появляется вместе со способностью.
 *
 * Компонент участника, а не поле игрока: в кооперативе у каждого свои
 * способности (Р3), и сохранение пишет их вместе с участником.
 */
#pragma once
#include "../core/types.h"

namespace progression {

/// Способность, которую получают. Значения — биты в сохранении: не
/// переставлять.
enum Ability : u8 {
    /// Защита: приходит вместе с первым оружием от стража.
    ABILITY_GUARD    = 1u << 0,
    /// Парирование: учит страж. До этого защита только принимает удар.
    ABILITY_PARRY    = 1u << 1,
    /// Финишер: открывает кузнец, объяснив Резонанс, — его «Попробую»
    /// (ROADMAP 3.4.1, раздел 5, фаза 4; ответ автора 24 октября 2026).
    /// До этого полная шкала только звенит.
    ABILITY_FINISHER = 1u << 2,
    /// Рывок: награда главы «Старая сторожевая башня»; прокачка — после
    /// выпуска.
    ABILITY_DASH     = 1u << 3,
};
constexpr u8 ABILITY_ALL = ABILITY_GUARD | ABILITY_PARRY | ABILITY_FINISHER | ABILITY_DASH;

struct Abilities {
    u8 known = 0;
    /// Первое проявление Резонанса — всплеск в первом бою — уже было:
    /// второй раз оно не случается.
    bool resonanceAwoken = false;
    /// Кузнец уже объяснил, что это было (ROADMAP 3.4.1, раздел 5, фазы
    /// 2–4; решение автора 18 октября 2026): второй раз не объясняет.
    bool resonanceTaught = false;
    /// Первый настоящий финишер уже был (3.4.1, фаза 5): следующие —
    /// обычные, без мига остановки и своего аккорда.
    bool firstFinisherDone = false;

    /// Получено, но игроку ещё не сказано; всплеск, ещё не показанный.
    /// Забирает представление (takeFresh, takeAwakening) — симуляция
    /// только отмечает. В сохранение не идут: сказать можно и после
    /// загрузки, а повторять сказанное незачем.
    u8   fresh = 0;
    bool awakeningFresh = false;
    bool firstReleaseFresh = false;   ///< первый финишер, ещё не названный

    bool has(Ability a) const { return (known & a) != 0; }
    /// Дать способность. true — получена только что.
    bool grant(Ability a) {
        if (has(a)) return false;
        known = (u8)(known | a);
        fresh = (u8)(fresh | a);
        return true;
    }
    /// Первое проявление Резонанса. true — только что.
    bool awaken() {
        if (resonanceAwoken) return false;
        resonanceAwoken = awakeningFresh = true;
        return true;
    }
    u8 takeFresh() { const u8 f = fresh; fresh = 0; return f; }
    bool takeAwakening() { const bool a = awakeningFresh; awakeningFresh = false; return a; }
    bool takeFirstRelease() { const bool a = firstReleaseFresh; firstReleaseFresh = false; return a; }
};

/// Имя способности в файлах контента («dash»); nullptr — не способность.
const char* abilityId(Ability a);
/// Способность по имени из файла; 0 — такой нет.
u8 abilityById(const char* id);

} // namespace progression
