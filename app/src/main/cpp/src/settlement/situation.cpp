/**
 * @file situation.cpp
 * @brief Поселение: обстоятельства из записи (situation.h).
 */
#include "situation.h"
#include "../content/identity.h"
#include "../content/random_streams.h"
#include "../items/item_def.h"
#include "../sim/keyed_random.h"
#include <algorithm>

namespace settlement {

namespace {

/// Чем живёт работник этой профессии; Count — не работник хозяйства
/// (староста, стража).
Livelihood livelihoodOf(Profession p) {
    switch (p) {
        case Profession::Farmer:     return Livelihood::Farming;
        case Profession::Woodcutter: return Livelihood::Forestry;
        case Profession::Miner:      return Livelihood::Mining;
        case Profession::Hunter:     return Livelihood::Hunting;
        case Profession::Smith:
        case Profession::Healer:
        case Profession::Trader:
        case Profession::Innkeeper:
        case Profession::Master:     return Livelihood::Crafts;
        default:                     return Livelihood::Count;
    }
}

/// Бросок между равно правдоподобными: какой из n. Ключ — поселения,
/// `what` разводит решения (опора, нужда).
u32 pickAmong(const Settlement& s, u32 n, u64 what) {
    if (n <= 1) return 0;
    const u64 id = content::settlementIdentity(s.worldSeed, s.id);
    return sim::belowOf(content::aspectOf(id, content::RAND_ID_SITUATION, what), n);
}

u8 levelOf(u64 n) { return (u8)std::min<u64>(3, n); }

} // namespace

Situation situationOf(const Settlement& s, const world::TerrainGenerator* terrain) {
    Situation out;
    const u64 today = dayOf(s.simulatedTo);
    const u64 since = today > SITUATION_RECENT_DAYS ? today - SITUATION_RECENT_DAYS : 0;

    // ---- Опора хозяйства: работа, у которой больше всех рук ----
    u32 hands[(u32)Livelihood::Count] = {};
    for (const Resident& r : s.residents) {
        if (!r.alive) continue;
        const Livelihood l = livelihoodOf(r.job);
        if (l != Livelihood::Count) ++hands[(u32)l];
    }
    u32 most = 0;
    for (u32 h : hands) most = std::max(most, h);
    // Правдоподобные: у кого рук больше всех; работников нет вовсе
    // (остались староста и стража) — то, для чего у деревни есть место
    // добычи (professions.toml: site), и ремесло.
    bool plausible[(u32)Livelihood::Count] = {};
    if (most > 0) {
        for (u32 l = 0; l < (u32)Livelihood::Count; ++l) plausible[l] = hands[l] == most;
    } else {
        plausible[(u32)Livelihood::Crafts] = true;
        for (u32 p = 0; p < (u32)Profession::Count; ++p) {
            const SiteKind k = professions().get((Profession)p).site;
            const Site* site = k == SiteKind::None ? nullptr : s.siteOf(k);
            const Livelihood l = livelihoodOf((Profession)p);
            if (site && site->max > 0 && l != Livelihood::Count) plausible[(u32)l] = true;
        }
    }
    Livelihood tied[(u32)Livelihood::Count];
    u32 nTied = 0;
    for (u32 l = 0; l < (u32)Livelihood::Count; ++l)
        if (plausible[l]) tied[nTied++] = (Livelihood)l;
    out.livelihood = tied[pickAmong(s, nTied, 0)];

    // ---- Нужда: еда, работа, прочее — по важности ----
    u64 food = 0, foodWanted = 0;
    u16 worstFood = 0;
    u64 worstFoodGap = 0;
    for (const Stock& st : s.capacity) {
        if (!items::items().isFood(st.itemId)) continue;
        const u32 want = s.reserveOf(st.itemId);
        const u32 have = s.stockOf(st.itemId);
        foodWanted += want;
        if (want > have && want - have > worstFoodGap) { worstFoodGap = want - have; worstFood = st.itemId; }
    }
    for (const Stock& st : s.stock)
        if (items::items().isFood(st.itemId)) food += st.count;

    if (s.hungerDays > 0) {
        out.need = Need::Food;
        out.needLevel = s.hungerDays + 1 >= STARVE_DAYS ? 3 : 2;
        out.needItem = worstFood;
    } else if (foodWanted > 0 && food < foodWanted) {
        out.need = Need::Food;
        out.needLevel = food * 2 < foodWanted ? 2 : 1;
        out.needItem = worstFood;
    }

    if (out.need == Need::None) {
        // Работы нет: место живого работника опустело навсегда (то же
        // правило, по которому он уходит к соседу, — siteExhausted).
        // Сильнее всего — если это место опоры хозяйства.
        for (const Resident& r : s.residents) {
            if (!r.alive) continue;
            const SiteKind k = professions().get(r.job).site;
            const Site* site = k == SiteKind::None ? nullptr : s.siteOf(k);
            if (!site || site->max == 0 || !siteExhausted(*site)) continue;
            out.need = Need::Work;
            out.needLevel = std::max<u8>(out.needLevel,
                                         livelihoodOf(r.job) == out.livelihood ? 3 : 2);
        }
    }

    if (out.need == Need::None) {
        // Прочее: предмет с нормой запаса, которого меньше половины
        // желаемого. Сильнее всего — у кого доля меньше; равные —
        // броском.
        u16 cand[16];
        u32 nCand = 0;
        u64 bestHave = 1, bestWant = 0;   // доля have/want, меньше — хуже
        for (const Stock& st : s.capacity) {
            if (items::items().isFood(st.itemId)) continue;
            const u32 want = s.reserveOf(st.itemId);
            if (want == 0) continue;
            const u32 have = s.stockOf(st.itemId);
            if ((u64)have * 2 >= want) continue;
            // have/want < bestHave/bestWant
            if (nCand == 0 || (u64)have * bestWant < bestHave * want) {
                nCand = 0; bestHave = have; bestWant = want;
            } else if ((u64)have * bestWant != bestHave * want) {
                continue;
            }
            if (nCand < 16) cand[nCand++] = st.itemId;
        }
        if (nCand > 0) {
            out.need = Need::Goods;
            out.needItem = cand[pickAmong(s, nCand, 1)];
            out.needLevel = bestHave == 0 ? 2 : 1;
        }
    }

    // ---- Достаток: еды не меньше полутора норм, и ни в чём нужды ----
    out.plenty = out.need == Need::None && foodWanted > 0 && food * 2 >= foodWanted * 3;

    // ---- Угроза: насилие, дороги, звери — по силе ----
    // Освобождённой деревне (С3, Settlement::freed) не грозит то, что
    // было известно до дня освобождения, и не грозят звери логова по
    // соседству: стража уходит с околицы. Новое — снова угроза. Так же
    // не грозит беда, на которую ответили поручением (3.2.1, шаг 9;
    // EventType::Answered): убитого не вернуть, но за него ответили.
    // Унесённые зверями логова (INTEG-009; решение автора 2 ноября 2026)
    // — беда зверей: на неё отвечают, проредив логово (ключ ответа — его
    // ячейка), и от их числа угроза «звери» сильнее.
    u64 killed = 0, lost = 0, left = 0, arrived = 0, starved = 0, taken = 0;
    for (const Event& e : s.journal) {
        if (e.day < since) continue;
        const bool done = (s.freed != 0 && e.day < s.freed) ||
                          ((e.type == EventType::ResidentKilled || e.type == EventType::CaravanLost) &&
                           answered(s, e.id)) ||
                          (e.type == EventType::TakenByBeasts && answered(s, e.source, e.day));
        switch (e.type) {
            case EventType::ResidentKilled: if (!done) ++killed; break;
            case EventType::TakenByBeasts:  if (!done) ++taken;  break;
            case EventType::CaravanLost:    if (!done) ++lost;   break;
            case EventType::Left:           ++left;    break;
            case EventType::Arrived:        ++arrived; break;
            case EventType::Starved:        ++starved; break;
            default: break;
        }
    }
    // Звери логова, которых проредили по поручению, притихли на
    // SITUATION_RECENT_DAYS — ключ ответа — ячейка логова.
    // Логова по соседству — из базы (Settlement::lairs): те же, что
    // уносят жителей в сутках (threatToll).
    u8 beasts = 0;
    if (terrain && s.freed == 0)
        for (const SettlementId l : s.lairs)
            if (!answered(s, l, since)) { beasts = 1; break; }
    if (taken > 0) beasts = std::max<u8>(beasts, levelOf(taken));
    // По силе; при равной — насилие, потом дороги, потом звери: то, что
    // уже случилось, весомее того, что может случиться.
    if (killed > 0)                        { out.threat = Threat::Violence; out.threatLevel = levelOf(killed); }
    if (lost > 0 && levelOf(lost) > out.threatLevel) { out.threat = Threat::Roads; out.threatLevel = levelOf(lost); }
    if (beasts > out.threatLevel)          { out.threat = Threat::Beasts; out.threatLevel = beasts; }

    // ---- Движение: кто пришёл против тех, кого не стало ----
    const u64 gone = left + starved + killed + taken;
    if (arrived > gone)      out.trend = Trend::Growing;
    else if (gone > arrived) out.trend = Trend::Declining;
    return out;
}

bool answered(const Settlement& s, u64 key, u64 fromDay) {
    for (const Event& a : s.journal)
        if (a.type == EventType::Answered && a.target == key && a.day >= fromDay) return true;
    return false;
}

const char* needName(Need v) {
    switch (v) {
        case Need::None:  return "none";
        case Need::Food:  return "food";
        case Need::Goods: return "goods";
        case Need::Work:  return "work";
        default:          return "?";
    }
}

const char* threatName(Threat v) {
    switch (v) {
        case Threat::None:     return "none";
        case Threat::Beasts:   return "beasts";
        case Threat::Violence: return "violence";
        case Threat::Roads:    return "roads";
        default:               return "?";
    }
}

} // namespace settlement
