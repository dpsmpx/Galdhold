/**
 * @file memory.cpp
 * @brief Поселение: связи жителей и память о событиях (memory.h).
 */
#include "memory.h"
#include "profession.h"
#include "../content/identity.h"
#include "../content/random_streams.h"
#include "../world/features.h"
#include <algorithm>
#include <utility>
#include <vector>

namespace settlement {

namespace {

/// Как событие весит и сколько помнится. Вес — сотни, чтобы давность
/// дробила его без плавающей точки.
struct Weight {
    u32 base;      ///< значимость свежего события о чужом
    u64 horizon;   ///< сколько суток помнится; 0 — пока длится
};

constexpr Weight WEIGHTS[(u32)MemoryKind::Count] = {
    { 0,   0 },    // None
    { 100, 30 },   // Killed
    { 90,  30 },   // Starved
    { 40,  10 },   // CaravanLost
    { 30,  14 },   // Left
    { 25,  7 },    // Arrived
    { 60,  0 },    // Hunger — пока голод
    { 35,  20 },   // SiteGone
    // Добрая весть помнится не дольше беды: месяц говорят, потом
    // забывают. Слабее убийства своего, сильнее пропавшего каравана.
    { 50,  30 },   // BossSlain
    // Новый староста или торговец — заметная весть, но слабее гибели,
    // из-за которой он им стал: та помнится сама.
    { 45,  20 },   // TookOver
};

/// Во сколько раз связь усиливает событие.
constexpr u32 BOND_MULT[] = { 1, 2, 3, 4, 3 };   // None, Colleague, Neighbor, Friend, Self
static_assert(sizeof(BOND_MULT) / sizeof(BOND_MULT[0]) == (usize)Bond::Self + 1, "по множителю на связь");

const Resident* find(const Settlement& s, u64 key) {
    for (const Resident& r : s.residents)
        if (r.key == key) return &r;
    return nullptr;
}

/// Вес события с давностью: свежее — целиком, к концу срока — к нулю.
u32 weigh(MemoryKind k, Bond b, u64 day, u64 today) {
    const Weight& w = WEIGHTS[(u32)k];
    u64 horizon = w.horizon;
    // Смерть близкого помнится вдвое дольше.
    if ((k == MemoryKind::Killed || k == MemoryKind::Starved) &&
        (b == Bond::Friend || b == Bond::Neighbor))
        horizon *= 2;
    const u64 full = (u64)w.base * BOND_MULT[(u32)b];
    if (horizon == 0) return (u32)full;
    const u64 age = today > day ? today - day : 0;
    if (age >= horizon) return 0;
    return (u32)(full * (horizon - age) / horizon);
}

} // namespace

void pairFriends(Settlement& s) {
    s.friends.clear();
    // Порядок — по броску из ключа жителя, а не по номеру: иначе
    // дружили бы всегда староста с торговцем.
    std::vector<std::pair<u64, u64>> order;   // бросок, ключ
    order.reserve(s.residents.size());
    for (const Resident& r : s.residents) {
        if (r.newcomer) continue;
        const u64 id = content::residentIdentity(s.worldSeed, r.key);
        order.push_back({ content::aspectOf(id, content::RAND_ID_FRIEND), r.key });
    }
    std::sort(order.begin(), order.end());
    for (usize i = 0; i + 1 < order.size(); i += 2)
        s.friends.push_back({ order[i].second, order[i + 1].second });
}

u64 friendOf(const Settlement& s, u64 key) {
    for (const auto& [a, b] : s.friends) {
        if (a == key) return b;
        if (b == key) return a;
    }
    return 0;
}

Bond bondOf(const Settlement& s, u64 self, u64 other) {
    if (self == 0 || other == 0) return Bond::None;
    if (self == other) return Bond::Self;
    if (friendOf(s, self) == other) return Bond::Friend;
    const Resident* a = find(s, self);
    const Resident* b = find(s, other);
    if (!a || !b) return Bond::None;
    // Соседи — хозяева соседних участков кольца.
    if (a->house != NO_HOUSE && b->house != NO_HOUSE && !a->newcomer && !b->newcomer) {
        const u32 n = world::villagePlotCount(s.site);
        if (n > 1 && ((a->house + 1u) % n == b->house || (b->house + 1u) % n == a->house))
            return Bond::Neighbor;
    }
    if (a->job == b->job) return Bond::Colleague;
    return Bond::None;
}

Memory recall(const Settlement& s, u64 key, u64 today) {
    Memory best;
    EventId bestId = 0;
    const Resident* self = find(s, key);
    auto consider = [&](MemoryKind k, Bond b, u64 day, u64 about, EventId id) {
        const u32 w = weigh(k, b, day, today);
        if (w == 0) return;
        // Значимее; при равном — позже; при равных сутках — больший
        // номер события: ответ один при любом порядке журнала.
        if (w > best.weight || (w == best.weight && (day > best.day || (day == best.day && id > bestId)))) {
            best = { k, b, day, about, w };
            bestId = id;
        }
    };
    for (const Event& e : s.journal) {
        switch (e.type) {
            case EventType::ResidentKilled:
            case EventType::TakenByBeasts:   // как по убитому (INTEG-009)
                if (e.target != key) consider(MemoryKind::Killed, bondOf(s, key, e.target), e.day, e.target, e.id);
                break;
            case EventType::Starved:
                if (e.target != key) consider(MemoryKind::Starved, bondOf(s, key, e.target), e.day, e.target, e.id);
                break;
            case EventType::CaravanLost:
                consider(MemoryKind::CaravanLost, Bond::None, e.day, 0, e.id);
                break;
            case EventType::Left:
                // Ушедшего в поселении уже нет: остаётся только дружба.
                consider(MemoryKind::Left, friendOf(s, key) == e.target ? Bond::Friend : Bond::None,
                         e.day, e.target, e.id);
                break;
            case EventType::Arrived:
                consider(MemoryKind::Arrived, bondOf(s, key, e.target), e.day, e.target, e.id);
                break;
            case EventType::BossSlain:
                consider(MemoryKind::BossSlain, Bond::None, e.day, 0, e.id);
                break;
            case EventType::Inherited:
                consider(MemoryKind::TookOver, bondOf(s, key, e.target), e.day, e.target, e.id);
                break;
            case EventType::SiteExhausted: {
                // Опустело место его работы — это о нём самом.
                const bool mine = self && professions().get(self->job).site == (SiteKind)e.target;
                consider(MemoryKind::SiteGone, mine ? Bond::Self : Bond::None, e.day, 0, e.id);
                break;
            }
            default:
                break;
        }
    }
    if (s.hungerDays > 0) consider(MemoryKind::Hunger, Bond::None, today, 0, s.hunger);
    return best;
}

bool grieves(const Settlement& s, u64 key, u64 today) {
    for (const Event& e : s.journal) {
        if (e.type != EventType::ResidentKilled && e.type != EventType::Starved &&
            e.type != EventType::TakenByBeasts) continue;
        if (e.target == key || e.day + GRIEF_DAYS <= today) continue;
        const Bond b = bondOf(s, key, e.target);
        if (b == Bond::Friend || b == Bond::Neighbor) return true;
    }
    return false;
}

Memory recall(const Settlements& all, SettlementId home, u64 key) {
    const Settlement* s = all.find(home);
    return s ? recall(*s, key, dayOf(all.time())) : Memory{};
}

bool grieves(const Settlements& all, SettlementId home, u64 key) {
    const Settlement* s = all.find(home);
    return s && grieves(*s, key, dayOf(all.time()));
}

const char* memoryKindName(MemoryKind k) {
    switch (k) {
        case MemoryKind::None:        return "none";
        case MemoryKind::Killed:      return "killed";
        case MemoryKind::Starved:     return "starved";
        case MemoryKind::CaravanLost: return "caravan_lost";
        case MemoryKind::Left:        return "left";
        case MemoryKind::Arrived:     return "arrived";
        case MemoryKind::Hunger:      return "hunger";
        case MemoryKind::SiteGone:    return "site_gone";
        case MemoryKind::BossSlain:   return "boss_slain";
        default:                      return "?";
    }
}

const char* bondName(Bond b) {
    switch (b) {
        case Bond::None:      return "none";
        case Bond::Colleague: return "colleague";
        case Bond::Neighbor:  return "neighbor";
        case Bond::Friend:    return "friend";
        case Bond::Self:      return "self";
        default:              return "?";
    }
}

} // namespace settlement
