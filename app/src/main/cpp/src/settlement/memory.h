/**
 * @file memory.h
 * @brief Поселение: с кем житель связан и что он помнит (ROADMAP,
 * «Повседневная жизнь жителей», шаги 9–10; AAA-ROADMAP, Q5).
 *
 * Память — вид на журнал поселения (Settlement::journal), который и так
 * пишется в сохранение, а не вторая запись: что житель помнит, заново
 * считается из журнала, связей и сегодняшних суток у любого, кто
 * спрашивает, — после загрузки тоже. Связи — из базы поселения:
 * друзья — пары жителей базы по ключу (pairFriends), соседи — хозяева
 * соседних участков (Resident::house, world::houseOwners), товарищи —
 * одно ремесло. Ничего из этого не пишется.
 *
 * Каждый помнит одно — самое значимое для себя событие: вес — по виду
 * события, по связи с тем, о ком оно, и по давности; у вида свой срок,
 * смерть друга и соседа помнится вдвое дольше. Видно игроку в
 * приветствии жителя (npc::startDialogue) и в горе: у кого убили или
 * уморил голод друга или соседа, тот GRIEF_DAYS суток не выходит на
 * вечерний сбор — дольше деревенской тревоги (npc::ALARM_DAYS).
 */
#pragma once
#include "../core/types.h"
#include "settlement.h"

namespace settlement {

/// Как житель связан с тем, о ком событие.
enum class Bond : u8 {
    None = 0,
    Colleague,   ///< одно ремесло
    Neighbor,    ///< хозяева соседних участков
    Friend,      ///< пара по ключу (pairFriends)
    Self,        ///< событие о нём самом
};

/// Что житель помнит.
enum class MemoryKind : u8 {
    None = 0,
    Killed,       ///< жителя убили
    Starved,      ///< житель умер от голода
    CaravanLost,  ///< караван пропал в пути
    Left,         ///< житель ушёл к соседям
    Arrived,      ///< житель пришёл от соседей
    Hunger,       ///< еды не хватает сейчас
    SiteGone,     ///< место добычи опустело навсегда
    BossSlain,    ///< хозяина подземелья рядом одолели
    TookOver,     ///< житель принял дело погибшего (SETL-004)
    Count
};

struct Memory {
    MemoryKind kind = MemoryKind::None;
    Bond       bond = Bond::None;
    u64        day = 0;      ///< сутки события
    u64        about = 0;    ///< ключ жителя, о ком событие; 0 — о деревне
    u32        weight = 0;   ///< значимость; 0 — не помнит ничего
};

/// Сколько суток после смерти друга или соседа житель сидит дома
/// вечером.
constexpr u64 GRIEF_DAYS = 6;

/// Друг жителя `key`; 0 — друга нет.
u64 friendOf(const Settlement& s, u64 key);

/// Связь жителя `self` с жителем `other` того же поселения.
Bond bondOf(const Settlement& s, u64 self, u64 other);

/// Самое значимое, что житель `key` помнит на сутки `today`.
Memory recall(const Settlement& s, u64 key, u64 today);

/// Горюет ли житель: друга или соседа убили или он умер от голода не
/// раньше чем GRIEF_DAYS суток назад.
bool grieves(const Settlement& s, u64 key, u64 today);

/// Пары друзей из жителей базы (settlement::baseline): порядок — по
/// ключу жителя, пары — подряд; нечётный — без друга.
void pairFriends(Settlement& s);

/// То же — по поселению `home` в `Settlements` на их время; не
/// построено — ничего.
Memory recall(const Settlements& all, SettlementId home, u64 key);
bool grieves(const Settlements& all, SettlementId home, u64 key);

const char* memoryKindName(MemoryKind k);
const char* bondName(Bond b);

} // namespace settlement
