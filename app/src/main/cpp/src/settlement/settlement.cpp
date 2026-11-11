/**
 * @file settlement.cpp
 * @brief Поселение: состояние деревни как данные — жители, склад, время.
 */
// Места угодий и жителей деревни выводятся из зерна — часть мира, и
// мир одинаков бит в бит на любой платформе (DECISIONS Р2): строгая
// плавающая точка до всех включений, углы — dmath (core/det_math.h).
#include "../core/det_math.h"
STRICT_FP_BEGIN
#include "settlement.h"
#include "situation.h"
#include "stocks.h"
#include "memory.h"
#include "../content/random_streams.h"
#include "../core/log.h"
#include "../items/gathering.h"
#include "../items/item_def.h"
#include "../npc/npc_def.h"
#include "../npc/npc_spawner.h"
#include "../save/save_format.h"
#include "../sim/keyed_random.h"
#include "../world/chunk.h"
#include "../world/day_cycle.h"
#include "../world/flora.h"
#include "../world/interiors.h"
#include "../world/terrain.h"
#include "../core/job_system.h"
#include <algorithm>
#include <atomic>
#include <thread>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <vector>

namespace settlement {

void addStock(std::vector<Stock>& stock, u16 itemId, u32 count) {
    if (itemId == 0 || count == 0) return;
    auto it = std::lower_bound(stock.begin(), stock.end(), itemId,
                               [](const Stock& s, u16 id) { return s.itemId < id; });
    if (it != stock.end() && it->itemId == itemId) it->count += count;
    else stock.insert(it, Stock{ itemId, count });
}

void takeStock(std::vector<Stock>& stock, u16 itemId, u32 count) {
    for (auto it = stock.begin(); it != stock.end(); ++it) {
        if (it->itemId != itemId) continue;
        it->count -= std::min(it->count, count);
        if (it->count == 0) stock.erase(it);
        return;
    }
}

u32 Settlement::alive() const {
    u32 n = 0;
    for (const Resident& r : residents) n += r.alive ? 1u : 0u;
    return n;
}

u32 Settlement::count(Profession p) const {
    u32 n = 0;
    for (const Resident& r : residents) n += (r.alive && r.job == p) ? 1u : 0u;
    return n;
}

u32 Settlement::stockOf(u16 itemId) const {
    for (const Stock& s : stock) if (s.itemId == itemId) return s.count;
    return 0;
}

u32 Settlement::heldOf(u16 itemId) const {
    u32 n = stockOf(itemId);
    for (const Resident& r : residents) {
        for (const Stock& c : r.carrying) if (c.itemId == itemId) n += c.count;
        for (const Stock& c : r.brought) if (c.itemId == itemId) n += c.count;
    }
    return n;
}

const Resident* Settlement::resident(u64 key) const {
    for (const Resident& r : residents) if (r.key == key) return &r;
    return nullptr;
}

Resident* Settlement::resident(u64 key) {
    for (Resident& r : residents) if (r.key == key) return &r;
    return nullptr;
}

u32 Settlement::reserveOf(u16 itemId) const {
    u32 n = 0;
    for (const Resident& r : residents) {
        if (!r.alive) continue;
        for (const Stock& s : professions().get(r.job).reserve)
            if (s.itemId == itemId) n += s.count;
    }
    return n;
}

u32 gatherersOf(const Settlement& s) {
    // Доля — в тысячных: одно и то же число на любой машине.
    const u32 permille = (u32)(items::gathering().villagers.share * 1000.f + 0.5f);
    u32 free = 0;
    for (const Resident& r : s.residents)
        if (r.alive && r.job != Profession::Guard) ++free;
    return (free * permille + 500u) / 1000u;
}

u32 Settlement::capacityOf(u16 itemId) const {
    for (const Stock& s : capacity) if (s.itemId == itemId) return s.count;
    return STORE_MIN;
}

u32 wantedOf(const Settlement& s, u16 itemId) {
    const u32 r = s.reserveOf(itemId);
    return r > 0 ? r : std::max(1u, s.capacityOf(itemId) / 3u);
}

u32 needPermille(u32 stock, u32 wanted) {
    const u64 w = std::max(1u, wanted), st = stock;
    if (st <= w) return (u32)(2000 - 1000 * st / w);
    if (st >= 2 * w) return 500;
    return (u32)(1000 - 500 * (st - w) / w);
}

namespace {

/// Цена при известном желаемом — без перебора норм на каждую штуку.
u32 priceWith(u16 itemId, u32 stock, u32 wanted) {
    const u64 value = std::max(1u, items::items().value(itemId));
    const u64 p = (value * needPermille(stock, wanted) + 500) / 1000;
    return (u32)std::max<u64>(1, p);
}

} // namespace

u32 priceAt(const Settlement& s, u16 itemId, u32 stock) {
    return priceWith(itemId, stock, wantedOf(s, itemId));
}

Site* Settlement::siteOf(SiteKind k) {
    for (Site& s : sites) if (s.kind == k) return &s;
    return nullptr;
}

const Site* Settlement::siteOf(SiteKind k) const {
    for (const Site& s : sites) if (s.kind == k) return &s;
    return nullptr;
}

namespace {

/// Вид и профессия жителя по его месту в деревне (world::Household).
/// Состав деревни и ремесло селянина с рождения — правило генератора
/// (world::villageRoster, settlerCraft): по нему же обставлены дома.
u16 npcTypeOf(world::Household h) {
    switch (h) {
        case world::Household::Elder:  return npc::NPC_QUEST_GIVER;
        case world::Household::Trader: return npc::NPC_TRADER;
        case world::Household::Smith:  return npc::NPC_BLACKSMITH;
        case world::Household::Healer: return npc::NPC_HEALER;
        case world::Household::Guard:  return npc::NPC_GUARD;
        case world::Household::Innkeeper: return npc::NPC_INNKEEPER;
        case world::Household::Master:    return npc::NPC_CRAFTSMAN;
        default:                       return npc::NPC_VILLAGER;
    }
}

Profession professionOf(world::Household h) {
    switch (h) {
        case world::Household::Elder:      return Profession::Elder;
        case world::Household::Trader:     return Profession::Trader;
        case world::Household::Smith:      return Profession::Smith;
        case world::Household::Healer:     return Profession::Healer;
        case world::Household::Guard:      return Profession::Guard;
        case world::Household::Woodcutter: return Profession::Woodcutter;
        case world::Household::Miner:      return Profession::Miner;
        case world::Household::Hunter:     return Profession::Hunter;
        case world::Household::Innkeeper:  return Profession::Innkeeper;
        case world::Household::Master:     return Profession::Master;
        default:                           return Profession::Farmer;
    }
}

/// Места добычи по укладу: поле, лес, рудник, угодья. Запас и прибавка
/// за сутки — в единицах, одна единица — одна принесённая штука.
///
/// Поле отрастает за сутки целиком: оно ограничивает, сколько
/// земледельцев в деле, а не сколько они соберут за всё время. Рудник
/// не восстанавливается вовсе.
std::vector<Site> sitesOf(const world::TerrainGenerator& terrain, const world::VillageSite& v,
                          u64 worldSeed, SettlementId id)
{
    const world::VillageStyle style = v.style;
    const u32 h = v.seed;
    const bool farm  = style == world::VillageStyle::Farmstead;
    const bool stone = style == world::VillageStyle::Stonemason;
    const bool wood  = style == world::VillageStyle::Woodland;
    Site field { SiteKind::Field,  0, farm ? 120u : 80u, 0 };
    field.regrow = field.max;
    Site forest{ SiteKind::Forest, 0, (300u + h % 300u) * (wood ? 2u : 1u), wood ? 12u : 6u };
    Site mine  { SiteKind::Mine,   0, (200u + (h >> 9) % 400u) * (stone ? 2u : 1u), 0 };
    Site hunt  { SiteKind::Hunt,   0, 40u + (h >> 18) % 40u + (wood ? 40u : 0u), wood ? 6u : 3u };
    std::vector<Site> out = { field, forest, mine, hunt };
    // Куда ходят работать: у каждого места своя сторона, по ключу
    // деревни; поле — за околицей, угодья — дальше всего.
    static constexpr f32 DIST[(u32)SiteKind::Count] = { 0.f, 18.f, 30.f, 26.f, 40.f };
    static constexpr u32 SITE_SIDES = 8;
    for (Site& s : out) {
        s.amount = s.max;
        const f32 a0 = sim::rangeOf(
            sim::randomKey(worldSeed, content::RAND_SITE_SPOT, id, 0, (u64)s.kind), 0.f, 6.28318f);
        // Земля после рек (groundHeight, WGEN-002): угодье у реки — на дне
        // долины, а не в воздухе над ней на высоте до врезки; в воду не
        // ставится — сторона по ключу, а мокрая — следующая по кругу.
        for (u32 k = 0; k < SITE_SIDES; ++k) {
            const f32 a = a0 + (f32)k * (6.28318f / (f32)SITE_SIDES);
            const i32 px = v.center.x + (i32)std::lround(dmath::cos(a) * DIST[(u32)s.kind]);
            const i32 pz = v.center.z + (i32)std::lround(dmath::sin(a) * DIST[(u32)s.kind]);
            bool wet = false, lava = false;
            const i32 py = terrain.groundHeight(px, pz, &wet, &lava);
            s.at = { (f32)px + 0.5f, (f32)py + 0.5f, (f32)pz + 0.5f };
            if (!wet && !lava) break;
        }
    }
    return out;
}

} // namespace

void Settlement::put(u16 itemId, u32 count) {
    addStock(stock, itemId, count);
}

u32 Settlement::take(u16 itemId, u32 count) {
    for (auto it = stock.begin(); it != stock.end(); ++it) {
        if (it->itemId != itemId) continue;
        const u32 n = std::min(it->count, count);
        it->count -= n;
        if (it->count == 0) stock.erase(it);
        return n;
    }
    return 0;
}

bool baseline(const world::TerrainGenerator& terrain, i32 sx, i32 sz, u64 worldSeed,
              Settlement& out)
{
    const world::VillageSite site = world::villageAt(sx, sz, worldSeed, &terrain);
    if (!site.exists) return false;

    out = Settlement{};
    out.id = settlementId(sx, sz);
    out.sx = sx;
    out.sz = sz;
    out.site = site;

    const u32 h  = site.seed;
    const i32 cx = site.center.x;
    const i32 cz = site.center.z;

    // Состав деревни — правило генератора (world::villageRoster): по
    // тому же списку генератор знает, кто в каком доме живёт, и
    // обставляет дом по хозяину. Номер в списке — номер жителя.
    std::vector<world::Household> roster;
    world::villageRoster(site, sx, sz, worldSeed, roster);
    // Участки — по числу из зерна деревни, без рельефа: база региона
    // не трогает гидросеть (world::houseOwners).
    const u32 nPlots = world::villagePlotCount(site);
    i32 owner[world::VILLAGE_PLOTS_MAX];
    world::houseOwners(site, nPlots, roster, owner);
    std::vector<u8> houseOf(roster.size(), NO_HOUSE);
    for (u32 i = 0; i < nPlots; ++i)
        if (owner[i] >= 0) houseOf[(usize)owner[i]] = (u8)i;
    // Хозяин общей постройки живёт в ней (решение автора 13 октября
    // 2026): его участок — участок таверны или мастерской.
    for (u32 k = 0; k < (u32)roster.size(); ++k) {
        const i32 plot = world::hallKeeperPlot(site, nPlots, roster, k);
        if (plot >= 0) houseOf[k] = (u8)plot;
    }

    // Места жителей — правила, по которым деревню заселял спавнер
    // (npc::generateVillageNpcs): теперь они живут здесь, а спавнер
    // берёт их отсюда.
    auto add = [&](u16 type, Profession job, f32 ox, f32 oz) {
        // Земля после рек, как у угодий (WGEN-002); мокрое место — ближе
        // к колодцу, по четверти пути: у колодца ядро деревни сухое
        // (villagePadFit), там он и встанет, если ближе сухого нет.
        i32 px = cx, pz = cz, py = 0;
        for (i32 q = 4; q >= 0; --q) {
            px = cx + (i32)(ox * (f32)q / 4.f);
            pz = cz + (i32)(oz * (f32)q / 4.f);
            bool wet = false, lava = false;
            py = terrain.groundHeight(px, pz, &wet, &lava);
            if (!wet && !lava) break;
        }
        Resident r;
        const u32 index = (u32)out.residents.size();
        r.key     = npc::npcPersistentKey(sx, sz, index);
        r.npcType = type;
        r.job     = job;
        r.home    = { (f32)px + 0.5f, (f32)py + 0.5f, (f32)pz + 0.5f };
        r.house   = index < houseOf.size() ? houseOf[index] : NO_HOUSE;
        out.residents.push_back(r);
    };
    // Селянин — по кругу у колодца. До девяти жителей: сдвиг 8 + 3·8 =
    // 32 для 32-битного h — UB. «& 31» даёт то же, что процессор делал
    // и так.
    auto settlerSpot = [&](u32 i, f32& ox, f32& oz) {
        const f32 ang = (f32)((h >> ((i + 4) & 31)) & 0xFF) / 255.f * 6.28318f;
        const f32 r = 6.f + (f32)((h >> ((i * 3 + 8) & 31)) & 0xF);
        ox = dmath::cos(ang) * r;
        oz = dmath::sin(ang) * r;
    };

    u32 guards = 0;
    for (world::Household role : roster) guards += role == world::Household::Guard ? 1u : 0u;
    u32 traders = 0, smiths = 0, guard = 0, settlers = 0;
    for (world::Household role : roster) {
        const u16 type = npcTypeOf(role);
        const Profession job = professionOf(role);
        switch (role) {
            // Старейшина — у колодца.
            case world::Household::Elder:  add(type, job, 2.f, 2.f); break;
            case world::Household::Trader:
                if (traders++ == 0) add(type, job, -3.f, 2.f);
                else                add(type, job, 3.f, -3.f);
                break;
            case world::Household::Smith:
                if (smiths++ == 0) add(type, job, -5.f, -3.f);
                else               add(type, job, 6.f, -5.f);
                break;
            case world::Household::Healer: add(type, job, 5.f, 5.f); break;
            // Стража — кольцом.
            case world::Household::Guard: {
                const f32 ang = (f32)guard / (f32)guards * 6.28318f;
                const f32 r = 12.f + (f32)((h >> (guard * 2)) & 0x7);
                add(type, job, dmath::cos(ang) * r, dmath::sin(ang) * r);
                ++guard;
                break;
            }
            default: {
                f32 ox = 0.f, oz = 0.f;
                settlerSpot(settlers++, ox, oz);
                add(type, job, ox, oz);
                break;
            }
        }
    }

    // Деревня себя кормит. Доли укладов — про то, чем она живёт, но
    // при трёх селянах на двадцать ртов доля ничего не гарантирует:
    // земледельцев не хватает — ими становятся селяне без дома, с
    // конца списка; у хозяина дома ремесло своё — по нему обставлен
    // его дом (world::furnishRoom). Не хватило и их — в деревне с
    // начала мира живут ещё земледельцы, тоже без дома. Кормить нужно
    // и рты, и мастерские, которые перерабатывают еду (лекарь варит
    // настой из яблок).
    if (const u32 perFarmer = feeds(Profession::Farmer); perFarmer > 0) {
        u32 demand = (u32)out.residents.size();
        for (const Resident& r : out.residents)
            for (const Stock& in : professions().get(r.job).inputs)
                if (items::items().isFood(in.itemId)) demand += in.count;
        u32 farmers = out.count(Profession::Farmer);
        for (auto it = out.residents.rbegin();
             it != out.residents.rend() && farmers < (demand + perFarmer - 1) / perFarmer; ++it) {
            if (it->npcType != npc::NPC_VILLAGER || it->job == Profession::Farmer ||
                it->house != NO_HOUSE)
                continue;
            it->job = Profession::Farmer;
            ++farmers;
        }
        // Сколько добавить: каждый добавленный — ещё рот, поэтому не
        // цикл «добавлять, пока не хватит» (при земледельце, кормящем
        // одного, он не кончился бы — а это правка файла контента, Р8),
        // а наименьшее k: (farmers + k)·p ≥ demand + k. Кормит одного и
        // меньше — прибавкой не накормить: голод — следствие контента.
        const u64 fed = (u64)farmers * perFarmer;
        u32 more = 0;
        if (fed < demand && perFarmer > 1)
            more = (u32)std::min<u64>(FARMERS_ADDED_MAX,
                                      ((u64)demand - fed + perFarmer - 2) / (perFarmer - 1));
        for (u32 k = 0; k < more; ++k) {
            f32 ox = 0.f, oz = 0.f;
            settlerSpot(settlers++, ox, oz);
            add(npc::NPC_VILLAGER, Profession::Farmer, ox, oz);
        }
    }

    // Склад без достатка (3.2.9): нормы профессий
    // (content/professions.toml), товар торговцев, перекос уклада и
    // особые товары по зерну (content/stocks.toml).
    std::vector<Stock> nominal;
    for (const Resident& r : out.residents)
        for (const Stock& s : professions().get(r.job).reserve)
            addStock(nominal, s.itemId, s.count);
    // Товар торговцев — по одному на жителя, по весу, ключом жителя.
    for (u32 i = 0; i < (u32)out.residents.size(); ++i) {
        const auto& wares = professions().get(out.residents[i].job).wares;
        u32 total = 0;
        for (const auto& w : wares) total += w.weight;
        if (total == 0) continue;
        u32 roll = sim::belowOf(
            sim::randomKey(worldSeed, content::RAND_TRADER_WARES, out.id, 0, i), total);
        for (const auto& w : wares) {
            if (roll < w.weight) { addStock(nominal, w.itemId, w.count); break; }
            roll -= w.weight;
        }
    }
    {
        std::vector<Stock> extras;
        startingExtras(site.style, worldSeed, out.id, extras);
        for (const Stock& s : extras) addStock(nominal, s.itemId, s.count);
    }
    // На складе — всё это множителем достатка деревни: бедная начинает
    // ниже своих норм (нужда, цена, караваны к ней), богатая — выше.
    // Ёмкость — втрое против склада без достатка и не меньше того, что
    // лежит: богатой есть куда класть, бедная не переполняется.
    const u32 wealth = wealthOf(worldSeed, out.id);
    for (const Stock& s : nominal) {
        const u32 n = scaledCount(s.count, wealth);
        addStock(out.stock, s.itemId, n);
        out.capacity.push_back(Stock{ s.itemId, std::max({ STORE_MIN, s.count * 3u, n }) });
    }
    // Личный запас каждого жителя — по его ключу и тому же достатку.
    for (Resident& r : out.residents) startingOwn(r.job, worldSeed, r.key, wealth, r.own);

    out.worldSeed = worldSeed;
    out.sites = sitesOf(terrain, site, worldSeed, out.id);
    // Друзья — пары жителей базы по ключу (memory.h): из базы, не
    // пишутся.
    pairFriends(out);

    // Дороги к поселениям своего региона — та же сеть, что камнем в
    // мире (world::regionRoads). Через границу региона караваны не ходят.
    std::vector<world::RoadLink> roads;
    world::roadsFrom(sx, sz, worldSeed, &terrain, roads);
    for (const world::RoadLink& r : roads) {
        if (!r.inRegion) continue;
        const glm::ivec2 other = r.a == glm::ivec2{ sx, sz } ? r.b : r.a;
        Link l;
        l.to = settlementId(other.x, other.y);
        l.days = 1u + (u32)(r.length() / CARAVAN_BLOCKS_PER_DAY);
        l.road = r.path;
        if (r.a != glm::ivec2{ sx, sz }) std::reverse(l.road.begin(), l.road.end());
        out.links.push_back(std::move(l));
    }
    std::sort(out.links.begin(), out.links.end(),
              [](const Link& a, const Link& b) { return a.to < b.to; });

    // Логова по соседству (INTEG-009): угроза «звери» и звери, что
    // уносят жителей в сутках, — по одному списку; ячейки по порядку.
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx)
            if ((dx || dz) && world::lairAt(sx + dx, sz + dz, worldSeed, &terrain).exists)
                out.lairs.push_back(settlementId(sx + dx, sz + dz));
    std::sort(out.lairs.begin(), out.lairs.end());
    out.founders = (u32)out.residents.size();
    return true;
}

// ============================================================
// Время
// ============================================================

u64 dayOf(f64 worldSeconds) {
    if (!(worldSeconds > 0.0)) return 0;
    const f64 d = std::floor(worldSeconds / (f64)world::DayCycle::DAY_LENGTH_SEC);
    // Дальше 2^53 у double нет целых — и столько суток мир не проживёт.
    return d < 9.0e15 ? (u64)d : 9000000000000000ull;
}

EventId eventId(u64 worldSeed, SettlementId where, EventType type, u64 day, u64 target) {
    u64 h = sim::mix64(worldSeed ^ 0x5E771E3E47E1D5ull);
    h = sim::mix64(h ^ where);
    h = sim::mix64(h ^ ((u64)type + 1u));
    h = sim::mix64(h ^ day);
    h = sim::mix64(h ^ target);
    return h != 0 ? h : 1;   // ноль — «нет события»
}

const char* eventName(EventType type) {
    switch (type) {
        case EventType::ResidentKilled: return "житель убит";
        case EventType::HungerBegan:    return "голод";
        case EventType::HungerEnded:    return "голод кончился";
        case EventType::Starved:        return "житель умер от голода";
        case EventType::SiteExhausted:  return "место добычи опустело";
        case EventType::CaravanLost:    return "караван пропал в пути";
        case EventType::Left:           return "житель ушёл к соседям";
        case EventType::Arrived:        return "житель пришёл от соседей";
        case EventType::BossSlain:      return "хозяин подземелья пал";
        case EventType::Answered:       return "на беду ответили";
        case EventType::Assaulted:      return "житель ранен";
        case EventType::Atoned:         return "вину загладили";
        case EventType::Inherited:      return "житель принял дело погибшего";
        case EventType::Helped:         return "деревне помогли";
        case EventType::TakenByBeasts:  return "жителя унесли звери";
        case EventType::Count:          break;
    }
    return "?";
}

u64 caravanKey(SettlementId from, SettlementId to, u64 arrives) {
    return sim::mix64(sim::mix64(from ^ 0xCA2A7A4ull) ^ to ^ (arrives * 0x9E3779B97F4A7C15ull)) |
           (1ull << 63);
}

const Flow* Report::flow(u16 itemId) const {
    for (const Flow& f : items) if (f.itemId == itemId) return &f;
    return nullptr;
}

namespace {

/// Сколько прошлых суток помнит поиск цикла.
constexpr usize CYCLE_WINDOW = 16;
/// Ключ угрозы дороге для путника — не тот, что у каравана к тому же
/// соседу (roadToll: «что»).
constexpr u64 MIGRANT_ROAD_SALT = 0x9E3779B97F4A7C15ull;

/// Итог одних суток.
struct DayLog {
    std::vector<Flow> items;
    /// Монеты за караваны этих суток (Report::paid, earned).
    u64 paid = 0, earned = 0;
    /// Ушло к соседям и пришло от них (Report::emigrated, immigrated).
    u64 emigrated = 0, immigrated = 0;
    /// Ушедшие от нас, что не дошли (Report::perished).
    u64 perished = 0;
    /// Кто-то в эти сутки отработал заранее или донёс груз: такие
    /// сутки не повторяют обычные, и в цикл их не взять.
    bool skippedWork = false;
    /// Сутки сбора правили мир (3.4.14, шаг 8): что спело завтра,
    /// решают растения, а их в состоянии поселения нет — в цикл не взять.
    bool unrepeatable = false;
    /// Караваны, бывшие в пути в эти сутки (отправитель → получатель):
    /// по ним догон циклом смотрит угрозу дороге вперёд (SIM-004).
    std::vector<std::pair<SettlementId, SettlementId>> onRoad;
    u64 extracted[(u32)SiteKind::Count] = {};
    u64 regrown[(u32)SiteKind::Count]   = {};
};

void addFlow(std::vector<Flow>& flows, u16 itemId, u64 produced, u64 consumed,
             u64 sent = 0, u64 received = 0, u64 lost = 0) {
    auto it = std::lower_bound(flows.begin(), flows.end(), itemId,
                               [](const Flow& f, u16 id) { return f.itemId < id; });
    if (it == flows.end() || it->itemId != itemId) it = flows.insert(it, Flow{ itemId });
    it->produced += produced;
    it->consumed += consumed;
    it->sent     += sent;
    it->received += received;
    it->lost     += lost;
}

void merge(Report& r, const DayLog& d, u64 times) {
    for (const Flow& f : d.items)
        addFlow(r.items, f.itemId, f.produced * times, f.consumed * times, f.sent * times,
                f.received * times, f.lost * times);
    for (u32 k = 0; k < (u32)SiteKind::Count; ++k) {
        r.extracted[k] += d.extracted[k] * times;
        r.regrown[k]   += d.regrown[k] * times;
    }
    r.paid   += d.paid * times;
    r.earned += d.earned * times;
    r.emigrated  += d.emigrated * times;
    r.immigrated += d.immigrated * times;
    r.perished   += d.perished * times;
}

/// Всё, от чего зависят следующие сутки. Два равных состояния дальше
/// живут одинаково: в сутках нет ничего, кроме состояния и номера дня,
/// а номер дня решает только, кто умрёт от голода, — смерть же меняет
/// число живых, и такие сутки с прошлыми не совпадут.
bool sameStock(const std::vector<Stock>& a, const std::vector<Stock>& b) {
    if (a.size() != b.size()) return false;
    for (usize i = 0; i < a.size(); ++i)
        if (a[i].itemId != b[i].itemId || a[i].count != b[i].count) return false;
    return true;
}

struct State {
    std::vector<Stock> stock;
    std::vector<u32>   sites;
    u32 hungerDays = 0;
    u32 alive = 0;
    /// Кто именно жив и в каком порядке: с переселением одно и то же
    /// число живых бывает разным составом, а работа идёт по порядку
    /// жителей.
    u64 people = 0;
    /// Караваны в пути: куда, сколько суток осталось, что везут.
    struct Road { SettlementId to; u64 left; std::vector<Stock> cargo; };
    std::vector<Road> caravans;
    /// Переселенцы в пути: кто, куда, сколько суток осталось.
    struct Walk { u64 key; SettlementId to; u64 left; };
    std::vector<Walk> walking;
    /// Личные запасы жителей по порядку (3.2.9): житель ест своё раньше
    /// склада, и пока запас тает, сутки не повторяются.
    std::vector<std::vector<Stock>> owned;

    bool operator==(const State& o) const {
        if (hungerDays != o.hungerDays || alive != o.alive || people != o.people ||
            sites != o.sites || !sameStock(stock, o.stock) ||
            caravans.size() != o.caravans.size() || walking.size() != o.walking.size() ||
            owned.size() != o.owned.size())
            return false;
        for (usize i = 0; i < owned.size(); ++i)
            if (!sameStock(owned[i], o.owned[i])) return false;
        for (usize i = 0; i < caravans.size(); ++i)
            if (caravans[i].to != o.caravans[i].to || caravans[i].left != o.caravans[i].left ||
                !sameStock(caravans[i].cargo, o.caravans[i].cargo)) return false;
        for (usize i = 0; i < walking.size(); ++i)
            if (walking[i].key != o.walking[i].key || walking[i].to != o.walking[i].to ||
                walking[i].left != o.walking[i].left) return false;
        return true;
    }
};

/// Состояние после суток `day`: караваны — сколько им ещё идти, а не
/// в какие сутки придут, иначе повтор не нашёлся бы никогда.
State stateOf(const Settlement& s, u64 day) {
    State st;
    st.stock = s.stock;
    for (const Site& site : s.sites) st.sites.push_back(site.amount);
    st.hungerDays = s.hungerDays;
    st.alive = s.alive();
    for (const Resident& r : s.residents)
        if (r.alive) st.people = sim::mix64(st.people ^ r.key);
    for (const Caravan& c : s.outgoing)
        st.caravans.push_back({ c.to, c.arrives > day ? c.arrives - day : 0, c.cargo });
    for (const Migrant& m : s.leaving)
        st.walking.push_back({ m.who.key, m.to, m.arrives > day ? m.arrives - day : 0 });
    for (const Resident& r : s.residents) st.owned.push_back(r.own);
    return st;
}

/// В журнал; журнал помнит JOURNAL_MAX последних.
void remember(Settlement& s, const Event& e) {
    s.journal.push_back(e);
    if (s.journal.size() > JOURNAL_MAX) s.journal.erase(s.journal.begin());
}

/// Записать событие в журнал поселения и в итог вызова.
EventId record(Settlement& s, EventType type, u64 day, u64 source, u64 target, EventId cause,
               std::vector<Event>& out)
{
    Event e;
    e.id     = eventId(s.worldSeed, s.id, type, day, target);
    e.type   = type;
    e.day    = day;
    e.where  = s.id;
    e.source = source;
    e.target = target;
    e.cause  = cause;
    remember(s, e);
    out.push_back(e);
    return e.id;
}

/// Одна работа: входы со склада, единицы из места, выходы на склад,
/// пока по ним есть место. @return сколько штук принесено
u32 workWith(Settlement& s, Resident& r, const std::vector<Stock>& inputs,
             const std::vector<Stock>& outputs, SiteKind siteKind, u64 day, DayLog& log,
             std::vector<Event>& events, std::vector<Stock>* into) {
    if (outputs.empty()) return 0;

    // Место — по занятому (Settlement::heldOf): несомое другими
    // работниками его уже заняло.
    bool room = false;
    for (const Stock& o : outputs) room = room || s.heldOf(o.itemId) < s.capacityOf(o.itemId);
    if (!room) return 0;
    // Вход — сперва своё (3.2.8): принесённое мастеру по «доставь» идёт
    // в дело, а не лежит без толку; остальное — со склада.
    auto ownOf = [&](u16 id) {
        u32 n = 0;
        for (const Stock& o : r.own) if (o.itemId == id) n += o.count;
        return n;
    };
    bool supplied = true;
    for (const Stock& in : inputs)
        supplied = supplied && s.stockOf(in.itemId) + ownOf(in.itemId) >= in.count;
    if (!supplied) return 0;

    Site* site = s.siteOf(siteKind);
    if (siteKind != SiteKind::None && !site) return 0;
    u32 avail = site ? site->amount : ~0u;
    u32 used = 0;
    for (const Stock& o : outputs) {
        const u32 have = s.heldOf(o.itemId);
        const u32 cap  = s.capacityOf(o.itemId);
        const u32 n = std::min({ o.count, have < cap ? cap - have : 0u, avail - used });
        if (n == 0) continue;
        addStock(into ? *into : s.stock, o.itemId, n);
        addFlow(log.items, o.itemId, n, 0);
        used += n;
    }
    if (used == 0) return 0;
    for (const Stock& in : inputs) {
        // Итог суток — по складу: своё мастер берёт сам, склад этого не
        // видит (как еду, liveDay).
        const u32 mine = std::min(ownOf(in.itemId), in.count);
        if (mine > 0) takeStock(r.own, in.itemId, mine);
        if (in.count > mine) {
            takeStock(s.stock, in.itemId, in.count - mine);
            addFlow(log.items, in.itemId, 0, in.count - mine);
        }
    }
    if (site) {
        site->amount -= used;
        log.extracted[(u32)site->kind] += used;
        // Выбранный за день лес — будни, а не новость: новость —
        // то, что уже не вернётся.
        if (site->amount == 0 && site->regrow == 0)
            record(s, EventType::SiteExhausted, day, 0, (u64)site->kind, 0, events);
    }
    return used;
}

/// Насколько складу нужен выход работы: наибольшая нужда (needPermille)
/// по её выходам. Несомое домой уже сделано — нужда по занятому
/// (Settlement::heldOf), как у полуночи, где оно уже на складе.
u32 needOf(const Settlement& s, const std::vector<Stock>& outputs) {
    u32 need = 0;
    for (const Stock& o : outputs)
        need = std::max(need, needPermille(s.heldOf(o.itemId), wantedOf(s, o.itemId)));
    return need;
}

/// Насколько складу нужно сбыть сырьё работы (решение автора 31 октября
/// 2026, «излишек сырья — в дело»): 0, пока хоть одного её несъедобного
/// входа не больше нормы, — иначе избыток дерева гнал бы кузнеца
/// переводить слитки, которых ровно по норме; дальше — тем больше, чем
/// больше излишек самого скудного из них (1000–1500, по needPermille).
/// Еда в счёт не идёт: её едят, а не сбывают.
u32 urgeOf(const Settlement& s, const std::vector<Stock>& inputs) {
    u32 urge = 0;
    bool any = false;
    for (const Stock& in : inputs) {
        if (items::items().isFood(in.itemId)) continue;
        const u32 have = s.stockOf(in.itemId), wanted = wantedOf(s, in.itemId);
        if (have <= wanted) return 0;
        const u32 u = 2000 - needPermille(have, wanted);
        urge = any ? std::min(urge, u) : u;
        any = true;
    }
    return urge;
}

/// Рабочий день одного жителя: одна работа профессии (SETL-003) — та,
/// что складу нужнее: по нужде в её выходе или по излишку её сырья;
/// при равной — раньше в описании, основная первой. Запасная
/// (ProfessionDef::also) — пока склад по её выходу ниже нормы или её
/// сырья больше нормы: готовое делается к нужде, сырьё не копится до
/// ёмкости, и скупка у игрока открыта. Выбор — по состоянию, не по
/// номеру дня: равные состояния живут одинаково, на этом стоит догон
/// суток (advance). Не вышла выбранная — следующая. Одна функция и для
/// суток догона, и для жителя, отработавшего у всех на глазах.
/// @return сколько штук принесено
u32 workOnce(Settlement& s, Resident& r, u64 day, DayLog& log, std::vector<Event>& events,
             std::vector<Stock>* into = nullptr) {
    const ProfessionDef& d = professions().get(r.job);
    if (d.outputs.empty()) return 0;
    struct Pick { u32 score; usize i; };
    std::vector<Pick> picks;
    picks.push_back({ std::max(needOf(s, d.outputs), urgeOf(s, d.inputs)), 0 });
    for (usize i = 0; i < d.also.size(); ++i) {
        const u32 score = std::max(needOf(s, d.also[i].outputs), urgeOf(s, d.also[i].inputs));
        if (score > NEED_AT_NORM) picks.push_back({ score, i + 1 });
    }
    std::stable_sort(picks.begin(), picks.end(),
                     [](const Pick& a, const Pick& b) { return a.score > b.score; });
    for (const Pick& p : picks) {
        const std::vector<Stock>& in  = p.i == 0 ? d.inputs  : d.also[p.i - 1].inputs;
        const std::vector<Stock>& out = p.i == 0 ? d.outputs : d.also[p.i - 1].outputs;
        if (const u32 used = workWith(s, r, in, out, d.site, day, log, events, into)) return used;
    }
    return 0;
}

} // namespace

bool alarmedOn(const std::vector<Event>& journal, u64 days, u64 day) {
    if (days == 0) return false;
    u64 last = 0;
    for (const Event& e : journal)
        if ((e.type == EventType::ResidentKilled || e.type == EventType::Starved ||
             e.type == EventType::TakenByBeasts) && e.day > last)
            last = e.day;
    return last != 0 && last + days >= day;
}

f64 gatherTime(u64 day) {
    const f64 morning = 0.5 * ((f64)world::DayCycle::DAWN + (f64)WORK_FROM);
    return ((f64)(day > 0 ? day - 1 : 0) + morning) * (f64)world::DayCycle::DAY_LENGTH_SEC;
}

bool gatherYield(world::FloraKind kind, u8 variant, u16& item, u32& count) {
    if (!items::plantPickable(kind, variant)) return false;
    const items::GatheringDef& g = items::gathering();
    switch (kind) {
        case world::FloraKind::BerryBush:
            item = g.berry[(usize)world::berryOf(variant)];
            count = g.villagers.berriesPerBush;
            return true;
        case world::FloraKind::Flowers:
            item = g.flower[(usize)(variant % g.flower.size())];
            count = 1;
            return true;
        case world::FloraKind::Grass:
        case world::FloraKind::TallGrass:
        case world::FloraKind::Fern:
            item = g.villagers.fiber;
            count = 1;
            return true;
        default:
            return false;
    }
}

bool nearWell(i32 x, i32 z, const glm::ivec3& well, f32 radius) {
    const f32 wx = (f32)well.x + 0.5f, wz = (f32)well.z + 0.5f;
    const f32 dx = (f32)x + 0.5f - wx, dz = (f32)z + 0.5f - wz;
    return dx * dx + dz * dz <= radius * radius;
}

void wellPlants(const world::TerrainGenerator& terrain, u64 worldSeed, const Settlement& s,
                std::vector<GatherPlant>& out) {
    out.clear();
    const f32 radius = items::gathering().villagers.radius;
    const f32 wx = (f32)s.site.center.x + 0.5f, wz = (f32)s.site.center.z + 0.5f;
    const i32 x0 = (i32)std::floor(wx - radius) >> 5, x1 = (i32)std::floor(wx + radius) >> 5;
    const i32 z0 = (i32)std::floor(wz - radius) >> 5, z1 = (i32)std::floor(wz + radius) >> 5;
    std::vector<world::TerrainGenerator::Column> cols;
    for (i32 cz = z0; cz <= z1; ++cz)
        for (i32 cx = x0; cx <= x1; ++cx) {
            auto chunk = std::make_unique<world::Chunk>();
            chunk->coord = { cx, 0, cz };
            world::computeChunkColumns(terrain, cx, cz, cols);
            world::generateChunkVoxels(*chunk, terrain, cols.data(), worldSeed);
            const i32 bx = cx * world::CHUNK_SIZE, bz = cz * world::CHUNK_SIZE;
            for (const world::FloraInstance& f : chunk->flora) {
                u16 item = 0;
                u32 count = 0;
                if (!gatherYield(f.kind, f.variant, item, count)) continue;
                const glm::ivec3 c{ bx + f.lx, f.y, bz + f.lz };
                if (!nearWell(c.x, c.z, s.site.center, radius)) continue;
                out.push_back({ c, f.kind, f.variant });
            }
        }
    std::sort(out.begin(), out.end(), gatherPlantBefore);
}

u64 gatherPlantKey(const Settlement& s, u64 day, const glm::ivec3& cell) {
    const u64 where = ((u64)(u32)cell.x << 40) ^ ((u64)(u32)cell.y << 20) ^ (u64)(u32)cell.z;
    return sim::randomKey(s.worldSeed, content::RAND_GATHER_PLANT, s.id, day, where);
}

void gatherQueue(const Settlement& s, GatherWorld& w, u64 day, f64 t,
                 std::vector<const GatherPlant*>& out) {
    out.clear();
    const std::vector<GatherPlant>* plants = w.plantsOf(s);
    if (!plants) return;
    std::vector<std::pair<u64, const GatherPlant*>> keyed;
    keyed.reserve(plants->size());
    for (const GatherPlant& p : *plants)
        if (w.ripeAt(p, t)) keyed.push_back({ gatherPlantKey(s, day, p.cell), &p });
    // Ровня ключей — по клетке и виду: тот же порядок на любой машине.
    std::sort(keyed.begin(), keyed.end(), [](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first < b.first;
        return gatherPlantBefore(*a.second, *b.second);
    });
    out.reserve(keyed.size());
    for (const auto& k : keyed) out.push_back(k.second);
}

f64 gatherRegrowUntil(const Settlement& s, u64 day, const GatherPlant& p, f64 t) {
    const u64 where = ((u64)(u32)p.cell.x << 40) ^ ((u64)(u32)p.cell.y << 20) ^ (u64)(u32)p.cell.z;
    return t + items::plantRegrowSeconds(p.kind, false,
                                         sim::randomKey(s.worldSeed, content::RAND_REGROW, s.id ^ where, day));
}

namespace {

/// Сбор в свободное время (ROADMAP 3.4.14, шаг 8; решения автора
/// 25 октября 2026): утром свободные жители — не стража, у караула
/// свободного времени нет, — рвут настоящие растения у колодца. В
/// тревоге не идёт никто: деревня сидит по домам.
///
/// Правда — в самом мире (GatherWorld): спелые в час сбора растения
/// берутся в порядке ключа суток, правка ложится в хранилище мира и
/// там, где чанки не построены, срок отрастания — от часа сбора. Сутки,
/// где сбор мог править мир, в повтор не берутся (`unrepeatable`): что
/// спело завтра, решают растения, а их в состоянии поселения нет. Не мог
/// — ни один плод растений у колодца не влезает на склад (roomForYield),
/// — сутки повторимы: исход завтра от мира не зависит, только от склада,
/// а он в состоянии, и догон сытой деревни сворачивается циклом, а не
/// живёт по суткам (аудит AA-готовности, SIM-001). Тревога — сутки
/// неповторимы и без сбора: когда она кончится, решает журнал, а его в
/// состоянии нет, и цикл, найденный в тревогу, свернул бы и её конец.
bool roomForYield(const Settlement& s, GatherWorld& w) {
    const std::vector<GatherPlant>* plants = w.plantsOf(s);
    if (!plants) return false;
    for (const GatherPlant& p : *plants) {
        u16 item = 0;
        u32 count = 0;
        if (gatherYield(p.kind, p.variant, item, count) && s.stockOf(item) + count <= s.capacityOf(item))
            return true;
    }
    return false;
}

void gatherPicks(Settlement& s, u64 day, DayLog& log, GatherWorld* w) {
    const u32 gatherers = gatherersOf(s);
    if (gatherers == 0) return;
    if (alarmedOn(s.journal, ALARM_DAYS, day)) {
        log.unrepeatable = true;
        return;
    }
    const items::GatheringDef::Villagers& v = items::gathering().villagers;
    const u32 want = gatherers * v.plants;
    // Сорванное у всех на глазах (Settlements::gatherPick) уже в руках
    // или на складе: полночь берёт только остаток нормы. Оно правило
    // мир — сутки неповторимы.
    const u32 seen = s.gatherDay == day ? s.gathered : 0u;
    if (seen > 0) log.unrepeatable = true;
    if (seen >= want) return;
    // Рвать некуда — очередь растений не строится, мир не правится.
    if (!roomForYield(s, *w)) return;
    log.unrepeatable = true;
    const f64 t = gatherTime(day);
    std::vector<const GatherPlant*> queue;
    gatherQueue(s, *w, day, t, queue);
    u32 picked = 0;
    for (const GatherPlant* p : queue) {
        if (seen + picked >= want) break;
        u16 item = 0;
        u32 count = 0;
        if (!gatherYield(p->kind, p->variant, item, count)) continue;
        // На полный склад не рвут: растение остаётся спелым. Груза в
        // руках в полночь нет (liveDay сложил его на склад) — занятое и
        // есть склад.
        const u32 have = s.stockOf(item), cap = s.capacityOf(item);
        if (have + count > cap) continue;
        if (!w->pick(*p, gatherRegrowUntil(s, day, *p, t))) continue;
        addStock(s.stock, item, count);
        addFlow(log.items, item, count, 0);
        ++picked;
    }
    // Мир правлен: поселение после загрузки не пересчитывается с начала
    // мира поверх уже сорванного — оно сохраняется целиком.
    if (picked > 0) s.touched = true;
}

void gatherDay(Settlement& s, u64 day, DayLog& log, GatherWorld* w) {
    if (!w || !w->plantsOf(s)) return;
    gatherPicks(s, day, log, w);
    // Сутки прожиты до полуночи: позже спросят только о часах после неё
    // — сорванное, отросшее к ней, миру больше держать незачем.
    w->settle(s, (f64)day * (f64)world::DayCycle::DAY_LENGTH_SEC);
}

/// Одни сутки поселения: груз домой, сбор, еда, работа, износ, отрастание мест.
void liveDay(Settlement& s, u64 day, DayLog& log, std::vector<Event>& events, GatherWorld* gather) {
    // ---- Кто не донёс груз — донёс к полуночи ----
    //
    // Житель ушёл из виду с грузом в руках или умер дома: груз — на
    // склад. Всё, что было в руках, к утру лежит на складе. Сорванное —
    // сразу: сбор и у догона идёт до еды. Выход работы этих суток — к
    // сданному днём (Resident::brought): он ляжет после еды, в черёд
    // работы, как у догона (SIM-003 (б)).
    for (Resident& r : s.residents) {
        if (r.carrying.empty()) continue;
        std::vector<Stock>& to = r.workedFor == day ? r.brought : s.stock;
        for (const Stock& c : r.carrying) addStock(to, c.itemId, c.count);
        r.carrying.clear();
        log.skippedWork = true;   // не обычные сутки: в цикл их не взять
    }

    // ---- Сбор в свободное время ----
    //
    // Утром, до еды и работы: сорванное у всех на глазах ложится на
    // склад днём, до полуночи, — и у суток догона так же: полуночная еда
    // и запасная работа по излишку сырья (SETL-003) видят один склад в
    // обоих путях.
    gatherDay(s, day, log, gather);

    // ---- Еда: штука в сутки на живого ----
    //
    // Сперва — своё (3.2.9): у кого в личном запасе есть еда, ест её,
    // того, чего у него больше; у кого нет — со склада, того, чего
    // больше на складе.
    std::vector<bool> fromStore(s.residents.size(), false);
    u32 mouths = 0;
    for (usize k = 0; k < s.residents.size(); ++k) {
        Resident& r = s.residents[k];
        if (!r.alive) continue;
        Stock* mine = nullptr;
        for (Stock& st : r.own)
            if (st.count > 0 && items::items().isFood(st.itemId) && (!mine || st.count > mine->count))
                mine = &st;
        if (!mine) {
            fromStore[k] = true;
            ++mouths;
            continue;
        }
        // Итог суток — по складу (принесено и съедено со склада): своё
        // ест сам житель, склад этого не видит.
        --mine->count;
        r.own.erase(std::remove_if(r.own.begin(), r.own.end(),
                                   [](const Stock& st) { return st.count == 0; }),
                    r.own.end());
    }
    u32 eaten = 0;
    while (eaten < mouths) {
        Stock* best = nullptr;
        for (Stock& st : s.stock)
            if (st.count > 0 && items::items().isFood(st.itemId) &&
                (!best || st.count > best->count)) best = &st;
        if (!best) break;
        // Сразу столько, сколько можно взять, пока этот запас не
        // сравняется со следующим: по штуке на рот вышло бы то же.
        u32 next = 0;
        for (const Stock& st : s.stock)
            if (&st != best && items::items().isFood(st.itemId) && st.count > next) next = st.count;
        const u32 n = std::min(mouths - eaten, std::max(1u, best->count - next));
        best->count -= n;
        eaten += n;
        addFlow(log.items, best->itemId, 0, n);
    }
    s.stock.erase(std::remove_if(s.stock.begin(), s.stock.end(),
                                 [](const Stock& st) { return st.count == 0; }),
                  s.stock.end());

    if (eaten < mouths) {
        // Причина голода — последняя потеря кормильца, если она была.
        if (s.hungerDays == 0)
            s.hunger = record(s, EventType::HungerBegan, day, 0, 0, s.lastLoss, events);
        ++s.hungerDays;
        if (s.hungerDays % STARVE_DAYS == 0) {
            // Кто — по ключу поселения и дня: тот же мир — та же смерть.
            // Только из тех, кому своей еды не хватило (ели со склада),
            // и сперва из пришлых: чужая беда своих не губит — приняли
            // их, пока еды хватало на всех (решение автора 15 октября
            // 2026).
            u32 newcomers = 0;
            for (usize k = 0; k < s.residents.size(); ++k)
                newcomers += (fromStore[k] && s.residents[k].newcomer) ? 1u : 0u;
            const bool guests = newcomers > 0;
            u32 pick = sim::belowOf(
                sim::randomKey(s.worldSeed, content::RAND_STARVATION, s.id, day), guests ? newcomers : mouths);
            for (usize k = 0; k < s.residents.size(); ++k) {
                Resident& r = s.residents[k];
                if (!fromStore[k] || (guests && !r.newcomer) || pick-- != 0) continue;
                r.alive = false;
                const EventId e = record(s, EventType::Starved, day, 0, r.key, s.hunger, events);
                if (feeds(r.job) > 0) s.lastLoss = e;
                break;
            }
        }
    } else if (s.hungerDays > 0) {
        s.hungerDays = 0;
        record(s, EventType::HungerEnded, day, 0, 0, s.hunger, events);
        s.hunger = 0;
    }

    // ---- Работа: по порядку жителей ----
    //
    // Кто уже отработал эти сутки у всех на глазах (Settlements::deliver),
    // второй раз не работает: нормы одни, сутки одни.
    // Его выход, сданный днём, ложится на склад здесь — после еды, в
    // его черёд: деревня, где работу видели, ест и голодает как та, где
    // не видели (SIM-003 (б)). Сданное умершим после сдачи — тоже.
    for (Resident& r : s.residents) {
        if (!r.brought.empty()) {
            for (const Stock& c : r.brought) {
                addStock(s.stock, c.itemId, c.count);
                addFlow(log.items, c.itemId, c.count, 0);
            }
            r.brought.clear();
            log.skippedWork = true;
        }
        if (!r.alive) continue;
        if (r.workedFor == day) { log.skippedWork = true; continue; }
        workOnce(s, r, day, log, events);
    }

    // ---- Износ: готовое сверх нормы — в дело ----
    //
    // SETL-003: страж тратит меч, повязки и зелья, рудокоп — кирки и так
    // далее (ProfessionDef::uses), по штуке в сутки, пока на складе
    // больше нормы. Ниже нормы не тратят: что нужно, деревня держит.
    for (const Resident& r : s.residents) {
        if (!r.alive) continue;
        for (const u16 id : professions().get(r.job).uses) {
            if (s.stockOf(id) <= wantedOf(s, id)) continue;
            takeStock(s.stock, id, 1);
            addFlow(log.items, id, 0, 1);
        }
    }

    // ---- Места отрастают ----
    for (Site& site : s.sites) {
        const u32 add = std::min(site.regrow, site.max - std::min(site.amount, site.max));
        site.amount += add;
        log.regrown[(u32)site.kind] += add;
    }

    // ---- Ночь: угроза уносит жителя (INTEG-009) ----
    //
    // Одинаково, рядом участник или нет: у участника на глазах сверх
    // этого бьют твари мира (Settlements::markDead). Житель, стоящий в
    // мире, уходит из него, как умерший с голоду (npc::NpcSpawner).
    // Звери логова — бедой зверей, набег — насилием (решение автора
    // 2 ноября 2026): по событию деревня понимает, кто унёс.
    const ThreatToll toll = threatToll(s, day);
    if (Resident* r = toll.victim ? s.resident(toll.victim) : nullptr) {
        r->alive = false;
        const bool beasts = toll.lair != NO_SETTLEMENT;
        const EventId e = record(s, beasts ? EventType::TakenByBeasts : EventType::ResidentKilled, day,
                                 beasts ? toll.lair : 0, r->key, 0, events);
        if (feeds(r->job) > 0) s.lastLoss = e;
    }
}

/// Предметы, которые поселение держит по нормам запаса, по возрастанию.
std::vector<u16> reserveItems(const Settlement& s) {
    std::vector<u16> ids;
    for (const Resident& r : s.residents) {
        if (!r.alive) continue;
        for (const Stock& st : professions().get(r.job).reserve) ids.push_back(st.itemId);
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return ids;
}

/// Обмен в полночь суток `day` между поселениями группы — региона.
///
/// Сперва приходят караваны, чей срок — эти сутки: груз — на склад
/// получателя. Потом каждое поселение по порядку группы смотрит на
/// соседей по дороге (по номеру) и, если к соседу ещё не идёт его
/// караван, собирает тому то, чего не хватает до норм запаса с учётом
/// уже идущего к нему, — из того, что у самого сверх своих норм. Груз
/// уходит со склада сразу и идёт Link::days суток.
///
/// Каждые сутки пути — угроза дороге (roadToll, SIM-004): караван
/// пропал — груза нет, плата остаётся у отправителя, у него же событие
/// CaravanLost.
/// @return было ли событие: такие сутки в повтор не берутся
bool exchangeDay(const std::vector<Settlement*>& group, u64 day, std::vector<DayLog>& logs,
                 std::vector<Report>& rep) {
    auto indexOf = [&](SettlementId id) -> usize {
        for (usize i = 0; i < group.size(); ++i) if (group[i]->id == id) return i;
        return group.size();
    };
    bool any = false;

    // ---- Прибытие ----
    for (usize i = 0; i < group.size(); ++i) {
        Settlement& from = *group[i];
        for (auto it = from.outgoing.begin(); it != from.outgoing.end();) {
            const usize j = indexOf(it->to);
            // Сутки в пути прожиты — угроза дороге этих суток.
            logs[i].onRoad.push_back({ from.id, it->to });
            const RoadToll toll = roadToll(from, j < group.size() ? group[j] : nullptr, day, it->to);
            if (toll.lost) {
                record(from, EventType::CaravanLost, day, toll.lair != NO_SETTLEMENT ? toll.lair : 0, it->to, 0,
                       rep[i].events);
                for (const Stock& c : it->cargo) addFlow(logs[i].items, c.itemId, 0, 0, 0, 0, c.count);
                it = from.outgoing.erase(it);
                any = true;
                continue;
            }
            if (it->arrives > day) { ++it; continue; }
            // Получателя нет в группе — груз возвращается домой: он не
            // пропадает и не возникает.
            Settlement& into = j < group.size() ? *group[j] : from;
            DayLog& log = j < group.size() ? logs[j] : logs[i];
            for (const Stock& c : it->cargo) {
                addStock(into.stock, c.itemId, c.count);
                addFlow(log.items, c.itemId, 0, 0, 0, c.count);
            }
            it = from.outgoing.erase(it);
        }
    }

    // ---- Отправка ----
    for (usize i = 0; i < group.size(); ++i) {
        Settlement& from = *group[i];
        for (const Link& l : from.links) {
            const usize j = indexOf(l.to);
            if (j == group.size()) continue;
            bool busy = false;
            for (const Caravan& c : from.outgoing) busy = busy || c.to == l.to;
            if (busy) continue;

            Settlement& to = *group[j];
            Caravan c;
            c.to = l.to;
            c.arrives = day + l.days;
            u32 load = 0;
            for (u16 item : reserveItems(to)) {
                if (load >= CARAVAN_LOAD) break;
                // Монеты — плата за груз, а не груз.
                if (item == items::ITEM_GOLD_COIN) continue;
                // Не хватает соседу — с учётом того, что к нему уже идёт.
                u32 coming = 0;
                for (const Settlement* g : group)
                    for (const Caravan& k : g->outgoing)
                        if (k.to == l.to)
                            for (const Stock& st : k.cargo) if (st.itemId == item) coming += st.count;
                const u32 want = to.reserveOf(item);
                const u32 have = to.stockOf(item) + coming;
                if (have >= want) continue;
                const u32 mine = from.stockOf(item), keep = from.reserveOf(item);
                if (mine <= keep) continue;
                const u32 most = std::min({ want - have, mine - keep, CARAVAN_LOAD - load });
                // Сосед платит монетами своего склада, по цене
                // отправителя за каждую штуку: по запасу, который после
                // неё у того остаётся. Не хватает монет — везут меньше.
                const u32 purse = to.stockOf(items::ITEM_GOLD_COIN);
                const u32 wanted = wantedOf(from, item);
                u32 n = 0;
                u64 cost = 0;
                while (n < most) {
                    const u32 p = priceWith(item, mine - n - 1, wanted);
                    if (cost + p > purse) break;
                    cost += p;
                    ++n;
                }
                if (n == 0) continue;
                takeStock(from.stock, item, n);
                addStock(c.cargo, item, n);
                addFlow(logs[i].items, item, 0, 0, n, 0);
                takeStock(to.stock, items::ITEM_GOLD_COIN, (u32)cost);
                addStock(from.stock, items::ITEM_GOLD_COIN, (u32)cost);
                logs[j].paid   += cost;
                logs[i].earned += cost;
                load += n;
            }
            if (!c.cargo.empty()) from.outgoing.push_back(std::move(c));
        }
    }
    return any;
}

/// Сколько еды на складе.
u64 foodOf(const Settlement& s) {
    u64 n = 0;
    for (const Stock& st : s.stock) if (items::items().isFood(st.itemId)) n += st.count;
    return n;
}

/// Последнее событие этого типа о цели, пока журнал его помнит.
EventId lastEvent(const Settlement& s, EventType type, u64 target) {
    for (usize k = s.journal.size(); k-- > 0;)
        if (s.journal[k].type == type && s.journal[k].target == target) return s.journal[k].id;
    return 0;
}

/// Где встанет пришлый: в доме того, кто умер и чей дом пуст, а нет
/// такого — у колодца, на своём месте по ключу.
glm::vec3 homeForNewcomer(const Settlement& t, u64 key) {
    for (const Resident& d : t.residents) {
        if (d.alive) continue;
        bool taken = false;
        for (const Resident& a : t.residents) taken = taken || (a.alive && a.home == d.home);
        if (!taken) return d.home;
    }
    const u64 h = sim::mix64(key ^ 0x4E3C0E7ull);
    const f32 ang = (f32)(h & 0xFFFFu) / 65536.f * 6.2831853f;
    const f32 r = 8.f + (f32)((h >> 16) % 6u);
    return glm::vec3(t.site.center) + glm::vec3(0.5f + dmath::cos(ang) * r, 0.f, 0.5f + dmath::sin(ang) * r);
}

/// Прокормит ли поселение `t` ещё одного: не голодает само, и еды на
/// складе хватит всем, кто там живёт и кто к нему идёт, и новому — на
/// MIGRANT_FOOD_DAYS суток. Еды и ртов — для выбора, у кого её на
/// душу больше. Одно правило для переселения и для пришлого наследника.
bool feedsOneMore(const std::vector<Settlement*>& group, const Settlement& t, u64& food, u64& mouths) {
    if (t.hungerDays > 0) return false;
    mouths = (u64)t.alive() + 1;
    for (const Settlement* g : group)
        for (const Migrant& m : g->leaving) mouths += m.to == t.id ? 1u : 0u;
    food = foodOf(t);
    return food >= mouths * MIGRANT_FOOD_DAYS;
}

/// Переселение в полночь суток `day` (шаг 4.7), после обмена.
///
/// Сперва приходят те, чей срок — эти сутки: встают в жители соседа
/// (вернувшийся домой — снова свой, пришлый — newcomer, в доме умершего
/// или у колодца), событие Arrived с причиной — их уходом. Потом из
/// каждого поселения по порядку группы уходит не больше одного:
///   - в голод — к соседу по дороге, у которого еды на складе хватит
///     всем, идущим к нему и ему самому на MIGRANT_FOOD_DAYS суток, а из
///     таких — к тому, у кого её на душу больше; кто — решает ключ
///     поселения и суток, старейшина не уходит; первыми уходят пришлые —
///     чужая беда своих из дома не гонит (XXVIII, п. 12), — за ними те,
///     кто еды не добывает, а добытчик еды (охотник, земледелец) — только
///     когда других не осталось: уйди он первым, дома еды станет меньше,
///     а не ртов; причина — голод;
///   - без работы — работник, чьё место (поле, лес, рудник, угодья)
///     опустело насовсем, к соседу, у которого такое место есть и где
///     его прокормят — по тому же правилу еды, что при голоде: иначе
///     рудокоп уходил бы в вымершую деревню к целому руднику, там
///     голодал, возвращался — и так без конца (100000 суток проверки
///     переселения без цикла, 16 октября 2026); причина — опустевшее
///     место.
/// @return было ли событие: такие сутки в повтор не берутся
bool migrateDay(const std::vector<Settlement*>& group, u64 day, std::vector<DayLog>& logs,
                std::vector<Report>& rep) {
    auto indexOf = [&](SettlementId id) -> usize {
        for (usize i = 0; i < group.size(); ++i) if (group[i]->id == id) return i;
        return group.size();
    };
    bool any = false;

    auto feedsOneMore = [&](const Settlement& t, u64& food, u64& mouths) {
        return settlement::feedsOneMore(group, t, food, mouths);
    };

    // ---- Приход ----
    for (usize i = 0; i < group.size(); ++i) {
        Settlement& from = *group[i];
        for (auto it = from.leaving.begin(); it != from.leaving.end();) {
            const usize j0 = indexOf(it->to);
            // Сутки в пути прожиты — угроза дороге этих суток (SIM-004):
            // путник не дошёл. Событие — дома, откуда он ушёл; что нёс —
            // пропало с ним.
            if (const RoadToll toll = roadToll(from, j0 < group.size() ? group[j0] : nullptr, day,
                                               it->who.key ^ MIGRANT_ROAD_SALT);
                toll.lost) {
                const bool beasts = toll.lair != NO_SETTLEMENT;
                record(from, beasts ? EventType::TakenByBeasts : EventType::ResidentKilled, day,
                       beasts ? toll.lair : 0, it->who.key, it->why, rep[i].events);
                ++logs[i].perished;
                it = from.leaving.erase(it);
                any = true;
                continue;
            }
            if (it->arrives > day) { ++it; continue; }
            // Соседа нет в группе — житель возвращается домой.
            const usize j = j0 < group.size() ? j0 : i;
            Settlement& into = *group[j];
            Resident r = std::move(it->who);
            const EventId why = it->why;
            it = from.leaving.erase(it);
            auto back = std::lower_bound(into.departed.begin(), into.departed.end(), r.key);
            if (back != into.departed.end() && *back == r.key) {
                into.departed.erase(back);       // свой вернулся: дом прежний
                r.newcomer = false;
            } else {
                r.home = homeForNewcomer(into, r.key);
                r.house = NO_HOUSE;              // в чужой деревне дома нет
                r.newcomer = true;
            }
            // Груз с работы остался дома; личный запас (3.2.9) — с ним.
            r.workedFor = 0;
            r.carrying.clear();
            r.brought.clear();
            const u64 key = r.key;
            into.residents.push_back(std::move(r));
            record(into, EventType::Arrived, day, 0, key, why, rep[j].events);
            ++logs[j].immigrated;
            any = true;
        }
    }

    // ---- Уход ----
    for (usize i = 0; i < group.size(); ++i) {
        Settlement& s = *group[i];
        if (s.links.empty()) continue;
        usize who = s.residents.size(), dest = group.size();
        EventId why = 0;
        if (s.hungerDays > 0) {
            u64 bestFood = 0, bestMouths = 1;
            for (const Link& l : s.links) {
                const usize j = indexOf(l.to);
                if (j == group.size()) continue;
                u64 food = 0, mouths = 1;
                if (!feedsOneMore(*group[j], food, mouths)) continue;
                // Больше еды на душу — сравнение дробей без деления.
                if (dest == group.size() || food * bestMouths > bestFood * mouths) {
                    dest = j;
                    bestFood = food;
                    bestMouths = mouths;
                }
            }
            if (dest != group.size()) {
                // Сперва — пришлые; нет их — свои, кто еды не добывает;
                // нет и таких — добытчики.
                enum class Turn : u8 { Newcomer, Idle, Feeder };
                auto turnOf = [](const Resident& r) {
                    return r.newcomer ? Turn::Newcomer : feeds(r.job) > 0 ? Turn::Feeder : Turn::Idle;
                };
                auto canGo = [&](const Resident& r, Turn t) {
                    return r.alive && r.job != Profession::Elder && turnOf(r) == t;
                };
                for (const Turn t : { Turn::Newcomer, Turn::Idle, Turn::Feeder }) {
                    u32 movable = 0;
                    for (const Resident& r : s.residents) movable += canGo(r, t) ? 1u : 0u;
                    if (movable == 0) continue;
                    u32 pick = sim::belowOf(
                        sim::randomKey(s.worldSeed, content::RAND_MIGRATION, s.id, day), movable);
                    for (usize k = 0; k < s.residents.size(); ++k) {
                        if (!canGo(s.residents[k], t) || pick-- != 0) continue;
                        who = k;
                        break;
                    }
                    break;
                }
                why = s.hunger;
            }
        } else {
            for (usize k = 0; k < s.residents.size() && who == s.residents.size(); ++k) {
                const Resident& r = s.residents[k];
                if (!r.alive) continue;
                const SiteKind kind = professions().get(r.job).site;
                if (kind == SiteKind::None) continue;
                const Site* here = s.siteOf(kind);
                if (!here || !siteExhausted(*here)) continue;
                for (const Link& l : s.links) {
                    const usize j = indexOf(l.to);
                    if (j == group.size()) continue;
                    const Site* there = group[j]->siteOf(kind);
                    if (!there || siteExhausted(*there)) continue;
                    u64 food = 0, mouths = 1;
                    if (!feedsOneMore(*group[j], food, mouths)) continue;
                    dest = j;
                    who = k;
                    why = lastEvent(s, EventType::SiteExhausted, (u64)kind);
                    break;
                }
            }
        }
        if (dest == group.size() || who == s.residents.size()) continue;

        u32 days = 1;
        for (const Link& l : s.links) if (l.to == group[dest]->id) days = l.days;
        Resident r = std::move(s.residents[who]);
        s.residents.erase(s.residents.begin() + (std::ptrdiff_t)who);
        if (!r.newcomer) {
            auto at = std::lower_bound(s.departed.begin(), s.departed.end(), r.key);
            if (at == s.departed.end() || *at != r.key) s.departed.insert(at, r.key);
        }
        const EventId left = record(s, EventType::Left, day, 0, r.key, why, rep[i].events);
        if (feeds(r.job) > 0) s.lastLoss = left;
        Migrant m;
        m.who = std::move(r);
        m.to = group[dest]->id;
        m.arrives = day + days;
        m.why = left;
        s.leaving.push_back(std::move(m));
        ++logs[i].emigrated;
        any = true;
    }
    return any;
}

/// Роли, у которых есть наследник (SETL-004): без них деревня теряет
/// задания, прилавок, починку и лечение навсегда.
constexpr Profession INHERITED_ROLES[] = { Profession::Elder, Profession::Trader,
                                           Profession::Smith, Profession::Healer };

/// Вид жителя с этой ролью — тот же, что даёт база (npcTypeOf).
u16 roleNpcType(Profession p) {
    switch (p) {
        case Profession::Elder:  return npcTypeOf(world::Household::Elder);
        case Profession::Trader: return npcTypeOf(world::Household::Trader);
        case Profession::Smith:  return npcTypeOf(world::Household::Smith);
        case Profession::Healer: return npcTypeOf(world::Household::Healer);
        default:                 return npc::NPC_VILLAGER;
    }
}

/// Работник без роли: может принять дело погибшего. Стража, хозяева
/// общих построек и носители ролей держат своё.
bool canInherit(const Resident& r) {
    return r.alive && (r.job == Profession::Farmer || r.job == Profession::Woodcutter ||
                       r.job == Profession::Miner || r.job == Profession::Hunter);
}

/// Гибель жителя в журнале — причина того, что за ней последовало; 0 —
/// записи уже нет (журнал короче жизни поселения).
EventId deathOf(const Settlement& s, u64 key) {
    for (auto it = s.journal.rbegin(); it != s.journal.rend(); ++it)
        if ((it->type == EventType::ResidentKilled || it->type == EventType::Starved ||
             it->type == EventType::TakenByBeasts) &&
            it->target == key)
            return it->id;
    return 0;
}

/// Наследование ролей за сутки (SETL-004; решение автора 31 октября
/// 2026). Роль погибшего — старосты, торговца, кузнеца или лекаря — в
/// полночь принимает работник деревни (по ключу суток): событие
/// Inherited, о нём помнят. Работника нет — роль приносит переселенец:
/// работник соседа по дороге идёт сюда и, придя, принимает дело в ту
/// же полночь — приход раньше наследования (migrateDay). Пришлый в пути
/// — второго не шлют.
bool inheritDay(const std::vector<Settlement*>& group, u64 day, std::vector<DayLog>& logs,
                std::vector<Report>& rep) {
    auto indexOf = [&](SettlementId id) -> usize {
        for (usize i = 0; i < group.size(); ++i) if (group[i]->id == id) return i;
        return group.size();
    };
    bool any = false;
    for (usize i = 0; i < group.size(); ++i) {
        Settlement& s = *group[i];
        for (const Profession role : INHERITED_ROLES) {
            // Роль была и пустует: носитель погиб, живого нет.
            const Resident* dead = nullptr;
            bool held = false;
            for (const Resident& r : s.residents) {
                if (r.job != role) continue;
                if (r.alive) { held = true; break; }
                dead = &r;
            }
            if (held || !dead) continue;
            const EventId why = deathOf(s, dead->key);

            // Сперва — из тех, кто еды не добывает: деревня, где
            // земледельцев ровно на прокорм, иначе начала бы голодать
            // (проверяющий, 31 октября 2026).
            bool spare = false;
            for (const Resident& r : s.residents) spare = spare || (canInherit(r) && feeds(r.job) == 0);
            auto eligible = [&](const Resident& r) { return canInherit(r) && (!spare || feeds(r.job) == 0); };
            u32 n = 0;
            for (const Resident& r : s.residents) n += eligible(r) ? 1u : 0u;
            if (n > 0) {
                u32 pick = sim::belowOf(
                    sim::randomKey(s.worldSeed, content::RAND_HEIR, s.id, day, (u64)role), n);
                for (Resident& r : s.residents) {
                    if (!eligible(r) || pick-- != 0) continue;
                    r.job     = role;
                    r.npcType = roleNpcType(role);
                    r.heir    = true;
                    // Ход жизни из базы и времени, а не вмешательство:
                    // «тронуто» не ставится — забытое и построенное заново
                    // проживёт то же (как уход и приход, migrateDay). Иначе
                    // смерть от угрозы суток (INTEG-009) уводила бы в
                    // сохранение регионы, где игрока не было.
                    record(s, EventType::Inherited, day, 0, r.key, why, rep[i].events);
                    any = true;
                    break;
                }
                continue;
            }

            bool coming = false;
            for (const Settlement* g : group)
                for (const Migrant& m : g->leaving) coming = coming || m.to == s.id;
            if (coming) continue;
            // Пришлого шлют только туда, где есть живые и где его
            // прокормят, — по правилу переселения (feedsOneMore). Иначе
            // голодная или вырезанная деревня забирала бы работников
            // региона без конца: пришлый от голода умирает и уходит
            // первым, роль пустеет, шлют следующего (проверяющий,
            // 31 октября 2026).
            u64 food = 0, mouths = 1;
            if (s.alive() == 0 || !feedsOneMore(group, s, food, mouths)) continue;
            for (const Link& l : s.links) {
                const usize j = indexOf(l.to);
                if (j == group.size()) continue;
                Settlement& from = *group[j];
                // Голодный сосед своих не отдаёт; из сытого идёт сперва
                // тот, кто еды не добывает.
                if (from.hungerDays > 0) continue;
                usize who = from.residents.size();
                for (usize k = 0; k < from.residents.size() && who == from.residents.size(); ++k)
                    if (canInherit(from.residents[k]) && feeds(from.residents[k].job) == 0) who = k;
                for (usize k = 0; k < from.residents.size() && who == from.residents.size(); ++k)
                    if (canInherit(from.residents[k])) who = k;
                if (who == from.residents.size()) continue;
                Resident r = std::move(from.residents[who]);
                from.residents.erase(from.residents.begin() + (std::ptrdiff_t)who);
                if (!r.newcomer) {
                    auto at = std::lower_bound(from.departed.begin(), from.departed.end(), r.key);
                    if (at == from.departed.end() || *at != r.key) from.departed.insert(at, r.key);
                }
                const EventId left = record(from, EventType::Left, day, 0, r.key, why, rep[j].events);
                if (feeds(r.job) > 0) from.lastLoss = left;
                Migrant m;
                m.who = std::move(r);
                m.to = s.id;
                m.arrives = day + l.days;
                m.why = left;
                from.leaving.push_back(std::move(m));
                ++logs[j].emigrated;
                any = true;
                break;
            }
        }
    }
    return any;
}

} // namespace

namespace {

/// Кого угроза может унести (решения автора 2 ноября 2026): живого, если
/// живых больше половины начального числа, — но не того, за кем голод.
/// Кормильца — никогда: сколько еды даст его место, видно только по
/// суткам (поле, угодья, отрастание), и на бумаге лишний кормилец
/// оказывался тем, без кого через сотни суток начинался голод. Носителя
/// роли (староста, торговец, кузнец, лекарь) — только если его дело
/// примет работник, который еды не добывает (inheritDay берёт такого
/// первым): иначе с поля ушёл бы кормилец, а пришлый от соседа мог бы
/// оказаться кормильцем там. Возвращает, сколько таких; в out — они, по
/// порядку жителей.
u32 threatPrey(const Settlement& s, std::vector<const Resident*>* out) {
    const u32 alive = s.alive();
    if (alive == 0 || alive * 2 <= s.founders) return 0;
    bool spare = false;
    for (const Resident& r : s.residents) spare = spare || (canInherit(r) && feeds(r.job) == 0);
    auto isRole = [](Profession p) {
        for (const Profession role : INHERITED_ROLES) if (role == p) return true;
        return false;
    };
    u32 n = 0;
    for (const Resident& r : s.residents) {
        if (!r.alive || feeds(r.job) > 0) continue;
        if (isRole(r.job) && s.count(r.job) == 1 && !spare) continue;
        ++n;
        if (out) out->push_back(&r);
    }
    return n;
}

} // namespace

bool threatPossible(const Settlement& s) { return threatPrey(s, nullptr) > 0; }

namespace {

/// Логово, чьи звери грозят деревне: пока на них не ответили поручением
/// и деревню не освободили (как угроза «звери» в situationOf).
SettlementId openLair(const Settlement& s, u64 day) {
    if (s.freed != 0) return NO_SETTLEMENT;
    const u64 since = day > SITUATION_RECENT_DAYS ? day - SITUATION_RECENT_DAYS : 0;
    for (const SettlementId l : s.lairs)
        if (!answered(s, l, since)) return l;
    return NO_SETTLEMENT;
}

} // namespace

RoadToll roadToll(const Settlement& from, const Settlement* to, u64 day, u64 what) {
    RoadToll t;
    t.lair = openLair(from, day);
    if (t.lair == NO_SETTLEMENT && to) t.lair = openLair(*to, day);
    const u32 n = t.lair != NO_SETTLEMENT ? BEAST_DAYS : RAID_DAYS;
    t.lost = sim::belowOf(sim::randomKey(from.worldSeed, content::RAND_ROAD_THREAT, from.id, day, what), n) == 0;
    if (!t.lost) t.lair = NO_SETTLEMENT;
    return t;
}

ThreatToll threatToll(const Settlement& s, u64 day) {
    ThreatToll t;
    std::vector<const Resident*> prey;
    if (threatPrey(s, &prey) == 0) return t;
    auto roll = [&](u64 what, u32 n) {
        return sim::belowOf(sim::randomKey(s.worldSeed, content::RAND_THREAT, s.id, day, what), n) == 0;
    };
    // Звери соседнего логова — пока на них не ответили поручением и
    // деревню не освободили (как угроза «звери» в situationOf).
    SettlementId lair = openLair(s, day);
    bool hit = lair != NO_SETTLEMENT && roll(1, BEAST_DAYS);
    if (!hit) {
        lair = NO_SETTLEMENT;
        // Ночной набег — в любой деревне; каждый страж отбивает его со
        // своей долей.
        if (roll(2, RAID_DAYS)) {
            hit = true;
            u64 guard = 0;
            for (const Resident& r : s.residents)
                if (r.alive && r.job == Profession::Guard && roll(0x100 + guard++, GUARD_REPEL)) hit = false;
        }
    }
    if (!hit) return t;
    // Кого — по ключу поселения и суток, из тех, кого можно, по порядку
    // жителей.
    t.victim = prey[sim::belowOf(sim::randomKey(s.worldSeed, content::RAND_THREAT, s.id, day, 3),
                                 (u32)prey.size())]->key;
    t.lair = lair;
    return t;
}

Report advance(Settlement& s, f64 now, GatherWorld* gather) {
    return settlement::advance(std::vector<Settlement*>{ &s }, now, gather).front();
}

std::vector<Report> advance(const std::vector<Settlement*>& group, f64 now, GatherWorld* gather) {
    CatchUpPtr c = startCatchUp(group, now);
    runCatchUp(*c, gather, nullptr);
    return catchUpReports(*c);
}

// ---- Проход догона (advance; частями — SIM-001) ----

namespace {
/// Прошлые сутки: состояние группы после них и их итог. Первая запись —
/// состояние до первых суток.
struct Past {
    std::vector<State>  states;
    std::vector<DayLog> logs;
    bool quiet = true;
};
} // namespace

struct CatchUp {
    std::vector<Settlement*> group;
    f64 now = 0.0;
    std::vector<Report> rep;
    /// С каких суток живёт каждый; группа — с самых ранних (lo), а в
    /// строю все — с самых поздних (hi).
    std::vector<u64> from;
    u64 to = 0, lo = 0, hi = 0;
    /// Последние прожитые (или пройденные повтором) сутки и сколько
    /// прожито по одним — с начала догона, а не вызова: предел
    /// MAX_LIVED_DAYS тот же при любой нарезке.
    u64 day = 0, lived = 0;
    std::vector<Past> past;
    bool done = false;

    std::vector<State> statesOf(u64 d) const {
        std::vector<State> v;
        v.reserve(group.size());
        for (const Settlement* s : group) v.push_back(stateOf(*s, d));
        return v;
    }

    /// Конец: время идёт только вперёд — загруженное поселение,
    /// посчитанное дальше, чем сейчас мир, назад не откатывается.
    void finish(bool truncated) {
        for (Settlement* s : group)
            if (now > s->simulatedTo) s->simulatedTo = now;
        if (truncated) {
            for (Report& r : rep) r.truncated = true;
            LOGW("Поселения (%d, %d) и ещё %zu: цикла нет за %llu суток, остальные %llu не посчитаны",
                 group[0]->sx, group[0]->sz, group.size() - 1, (unsigned long long)MAX_LIVED_DAYS,
                 (unsigned long long)(to - day));
        }
        past.clear();
        done = true;
    }

    /// Остановка на границе суток: прожитое до `day` — время поселения
    /// (dayOf(simulatedTo) == day), с него продолжит и загрузка.
    void pause() {
        const f64 at = (f64)day * (f64)world::DayCycle::DAY_LENGTH_SEC;
        for (Settlement* s : group)
            if (at > s->simulatedTo) s->simulatedTo = at;
    }

    bool run(GatherWorld* gather, u64* budget);
};

void CatchUpDelete::operator()(CatchUp* c) const { delete c; }

CatchUpPtr startCatchUp(const std::vector<Settlement*>& group, f64 now) {
    CatchUpPtr c(new CatchUp);
    c->group = group;
    c->now = now;
    const usize n = group.size();
    c->rep.resize(n);
    c->to = dayOf(now);
    c->from.resize(n);
    c->lo = ~0ull;
    c->hi = 0;
    for (usize i = 0; i < n; ++i) {
        c->from[i] = dayOf(group[i]->simulatedTo);
        if (c->to > c->from[i]) c->rep[i].days = c->to - c->from[i];
        c->lo = std::min(c->lo, c->from[i]);
        c->hi = std::max(c->hi, c->from[i]);
    }
    if (n == 0 || c->to <= c->lo) {
        c->day = c->to;
        c->finish(false);
        return c;
    }
    c->day = c->lo;
    c->past.push_back({ c->statesOf(c->lo), std::vector<DayLog>(n) });
    return c;
}

bool runCatchUp(CatchUp& c, GatherWorld* gather, u64* budget) { return c.run(gather, budget); }

const std::vector<Report>& catchUpReports(const CatchUp& c) { return c.rep; }

bool CatchUp::run(GatherWorld* gather, u64* budget) {
    if (done) return true;
    const usize n = group.size();
    while (day < to) {
        // Предел исчерпан — стоп на границе суток; продолжение — тот же
        // проход.
        if (budget && *budget == 0) {
            pause();
            return false;
        }
        if (lived >= MAX_LIVED_DAYS) {
            finish(true);
            return true;
        }
        ++day;
        ++lived;
        Past today;
        today.logs.resize(n);
        u64 cost = 0;
        for (usize i = 0; i < n; ++i) {
            if (day <= from[i]) continue;   // эти сутки у него уже прожиты
            const usize before = rep[i].events.size();
            liveDay(*group[i], day, today.logs[i], rep[i].events, gather);
            today.quiet = today.quiet && rep[i].events.size() == before &&
                          !today.logs[i].skippedWork && !today.logs[i].unrepeatable;
            ++rep[i].livedDays;
            ++cost;
        }
        if (budget) *budget -= std::min(*budget, cost);
        // Обмен и переселение — когда все в строю: караван и путник не
        // ждут того, кто стоит. Уход и приход — события: такие сутки в
        // повтор не берутся.
        if (day > hi) {
            // Наследование — до отправки: дело погибшего в эту ночь (угроза
            // суток, INTEG-009) свой работник принимает раньше, чем
            // караван увёз бы его нормы как избыток. И после прихода:
            // пришлый принимает дело в ту же полночь (SETL-004).
            if (inheritDay(group, day, today.logs, rep)) today.quiet = false;
            if (exchangeDay(group, day, today.logs, rep)) today.quiet = false;
            if (migrateDay(group, day, today.logs, rep)) today.quiet = false;
            if (inheritDay(group, day, today.logs, rep)) today.quiet = false;
        }
        for (usize i = 0; i < n; ++i) merge(rep[i], today.logs[i], 1);
        today.states = statesOf(day);
        // Пока не все в строю, повтора нет: кто-то стоял, а не жил.
        if (day <= hi) {
            past.clear();
            past.push_back(std::move(today));
            continue;
        }

        // Состояние уже было — дальше группа повторяет цикл из суток
        // между тем разом и этим. Целые повторы — умножением, но только
        // тихого цикла: сутки с событием проживаются всегда, иначе
        // журнал зависел бы от того, как нарезан догон.
        for (usize j = past.size(); j-- > 0;) {
            if (!(past[j].states == today.states)) continue;
            bool quiet = today.quiet;
            for (usize k = j + 1; k < past.size(); ++k) quiet = quiet && past[k].quiet;
            const u64 period = past.size() - j;
            u64 cycles = quiet ? (to - day) / period : 0;
            // Угроза — по ключу суток (INTEG-009): цикл не перешагивает
            // сутки, в которые она кого-то унесёт. В тихом цикле живые и
            // журнал те же, и ответ на каждые сутки — тот же, что прожить их.
            // Унести некого — смотреть сутки незачем; есть кого — набег
            // выпадет в среднем за RAID_DAYS, деленные на долю, которую
            // не отбивает стража: просмотр короткий.
            bool threatened = false;
            for (usize i = 0; i < n && !threatened; ++i) threatened = threatPossible(*group[i]);
            if (cycles > 0 && threatened) {
                const u64 limit = day + cycles * period;
                for (u64 d = day + 1; d <= limit; ++d) {
                    bool toll = false;
                    for (usize i = 0; i < n && !toll; ++i) toll = threatToll(*group[i], d).victim != 0;
                    if (toll) { cycles = (d - 1 - day) / period; break; }
                }
            }
            // Угроза дороге (SIM-004) — так же: цикл не перешагивает
            // сутки, в которые пропал бы караван. Какие караваны в пути в
            // какие сутки цикла — по журналам суток цикла (DayLog::onRoad).
            if (cycles > 0) {
                auto groupOf = [&](SettlementId id) -> const Settlement* {
                    for (usize i = 0; i < n; ++i) if (group[i]->id == id) return group[i];
                    return nullptr;
                };
                const u64 limit = day + cycles * period;
                bool lost = false;
                for (u64 d = day + 1; d <= limit && !lost; ++d) {
                    const usize k = (usize)((d - day - 1) % period);
                    const Past& p = k + 1 == period ? today : past[j + 1 + k];
                    for (usize i = 0; i < n && !lost; ++i)
                        for (const auto& [a, b] : p.logs[i].onRoad) {
                            const Settlement* f = groupOf(a);
                            if (f && roadToll(*f, groupOf(b), d, b).lost) { lost = true; break; }
                        }
                    if (lost) cycles = (d - 1 - day) / period;
                }
            }
            if (cycles > 0) {
                for (usize i = 0; i < n; ++i) {
                    for (usize k = j + 1; k < past.size(); ++k) merge(rep[i], past[k].logs[i], cycles);
                    merge(rep[i], today.logs[i], cycles);
                    // Караваны и путники в пути — те же, только сутки
                    // ушли вперёд.
                    for (Caravan& c : group[i]->outgoing) c.arrives += cycles * period;
                    for (Migrant& m : group[i]->leaving) m.arrives += cycles * period;
                }
                day += cycles * period;
            }
            break;
        }
        past.push_back(std::move(today));
        if (past.size() > CYCLE_WINDOW + 1) past.erase(past.begin());
    }
    finish(false);
    return true;
}

std::vector<Event> causes(const Settlement& s, EventId id) {
    std::vector<Event> chain;
    while (id != 0 && chain.size() < JOURNAL_MAX) {
        const Event* found = nullptr;
        for (const Event& e : s.journal) if (e.id == id) { found = &e; break; }
        if (!found) break;
        chain.push_back(*found);
        id = found->cause;
    }
    return chain;
}

// ============================================================
// Settlements
// ============================================================

namespace {

/// Сохранённое — поверх базы.
void restore(Settlement& s, const Deviation& d) {
    // Переселение: ушедших из базы нет, пришлые — целиком.
    s.residents.erase(std::remove_if(s.residents.begin(), s.residents.end(),
                                     [&](const Resident& r) {
                                         return std::binary_search(d.departed.begin(),
                                                                   d.departed.end(), r.key);
                                     }),
                      s.residents.end());
    s.departed = d.departed;
    for (const Resident& r : d.arrived) s.residents.push_back(r);
    s.leaving = d.leaving;
    for (Resident& r : s.residents)
        if (std::binary_search(d.dead.begin(), d.dead.end(), r.key)) r.alive = false;
    s.stock = d.stock;
    for (usize i = 0; i < s.sites.size() && i < d.sites.size(); ++i)
        s.sites[i].amount = std::min(d.sites[i], s.sites[i].max);
    s.hungerDays = d.hungerDays;
    s.simulatedTo = std::max(s.simulatedTo, d.simulatedTo);
    s.journal  = d.journal;
    s.hunger   = d.hunger;
    s.lastLoss = d.lastLoss;
    for (const auto& [key, day] : d.worked)
        for (Resident& r : s.residents) if (r.key == key) r.workedFor = day;
    for (const auto& [key, goods] : d.carried)
        for (Resident& r : s.residents) if (r.key == key) r.carrying = goods;
    for (const auto& [key, goods] : d.brought)
        for (Resident& r : s.residents) if (r.key == key) r.brought = goods;
    for (const auto& [key, goods] : d.owned)
        for (Resident& r : s.residents) if (r.key == key && !r.newcomer) r.own = goods;
    for (const auto& [key, job] : d.heirs)
        for (Resident& r : s.residents)
            if (r.key == key && !r.newcomer) {
                r.job     = job;
                r.npcType = roleNpcType(job);
                r.heir    = true;
            }
    s.outgoing = d.outgoing;
    s.freed = d.freed;
    s.helpers = d.helpers;
    s.errandDay = d.errandDay;
    s.gatherDay = d.gatherDay;
    s.gathered = d.gathered;
    s.touched = true;
}

Deviation deviationOf(const Settlement& s) {
    Deviation d;
    for (const Resident& r : s.residents) if (!r.alive) d.dead.push_back(r.key);
    std::sort(d.dead.begin(), d.dead.end());
    d.stock = s.stock;
    for (const Site& site : s.sites) d.sites.push_back(site.amount);
    d.hungerDays = s.hungerDays;
    d.simulatedTo = s.simulatedTo;
    d.journal  = s.journal;
    d.hunger   = s.hunger;
    d.lastLoss = s.lastLoss;
    // Отработанное ещё не закрытых суток: иначе после загрузки полночь
    // посчитала бы его второй раз.
    const u64 open = dayOf(s.simulatedTo) + 1;
    for (const Resident& r : s.residents) {
        if (r.workedFor >= open) d.worked.push_back({ r.key, r.workedFor });
        if (!r.carrying.empty()) d.carried.push_back({ r.key, r.carrying });
        if (!r.brought.empty()) d.brought.push_back({ r.key, r.brought });
        if (!r.newcomer) d.owned.push_back({ r.key, r.own });
        // Принявший дело — ремесло не из базы (SETL-004); пришлый пишется
        // целиком, с ремеслом.
        if (!r.newcomer && r.heir) d.heirs.push_back({ r.key, r.job });
    }
    d.outgoing = s.outgoing;
    d.departed = s.departed;
    for (const Resident& r : s.residents)
        if (r.newcomer) {
            Resident a = r;
            a.workedFor = 0;
            a.carrying.clear();
            a.brought.clear();
            d.arrived.push_back(std::move(a));
        }
    d.leaving = s.leaving;
    d.freed = s.freed;
    d.helpers = s.helpers;
    d.errandDay = s.errandDay;
    // Сорванное у всех на глазах ещё не закрытых суток: иначе после
    // загрузки полночь взяла бы его в норму второй раз.
    if (s.gatherDay >= open) {
        d.gatherDay = s.gatherDay;
        d.gathered = s.gathered;
    }
    return d;
}

} // namespace

Settlement* Settlements::at(const world::TerrainGenerator& terrain, i32 sx, i32 sz,
                            u64 worldSeed)
{
    const SettlementId id = settlementId(sx, sz);
    const RegionId region = regionOf(id);
    if (!regions_.count(region)) buildRegion(terrain, region, worldSeed);
    auto it = built_.find(id);
    if (it == built_.end()) return nullptr;
    finishCatchUp(region);
    advanceRegion(region);
    return &it->second;
}

namespace {
/// События догона — в журнал программы.
void logCatchUp(const CatchUp& c) {
    for (usize i = 0; i < c.group.size(); ++i)
        for (const Event& e : c.rep[i].events)
            LOGI("Поселение (%d, %d), сутки %llu: %s", c.group[i]->sx, c.group[i]->sz,
                 (unsigned long long)e.day, eventName(e.type));
}
} // namespace

Settlement* Settlements::ask(const world::TerrainGenerator& terrain, i32 sx, i32 sz,
                             u64 worldSeed)
{
    const SettlementId id = settlementId(sx, sz);
    const RegionId region = regionOf(id);
    if (!regions_.count(region)) buildRegion(terrain, region, worldSeed);
    auto it = built_.find(id);
    if (it == built_.end()) return nullptr;
    auto c = catching_.find(region);
    if (c == catching_.end()) {
        std::vector<Settlement*> group;
        for (SettlementId m : members(region)) group.push_back(&built_.at(m));
        c = catching_.emplace(region, startCatchUp(group, now_)).first;
    }
    if (!runCatchUp(*c->second, gather_, &budget_)) return nullptr;
    logCatchUp(*c->second);
    catching_.erase(c);
    return &it->second;
}

void Settlements::catchUp(u64 days) {
    budget_ = days;
    for (auto it = catching_.begin(); it != catching_.end() && budget_ > 0;) {
        if (runCatchUp(*it->second, gather_, &budget_)) {
            logCatchUp(*it->second);
            it = catching_.erase(it);
        } else {
            ++it;
        }
    }
}

bool Settlements::catchingUp(i32 sx, i32 sz) const {
    return catching_.count(regionOf(settlementId(sx, sz))) > 0;
}

void Settlements::finishCatchUp(RegionId region) {
    if (catching_.empty()) return;
    auto it = catching_.find(region);
    if (it == catching_.end()) return;
    runCatchUp(*it->second, gather_, nullptr);
    logCatchUp(*it->second);
    catching_.erase(it);
}

// ---- Заготовка регионов в рабочих потоках (SIM-001) ----
//
// Задача держит свою заготовку сама (shared_ptr): поселения уходят, а
// задача остаётся в очереди планировщика (он её не выбрасывает, а при
// stop() дорабатывает) и выполнится позже — уже без поселений и без
// рельефа. Поэтому деструктор поселений не начатую отменяет — отменённая
// рельефа не трогает, — а начатой велит не строить следующих деревень и
// дожидается её.
struct Settlements::Prefetch {
    enum : int { QUEUED = 0, RUNNING = 1, DONE = 2, CANCELLED = 3 };
    struct Region {
        const world::TerrainGenerator* terrain = nullptr;
        u64 seed = 0;
        RegionId region = 0;
        /// Базы деревень региона — только у тех клеток, где деревня есть,
        /// с растениями у колодца (wellPlants: их чанки — почти вся цена
        /// первого вопроса к деревне, INTEG-010).
        struct Village {
            SettlementId id = 0;
            Settlement s;
            std::vector<GatherPlant> plants;
        };
        std::vector<Village> out;
        std::atomic<int> state{ QUEUED };
        /// Поселения уходят — начатой задаче дальше незачем: следующей
        /// деревни она не строит.
        std::atomic<bool> stop{ false };
    };
    std::map<RegionId, std::shared_ptr<Region>> regions;

    static bool ready(const Region& r) { return r.state.load(std::memory_order_acquire) == DONE; }

    static void job(void* p) {
        auto* box = static_cast<std::shared_ptr<Region>*>(p);
        Region& r = **box;
        int queued = QUEUED;
        if (r.state.compare_exchange_strong(queued, RUNNING, std::memory_order_acq_rel)) {
            const i32 x0 = regionFirstCell(settlementX(r.region));
            const i32 z0 = regionFirstCell(settlementZ(r.region));
            for (i32 sz = z0; sz < z0 + REGION_CELLS; ++sz)
                for (i32 sx = x0; sx < x0 + REGION_CELLS; ++sx) {
                    if (r.stop.load(std::memory_order_acquire)) break;
                    Region::Village v;
                    if (!baseline(*r.terrain, sx, sz, r.seed, v.s)) continue;
                    v.id = settlementId(sx, sz);
                    wellPlants(*r.terrain, r.seed, v.s, v.plants);
                    r.out.push_back(std::move(v));
                }
            r.state.store(DONE, std::memory_order_release);
        }
        delete box;
    }
};

Settlements::Settlements() = default;

Settlements::~Settlements() {
    if (!prefetch_) return;
    // Не начатые — отменить: они не тронут рельефа. Начатые — дождаться:
    // они читают рельеф мира, а мир уходит после поселений.
    for (auto& [id, r] : prefetch_->regions) {
        r->stop.store(true, std::memory_order_release);
        int queued = Prefetch::QUEUED;
        r->state.compare_exchange_strong(queued, Prefetch::CANCELLED, std::memory_order_acq_rel);
    }
    for (auto& [id, r] : prefetch_->regions)
        while (r->state.load(std::memory_order_acquire) == Prefetch::RUNNING) std::this_thread::yield();
}

void Settlements::prefetch(const world::TerrainGenerator& terrain,
                           const std::vector<glm::ivec2>& cells, u64 worldSeed) {
    if (!jobs::gJobs.running()) return;
    if (!prefetch_) prefetch_ = std::make_unique<Prefetch>();
    // Готовые заготовки построенных регионов и тех, что вышли из кольца,
    // — прочь: иначе на долгой прогулке они копились бы.
    std::set<RegionId> wanted;
    for (const glm::ivec2 c : cells) wanted.insert(regionOf(settlementId(c.x, c.y)));
    for (auto it = prefetch_->regions.begin(); it != prefetch_->regions.end();) {
        if (Prefetch::ready(*it->second) && (regions_.count(it->first) || !wanted.count(it->first)))
            it = prefetch_->regions.erase(it);
        else
            ++it;
    }
    for (const RegionId region : wanted) {
        if (regions_.count(region) || prefetch_->regions.count(region)) continue;
        auto r = std::make_shared<Prefetch::Region>();
        r->terrain = &terrain;
        r->seed = worldSeed;
        r->region = region;
        prefetch_->regions.emplace(region, r);
        jobs::gJobs.submit(&Prefetch::job, new std::shared_ptr<Prefetch::Region>(std::move(r)));
    }
}

bool Settlements::prefetchReady(i32 sx, i32 sz) const {
    if (!prefetch_) return false;
    auto it = prefetch_->regions.find(regionOf(settlementId(sx, sz)));
    return it != prefetch_->regions.end() && Prefetch::ready(*it->second);
}

void Settlements::buildRegion(const world::TerrainGenerator& terrain, RegionId region,
                              u64 worldSeed)
{
    // Заготовка готова — базы из неё; не готова — строим здесь, как
    // прежде (она дойдёт и уйдёт при следующей уборке в prefetch).
    std::vector<Prefetch::Region::Village> ready;
    bool prepared = false;
    if (prefetch_) {
        auto it = prefetch_->regions.find(region);
        if (it != prefetch_->regions.end() && Prefetch::ready(*it->second) &&
            it->second->terrain == &terrain && it->second->seed == worldSeed) {
            ready = std::move(it->second->out);
            prepared = true;
            ++preparedUsed_;
            prefetch_->regions.erase(it);
        }
    }
    const i32 x0 = regionFirstCell(settlementX(region));
    const i32 z0 = regionFirstCell(settlementZ(region));
    for (i32 sz = z0; sz < z0 + REGION_CELLS; ++sz)
        for (i32 sx = x0; sx < x0 + REGION_CELLS; ++sx) {
            const SettlementId id = settlementId(sx, sz);
            if (built_.count(id)) continue;
            Settlement s;
            if (prepared) {
                auto r = std::find_if(ready.begin(), ready.end(),
                                      [id](const auto& v) { return v.id == id; });
                if (r == ready.end()) continue;
                s = std::move(r->s);
                // Растения у колодца — миру сбора: первый день сбора не
                // строит их чанки на главном потоке.
                if (gather_) gather_->adopt(terrain, worldSeed, s, std::move(r->plants));
            } else if (!baseline(terrain, sx, sz, worldSeed, s)) {
                continue;
            }
            if (auto p = pending_.find(id); p != pending_.end()) {
                restore(s, p->second);
                pending_.erase(p);
            }
            built_.emplace(id, std::move(s));
        }
    regions_.insert(region);
}

std::vector<SettlementId> Settlements::members(RegionId region) const {
    std::vector<SettlementId> ids;
    const i32 x0 = regionFirstCell(settlementX(region));
    const i32 z0 = regionFirstCell(settlementZ(region));
    for (i32 sz = z0; sz < z0 + REGION_CELLS; ++sz)
        for (i32 sx = x0; sx < x0 + REGION_CELLS; ++sx)
            if (built_.count(settlementId(sx, sz))) ids.push_back(settlementId(sx, sz));
    std::sort(ids.begin(), ids.end());
    return ids;
}

void Settlements::advanceRegion(RegionId region) {
    std::vector<Settlement*> group;
    for (SettlementId id : members(region)) group.push_back(&built_.at(id));
    CatchUpPtr c = startCatchUp(group, now_);
    runCatchUp(*c, gather_, nullptr);
    logCatchUp(*c);
}

Settlement* Settlements::find(SettlementId id) {
    finishCatchUp(regionOf(id));
    auto it = built_.find(id);
    return it != built_.end() ? &it->second : nullptr;
}

const Settlement* Settlements::find(SettlementId id) const {
    auto it = built_.find(id);
    return it != built_.end() ? &it->second : nullptr;
}

f32 roadLength(const std::vector<glm::vec3>& path) {
    f32 total = 0.f;
    for (usize i = 1; i < path.size(); ++i) total += glm::length(path[i] - path[i - 1]);
    return total;
}

f32 roadLeft(const std::vector<glm::vec3>& path, const glm::vec3& at) {
    if (path.empty()) return 0.f;
    const glm::vec2 p{ at.x, at.z };
    if (path.size() == 1) return glm::distance(p, glm::vec2(path[0].x, path[0].z));
    f32 bestD = std::numeric_limits<f32>::max(), after = 0.f;
    for (usize i = 1; i < path.size(); ++i) {
        const glm::vec2 a{ path[i - 1].x, path[i - 1].z }, b{ path[i].x, path[i].z };
        const glm::vec2 ab = b - a;
        const f32 l2 = glm::dot(ab, ab);
        const f32 u = l2 > 0.f ? std::clamp(glm::dot(p - a, ab) / l2, 0.f, 1.f) : 1.f;
        const f32 d = glm::distance(p, a + ab * u);
        if (d >= bestD) continue;
        bestD = d;
        // Остаток этого отрезка и все следующие — той же мерой, что
        // roadLength.
        after = (1.f - u) * glm::length(path[i] - path[i - 1]);
        for (usize k = i + 1; k < path.size(); ++k) after += glm::length(path[k] - path[k - 1]);
    }
    return bestD + after;
}

f32 travelPace(const std::vector<glm::vec3>& path, f32 progress, f32 pace, const glm::vec3& at) {
    constexpr f32 SLOWEST = 0.01f;
    if (pace <= 0.f) return 0.f;
    const f32 recordLeft = (1.f - std::clamp(progress, 0.f, 1.f)) * roadLength(path);
    // Отставание (минус — ушёл вперёд) выбирается за TRAVEL_CATCH_UP_S:
    // постоявший полминуты догоняет запись за десятки секунд, а не к
    // концу дороги.
    const f32 lag = roadLeft(path, at) - recordLeft;
    return std::max(SLOWEST, pace + lag / TRAVEL_CATCH_UP_S);
}

glm::vec3 alongRoad(const std::vector<glm::vec3>& path, f32 progress) {
    if (path.empty()) return glm::vec3(0.f);
    if (path.size() == 1) return path.front();
    f32 left = std::clamp(progress, 0.f, 1.f) * roadLength(path);
    for (usize i = 1; i < path.size(); ++i) {
        const f32 len = glm::length(path[i] - path[i - 1]);
        if (left <= len || i + 1 == path.size())
            return path[i - 1] + (path[i] - path[i - 1]) * (len > 0.f ? std::min(1.f, left / len) : 1.f);
        left -= len;
    }
    return path.back();
}

u32 roadBends(const std::vector<glm::vec3>& path, f32 progress, std::vector<glm::vec3>& bends) {
    bends.clear();
    if (path.size() < 3) return 0;
    const f32 done = std::clamp(progress, 0.f, 1.f) * roadLength(path);
    f32 at = 0.f;
    bool found = false;
    u32 next = 0;
    for (usize i = 1; i + 1 < path.size(); ++i) {
        at += glm::length(path[i] - path[i - 1]);
        if (!found && at > done) { next = (u32)bends.size(); found = true; }
        bends.push_back(path[i]);
    }
    return found ? next : (u32)bends.size();
}

std::vector<glm::vec3> roadPoints(const Settlement& s, SettlementId to, const glm::vec3& a,
                                  const glm::vec3& b) {
    std::vector<glm::vec3> out;
    for (const Link& l : s.links) {
        if (l.to != to || l.road.size() < 2) continue;
        for (const glm::ivec2& p : l.road) out.push_back({ (f32)p.x + 0.5f, a.y, (f32)p.y + 0.5f });
        out.front() = a;
        out.back() = b;
        return out;
    }
    return { a, b };
}

namespace {

/// Караван на дороге — где он сейчас: вышел в полночь суток отправки,
/// придёт в полночь суток прибытия; доля пути — по часам мира.
bool caravanView(const std::map<SettlementId, Settlement>& built, SettlementId from,
                 const Settlement& s, const Caravan& c, f64 now, CaravanView& v) {
    auto to = built.find(c.to);
    if (to == built.end()) return false;
    const f64 day = (f64)world::DayCycle::DAY_LENGTH_SEC;
    u32 days = 1;
    for (const Link& l : s.links) if (l.to == c.to) days = l.days;
    const f64 leaves = (f64)(c.arrives - std::min<u64>(c.arrives, days)) * day;
    v.from = from;
    v.to = c.to;
    v.key = caravanKey(from, c.to, c.arrives);
    v.a = glm::vec3(s.site.center) + glm::vec3(0.5f, 0.f, 0.5f);
    v.b = glm::vec3(to->second.site.center) + glm::vec3(0.5f, 0.f, 0.5f);
    v.path = roadPoints(s, c.to, v.a, v.b);
    v.progress = (f32)std::clamp((now - leaves) / ((f64)days * day), 0.0, 1.0);
    v.pace = (f32)(roadLength(v.path) / ((f64)days * day));
    v.cargo = c.cargo;
    return true;
}

} // namespace

void Settlements::caravans(std::vector<CaravanView>& out) const {
    for (const auto& [id, s] : built_) {
        // Регион догоняет (ask): его караваны — дней или лет назад, и в
        // мир по ним вышел бы караванщик, давно дошедший; выйдут, когда
        // регион догонит время.
        if (!catching_.empty() && catching_.count(regionOf(id))) continue;
        for (const Caravan& c : s.outgoing) {
            CaravanView v;
            if (caravanView(built_, id, s, c, now_, v)) out.push_back(std::move(v));
        }
    }
}

bool Settlements::caravan(SettlementId from, u64 key, CaravanView& out) const {
    if (!catching_.empty() && catching_.count(regionOf(from))) return false;
    auto it = built_.find(from);
    if (it == built_.end()) return false;
    for (const Caravan& c : it->second.outgoing)
        if (caravanKey(from, c.to, c.arrives) == key) return caravanView(built_, from, it->second, c, now_, out);
    return false;
}

bool Settlements::caravanOnRoad(SettlementId from, u64 key) const {
    auto it = built_.find(from);
    if (it == built_.end()) return false;
    for (const Caravan& c : it->second.outgoing)
        if (caravanKey(from, c.to, c.arrives) == key) return true;
    return false;
}

namespace {

/// Путник на дороге — где он сейчас: как караван, вышел в полночь суток
/// ухода и придёт в полночь суток прихода.
bool migrantView(const std::map<SettlementId, Settlement>& built, SettlementId from,
                 const Settlement& s, const Migrant& m, f64 now, MigrantView& v) {
    auto to = built.find(m.to);
    if (to == built.end()) return false;
    const f64 day = (f64)world::DayCycle::DAY_LENGTH_SEC;
    u32 days = 1;
    for (const Link& l : s.links) if (l.to == m.to) days = l.days;
    const f64 leaves = (f64)(m.arrives - std::min<u64>(m.arrives, days)) * day;
    v.from = from;
    v.to = m.to;
    v.key = m.who.key;
    v.npcType = m.who.npcType;
    v.a = glm::vec3(s.site.center) + glm::vec3(0.5f, 0.f, 0.5f);
    v.b = glm::vec3(to->second.site.center) + glm::vec3(0.5f, 0.f, 0.5f);
    v.path = roadPoints(s, m.to, v.a, v.b);
    v.progress = (f32)std::clamp((now - leaves) / ((f64)days * day), 0.0, 1.0);
    v.pace = (f32)(roadLength(v.path) / ((f64)days * day));
    return true;
}

} // namespace

void Settlements::migrants(std::vector<MigrantView>& out) const {
    for (const auto& [id, s] : built_) {
        // Регион догоняет — путники его ещё в прошлом (как у caravans).
        if (!catching_.empty() && catching_.count(regionOf(id))) continue;
        for (const Migrant& m : s.leaving) {
            MigrantView v;
            if (migrantView(built_, id, s, m, now_, v)) out.push_back(v);
        }
    }
}

bool Settlements::migrant(SettlementId from, u64 key, MigrantView& out) const {
    auto it = built_.find(from);
    if (it == built_.end()) return false;
    for (const Migrant& m : it->second.leaving)
        if (m.who.key == key) return migrantView(built_, from, it->second, m, now_, out);
    return false;
}

bool Settlements::migrantOnRoad(SettlementId from, u64 key) const {
    auto it = built_.find(from);
    if (it == built_.end()) return false;
    for (const Migrant& m : it->second.leaving) if (m.who.key == key) return true;
    return false;
}

bool Settlements::movedAway(SettlementId home, u64 key) const {
    auto it = built_.find(home);
    if (it == built_.end()) return false;
    return !it->second.resident(key) && !migrantOnRoad(home, key);
}

std::vector<Stock> Settlements::robCaravan(SettlementId from, u64 key, u64 source) {
    finishCatchUp(regionOf(from));
    auto it = built_.find(from);
    if (it == built_.end()) return {};
    Settlement& s = it->second;
    for (auto c = s.outgoing.begin(); c != s.outgoing.end(); ++c) {
        if (caravanKey(from, c->to, c->arrives) != key) continue;
        std::vector<Event> events;
        record(s, EventType::CaravanLost, dayOf(now_), source, c->to, 0, events);
        std::vector<Stock> cargo = std::move(c->cargo);
        s.outgoing.erase(c);
        s.touched = true;
        LOGI("Поселение (%d, %d): караван пропал в пути", s.sx, s.sz);
        return cargo;
    }
    return {};
}

bool Settlements::bossSlain(SettlementId where, u64 source, u64 siteKey) {
    finishCatchUp(regionOf(where));
    auto it = built_.find(where);
    if (it == built_.end()) return false;
    Settlement& s = it->second;
    std::vector<Event> events;
    record(s, EventType::BossSlain, dayOf(now_), source, siteKey, 0, events);
    s.touched = true;
    LOGI("Поселение (%d, %d): весть — хозяин подземелья пал", s.sx, s.sz);
    return true;
}

bool Settlements::markAssault(SettlementId home, u64 residentKey, u64 source) {
    finishCatchUp(regionOf(home));
    auto it = built_.find(home);
    if (it == built_.end() || source == 0) return false;
    Settlement& s = it->second;
    const u64 day = dayOf(now_);
    // Штраф — раз на жителя, участника и сутки: молотить одного жителя
    // не дороже одного удара. Помнит его сам свод, а не журнал (сутки
    // сменились — память чистая): запись в журнале о каждом ударе
    // вытесняла из его 64 мест беды и ответы на них (проверяющий,
    // 31 октября 2026). После загрузки в те же сутки удар по тому же
    // жителю стоит штрафа ещё раз — редкость, и в сторону строгости.
    if (day != assaultDay_) {
        assaultPenalized_.clear();
        assaultDay_ = day;
    }
    const bool fresh = assaultPenalized_
        .insert(sim::mix64(home ^ (residentKey * 0x9E3779B97F4A7C15ull) ^
                           (source * 0xC2B2AE3D27D4EB4Full)))
        .second;
    // В журнале — одна запись на участника и сутки: отметке «напал»
    // этого хватает (assaultedBy), двое ударивших — две записи.
    const EventId id = eventId(s.worldSeed, home, EventType::Assaulted, day,
                               source * 0x9E3779B97F4A7C15ull);
    bool seen = false;
    for (const Event& e : s.journal) seen = seen || e.id == id;
    if (!seen) {
        Event e;
        e.id     = id;
        e.type   = EventType::Assaulted;
        e.day    = day;
        e.where  = home;
        e.source = source;
        e.target = residentKey;
        remember(s, e);
        s.touched = true;
        LOGI("Поселение (%d, %d), сутки %llu: %s", s.sx, s.sz, (unsigned long long)day,
             eventName(e.type));
    }
    return fresh;
}

bool Settlements::assaultedBy(SettlementId home, u64 source) const {
    const std::vector<Event>* journal = nullptr;
    if (auto it = built_.find(home); it != built_.end()) journal = &it->second.journal;
    else if (auto p = pending_.find(home); p != pending_.end()) journal = &p->second.journal;
    if (!journal || source == 0) return false;
    const u64 today = dayOf(now_);
    // Журнал — по порядку времени: откуп снимает всё, что было до него.
    bool marked = false;
    for (const Event& e : *journal) {
        if (e.source != source) continue;
        if ((e.type == EventType::Assaulted || e.type == EventType::ResidentKilled) &&
            e.day + ASSAULT_MARK_DAYS >= today)
            marked = true;
        else if (e.type == EventType::Atoned)
            marked = false;
    }
    return marked;
}

bool Settlements::atone(SettlementId home, u64 source) {
    finishCatchUp(regionOf(home));
    auto it = built_.find(home);
    if (it == built_.end() || !assaultedBy(home, source)) return false;
    Settlement& s = it->second;
    // Номер — от суток, участника и того, который это его откуп в
    // журнале: второй откуп за сутки (после нового удара) — другая
    // запись. Длина журнала тут не годится: у полного журнала она одна.
    const u64 day = dayOf(now_);
    u64 nth = 0;
    for (const Event& seen : s.journal)
        nth += seen.type == EventType::Atoned && seen.source == source ? 1u : 0u;
    Event e;
    e.id     = eventId(s.worldSeed, home, EventType::Atoned, day,
                       source ^ ((nth + 1) * 0x9E3779B97F4A7C15ull));
    e.type   = EventType::Atoned;
    e.day    = day;
    e.where  = home;
    e.source = source;
    e.target = source;
    remember(s, e);
    s.touched = true;
    LOGI("Поселение (%d, %d), сутки %llu: %s", s.sx, s.sz, (unsigned long long)day,
         eventName(e.type));
    return true;
}

bool Settlements::answer(SettlementId where, u64 source, u64 causeKey, EventId cause) {
    finishCatchUp(regionOf(where));
    auto it = built_.find(where);
    if (it == built_.end() || causeKey == 0) return false;
    Settlement& s = it->second;
    // Ответ один, пока беда «недавняя» — то же окно, что у situationOf:
    // второй раз номер того же ответа в тот же день уже в журнале. Звери
    // логова притихают на SITUATION_RECENT_DAYS; вернулись позже — ответ
    // на них новый, иначе угроза стояла бы вечно, а поручение о тех же
    // зверях шло бы по кругу.
    const u64 today = dayOf(now_);
    const u64 since = today > SITUATION_RECENT_DAYS ? today - SITUATION_RECENT_DAYS : 0;
    if (answered(s, causeKey, since)) return false;
    std::vector<Event> events;
    record(s, EventType::Answered, dayOf(now_), source, causeKey, cause, events);
    s.touched = true;
    LOGI("Поселение (%d, %d): на беду ответили", s.sx, s.sz);
    return true;
}

bool Settlements::helped(SettlementId where, u64 source, u64 questId) {
    finishCatchUp(regionOf(where));
    auto it = built_.find(where);
    if (it == built_.end() || source == 0) return false;
    Settlement& s = it->second;
    std::vector<Event> events;
    record(s, EventType::Helped, dayOf(now_), source, questId, 0, events);
    const auto at = std::lower_bound(s.helpers.begin(), s.helpers.end(), source);
    if (at == s.helpers.end() || *at != source) s.helpers.insert(at, source);
    s.touched = true;
    return true;
}

Settlements::Whereabouts Settlements::whereabouts(SettlementId home, u64 key) const {
    Whereabouts w;
    if (key == 0) return w;
    // Дома — прежде всего.
    if (auto it = built_.find(home); it != built_.end())
        if (const Resident* r = it->second.resident(key)) {
            w.resident = r;
            w.at = home;
            return w;
        }
    // Ушёл: у соседа по региону или на дороге к нему.
    const RegionId region = regionOf(home);
    for (const auto& [id, s] : built_) {
        if (regionOf(id) != region || id == home) continue;
        if (const Resident* r = s.resident(key)) {
            w.resident = r;
            w.at = id;
            return w;
        }
    }
    for (const auto& [id, s] : built_) {
        if (regionOf(id) != region) continue;
        for (const Migrant& m : s.leaving)
            if (m.who.key == key) {
                w.onRoad = true;
                w.at = m.to;
                return w;
            }
    }
    return w;
}

bool Settlements::remembersHelp(SettlementId where, u64 source) const {
    auto it = built_.find(where);
    if (it == built_.end() || source == 0) return false;
    return std::binary_search(it->second.helpers.begin(), it->second.helpers.end(), source);
}

bool Settlements::markFreed(SettlementId where) {
    finishCatchUp(regionOf(where));
    auto it = built_.find(where);
    if (it == built_.end()) return false;
    Settlement& s = it->second;
    if (s.freed == 0) s.freed = dayOf(now_) + 1;
    s.threatMemo = {};   // пост стражи спросит угрозу заново
    s.touched = true;
    LOGI("Поселение (%d, %d): освобождено", s.sx, s.sz);
    return true;
}

bool Settlements::isDead(SettlementId home, u64 residentKey) const {
    if (auto it = built_.find(home); it != built_.end()) {
        const Resident* r = it->second.resident(residentKey);
        return r && !r->alive;
    }
    if (auto p = pending_.find(home); p != pending_.end())
        return std::binary_search(p->second.dead.begin(), p->second.dead.end(), residentKey);
    return false;
}

bool Settlements::alarmed(SettlementId home, u64 days) const {
    const std::vector<Event>* journal = nullptr;
    if (auto it = built_.find(home); it != built_.end()) journal = &it->second.journal;
    else if (auto p = pending_.find(home); p != pending_.end()) journal = &p->second.journal;
    // Сутки, которые закроет полночь, — как у записи (alarmedOn).
    return journal && alarmedOn(*journal, days, dayOf(now_) + 1);
}

bool Settlements::wellOf(SettlementId home, glm::vec3& out) const {
    auto it = built_.find(home);
    if (it == built_.end()) return false;
    const glm::ivec3 c = it->second.site.center;
    out = { (f32)c.x + 0.5f, (f32)c.y + 0.5f, (f32)c.z + 0.5f };
    return true;
}

bool Settlements::eveningShift(SettlementId home, u64 residentKey) const {
    auto it = built_.find(home);
    if (it == built_.end()) return false;
    const Resident* r = it->second.resident(residentKey);
    return r && r->alive && professions().get(r->job).eveningShift;
}

bool Settlements::workOrder(SettlementId home, u64 residentKey, glm::vec3& spot,
                            bool* atHome) const {
    auto it = built_.find(home);
    if (it == built_.end()) return false;
    const Settlement& s = it->second;
    const f64 dayLen = (f64)world::DayCycle::DAY_LENGTH_SEC;
    const f64 tod = now_ / dayLen - std::floor(now_ / dayLen);
    if (tod < WORK_FROM || tod >= WORK_TO) return false;
    const Resident* r = s.resident(residentKey);
    if (!r || !r->alive || r->workedFor == dayOf(now_) + 1 || !r->carrying.empty()) return false;
    const ProfessionDef& d = professions().get(r->job);
    if (d.outputs.empty()) return false;
    const Site* site = s.siteOf(d.site);
    spot = site ? site->at : r->home;
    if (atHome) *atHome = site == nullptr;
    return true;
}

bool Settlements::pickUp(SettlementId home, u64 residentKey) {
    finishCatchUp(regionOf(home));
    auto it = built_.find(home);
    if (it == built_.end()) return false;
    Settlement& s = it->second;
    Resident* r = nullptr;
    for (Resident& x : s.residents) if (x.key == residentKey) { r = &x; break; }
    const u64 day = dayOf(now_) + 1;   // сутки, которые закроет полночь
    if (!r || !r->alive || r->workedFor == day) return false;
    if (professions().get(r->job).outputs.empty()) return false;
    r->workedFor = day;
    // Сделано посреди суток и несётся в руках: такое поселение из базы
    // и времени уже не вывести.
    s.touched = true;
    DayLog log;
    std::vector<Event> events;
    return workOnce(s, *r, day, log, events, &r->carrying) > 0;
}

bool Settlements::deliver(SettlementId home, u64 residentKey) {
    finishCatchUp(regionOf(home));
    auto it = built_.find(home);
    if (it == built_.end()) return false;
    Settlement& s = it->second;
    for (Resident& r : s.residents) {
        if (r.key != residentKey) continue;
        if (!r.alive || r.carrying.empty()) return false;
        // Выход работы этих суток — «на завтра»: полночь выложит его
        // после еды (SIM-003 (б)). Сорванное у колодца — на склад сразу,
        // как у догона, где сбор идёт до еды.
        if (r.workedFor == dayOf(now_) + 1)
            for (const Stock& c : r.carrying) addStock(r.brought, c.itemId, c.count);
        else
            for (const Stock& c : r.carrying) s.put(c.itemId, c.count);
        r.carrying.clear();
        return true;
    }
    return false;
}

bool Settlements::gatherOrder(SettlementId home, u64 residentKey, glm::vec3& well, u64& day) const {
    auto it = built_.find(home);
    if (it == built_.end() || !gather_) return false;
    const Settlement& s = it->second;
    const f64 dayLen = (f64)world::DayCycle::DAY_LENGTH_SEC;
    const f64 tod = now_ / dayLen - std::floor(now_ / dayLen);
    if (tod < world::DayCycle::DAWN || tod >= WORK_FROM) return false;
    day = dayOf(now_) + 1;   // сутки, которые закроет полночь
    const Resident* me = s.resident(residentKey);
    if (!me || !me->alive || me->job == Profession::Guard || alarmedOn(s.journal, ALARM_DAYS, day))
        return false;
    if (gatherLeft(home) == 0) return false;
    // Кто идёт — по ключу суток: каждый день — свои, а число — запись.
    auto rank = [&](u64 key) {
        return sim::randomKey(s.worldSeed, content::RAND_GATHER, s.id, day, key);
    };
    const u64 mine = rank(residentKey);
    u32 before = 0;
    for (const Resident& r : s.residents)
        if (r.alive && r.job != Profession::Guard && r.key != residentKey) {
            const u64 k = rank(r.key);
            if (k < mine || (k == mine && r.key < residentKey)) ++before;
        }
    if (before >= gatherersOf(s)) return false;
    const glm::ivec3 c = s.site.center;
    well = { (f32)c.x + 0.5f, (f32)c.y + 0.5f, (f32)c.z + 0.5f };
    return true;
}

bool Settlements::gatherTarget(SettlementId home, GatherPlant& out) const {
    auto it = built_.find(home);
    if (it == built_.end() || !gather_) return false;
    const Settlement& s = it->second;
    std::vector<const GatherPlant*> queue;
    gatherQueue(s, *gather_, dayOf(now_) + 1, now_, queue);
    // Первое, которое примет склад, — как у полуночи; сорванное другими
    // сборщиками и ещё несомое место уже заняло (Settlement::heldOf).
    for (const GatherPlant* p : queue) {
        u16 item = 0;
        u32 count = 0;
        if (!gatherYield(p->kind, p->variant, item, count)) continue;
        if (s.heldOf(item) + count > s.capacityOf(item)) continue;
        out = *p;
        return true;
    }
    return false;
}

u32 Settlements::gatherLeft(SettlementId home) const {
    auto it = built_.find(home);
    if (it == built_.end() || !gather_) return 0;
    const Settlement& s = it->second;
    if (!gather_->plantsOf(s)) return 0;
    const u64 day = dayOf(now_) + 1;
    const u32 want = gatherersOf(s) * items::gathering().villagers.plants;
    const u32 seen = s.gatherDay == day ? s.gathered : 0u;
    return want > seen ? want - seen : 0u;
}

bool Settlements::gatherPick(SettlementId home, u64 residentKey, const GatherPlant& p) {
    finishCatchUp(regionOf(home));
    auto it = built_.find(home);
    if (it == built_.end() || !gather_) return false;
    Settlement& s = it->second;
    Resident* r = s.resident(residentKey);
    u16 item = 0;
    u32 count = 0;
    // Сверх нормы суток — нет: житель, ушедший из виду и вернувшийся,
    // выходит снова, а сорванное за сутки — одно на всех.
    if (!r || !r->alive || gatherLeft(home) == 0 || !gatherYield(p.kind, p.variant, item, count))
        return false;
    // Только растение у этого колодца: правка мира — от того, что
    // поставил генератор, и в непостроенном чанке.
    const std::vector<GatherPlant>* plants = gather_->plantsOf(s);
    const auto at = std::lower_bound(plants->begin(), plants->end(), p, gatherPlantBefore);
    if (at == plants->end() || at->cell != p.cell || at->kind != p.kind || at->variant != p.variant ||
        !gather_->ripeAt(p, now_))
        return false;
    // На полный склад не рвут, как и полночь: пока сборщик шёл, место
    // могли занять другие — растение остаётся спелым.
    if (s.heldOf(item) + count > s.capacityOf(item)) return false;
    const u64 day = dayOf(now_) + 1;
    if (!gather_->pick(p, gatherRegrowUntil(s, day, p, now_))) return false;
    addStock(r->carrying, item, count);
    if (s.gatherDay != day) { s.gatherDay = day; s.gathered = 0; }
    ++s.gathered;
    // Сорванное посреди суток и несётся в руках: из базы и времени его
    // уже не вывести.
    s.touched = true;
    return true;
}

std::vector<Stock> Settlements::dropCarried(SettlementId home, u64 residentKey) {
    finishCatchUp(regionOf(home));
    std::vector<Stock> out;
    auto it = built_.find(home);
    if (it == built_.end()) return out;
    // Груз и личный запас (3.2.9) — одной кучей на землю. Переселенец в
    // пути уже не житель, а запись дороги (`leaving`): его запас — тоже
    // на землю, а не в никуда (аудит AA-готовности, SIM-004).
    auto drop = [&](Resident& r) {
        out.swap(r.carrying);
        for (const Stock& s : r.own) addStock(out, s.itemId, s.count);
        r.own.clear();
        if (!out.empty()) it->second.touched = true;
    };
    if (Resident* r = it->second.resident(residentKey)) {
        drop(*r);
        return out;
    }
    for (Migrant& m : it->second.leaving)
        if (m.who.key == residentKey) {
            drop(m.who);
            break;
        }
    return out;
}

bool Settlements::apply(const Event& e) {
    finishCatchUp(regionOf(e.where));
    auto it = built_.find(e.where);
    if (it == built_.end() || e.id == 0) return false;
    Settlement& s = it->second;
    // Одно событие — один раз: второй раз его номер уже в журнале.
    for (const Event& seen : s.journal) if (seen.id == e.id) return false;

    switch (e.type) {
        case EventType::ResidentKilled: {
            Resident* r = nullptr;
            for (Resident& x : s.residents) if (x.key == e.target) { r = &x; break; }
            if (r) {
                if (!r->alive) return false;
                r->alive = false;
                if (feeds(r->job) > 0) s.lastLoss = e.id;
                break;
            }
            // Переселенца убили в пути: до соседа он не дойдёт.
            auto m = std::find_if(s.leaving.begin(), s.leaving.end(),
                                  [&](const Migrant& x) { return x.who.key == e.target; });
            if (m == s.leaving.end()) return false;
            s.leaving.erase(m);
            break;
        }
        // Голод, смерть от голода и опустевшее место — ход жизни
        // поселения (advance), а не то, что приходит извне.
        default:
            return false;
    }
    s.touched = true;
    remember(s, e);
    LOGI("Поселение (%d, %d), сутки %llu: %s", s.sx, s.sz, (unsigned long long)e.day,
         eventName(e.type));
    return true;
}

bool Settlements::markDead(SettlementId home, u64 residentKey, u64 source) {
    finishCatchUp(regionOf(home));
    auto it = built_.find(home);
    if (it == built_.end()) return false;
    Event e;
    e.type   = EventType::ResidentKilled;
    e.day    = dayOf(now_);
    e.where  = home;
    e.source = source;
    e.target = residentKey;
    e.id     = eventId(it->second.worldSeed, home, e.type, e.day, residentKey);
    return apply(e);
}

usize Settlements::forgetExcept(const std::vector<glm::ivec2>& keep) {
    std::set<RegionId> near;
    for (const glm::ivec2 c : keep) near.insert(regionOf(settlementId(c.x, c.y)));

    usize forgotten = 0;
    for (auto r = regions_.begin(); r != regions_.end();) {
        if (near.count(*r)) { ++r; continue; }
        // Начатый догон — стоит на границе суток: его время уже у
        // поселений, и отложенное продолжит с него.
        catching_.erase(*r);
        // Регион живёт вместе, и время у его поселений одно: тронуто
        // одно — откладывается весь, как и в сохранении (saved()).
        const std::vector<SettlementId> ids = members(*r);
        bool touched = false;
        for (SettlementId id : ids) touched = touched || built_.at(id).touched;
        for (SettlementId id : ids) {
            if (touched) pending_[id] = deviationOf(built_.at(id));
            built_.erase(id);
            ++forgotten;
        }
        r = regions_.erase(r);
    }
    return forgotten;
}

void Settlements::clear() {
    catching_.clear();
    built_.clear();
    regions_.clear();
    pending_.clear();
    now_ = 0.0;
    // И память штрафов за удары этих суток: она — о прежнем своде.
    assaultPenalized_.clear();
    assaultDay_ = ~0ull;
}

namespace {
/// Предел на чтение: испорченный файл не должен просить памяти на
/// миллиард жителей.
constexpr u32 MAX_SETTLEMENTS = 100000;
constexpr u32 MAX_DEAD        = 4096;
constexpr u32 MAX_STOCK       = 4096;
constexpr u32 MAX_SITES       = 64;
constexpr u32 MAX_JOURNAL     = (u32)JOURNAL_MAX;
constexpr u32 MAX_WORKED      = 4096;
constexpr u32 MAX_CARAVANS    = 64;
constexpr u32 MAX_MIGRANTS    = 4096;
/// Помогавших деревне — участников, а не жителей: десятка с запасом.
constexpr u32 MAX_HELPERS     = 4096;
} // namespace

std::vector<SettlementId> Settlements::saved() const {
    // Регион живёт вместе, и время у его поселений одно: тронуто одно —
    // сохраняется весь, иначе после загрузки нетронутые начали бы с
    // начала мира, а тронутое — с часа сохранения.
    std::set<RegionId> touched;
    for (const auto& [id, s] : built_) if (s.touched) touched.insert(regionOf(id));
    std::vector<SettlementId> ids;
    ids.reserve(pending_.size() + built_.size());
    for (const auto& [id, d] : pending_) ids.push_back(id);
    for (const auto& [id, s] : built_) if (touched.count(regionOf(id))) ids.push_back(id);
    std::sort(ids.begin(), ids.end());
    return ids;
}

namespace {

/// Список предметов: число и по паре «предмет, штук»; по возрастанию
/// предмета, одинаковые — сложены.
bool readStockList(save::ByteReader& rd, std::vector<Stock>& out) {
    u32 k = 0;
    if (!rd.varU32v(k) || k > MAX_STOCK) return false;
    out.clear();
    for (u32 g = 0; g < k; ++g) {
        Stock st;
        if (!rd.u16v(st.itemId) || !rd.varU32v(st.count)) return false;
        addStock(out, st.itemId, st.count);
    }
    return true;
}

/// Житель целиком — пришлый и переселенец в пути: в базе поселения
/// его нет. Груз и отметка работы у них пусты (сняты при переходе).
void writeResident(save::ByteWriter& w, const Resident& r) {
    w.writeU64(r.key);
    w.writeU16(r.npcType);
    w.writeU8((u8)r.job);
    w.writeF32(r.home.x);
    w.writeF32(r.home.y);
    w.writeF32(r.home.z);
    w.writeU8((u8)((r.alive ? 1u : 0u) | (r.newcomer ? 2u : 0u) | (r.heir ? 4u : 0u)));
    // Дом — у переселенца в пути: вернётся — в прежний.
    w.writeU8(r.house);
    // Личный запас — с собой (3.2.9).
    w.varU32((u32)r.own.size());
    for (const Stock& s : r.own) { w.writeU16(s.itemId); w.varU32(s.count); }
}

bool readResident(save::ByteReader& rd, Resident& r) {
    u8 job = 0, flags = 0;
    if (!rd.u64v(r.key) || !rd.u16v(r.npcType) || !rd.u8v(job) ||
        job >= (u8)Profession::Count || !rd.f32v(r.home.x) || !rd.f32v(r.home.y) ||
        !rd.f32v(r.home.z) || !rd.u8v(flags) || !rd.u8v(r.house))
        return false;
    r.job = (Profession)job;
    r.alive = (flags & 1u) != 0;
    r.newcomer = (flags & 2u) != 0;
    r.heir = (flags & 4u) != 0;
    return readStockList(rd, r.own);
}

} // namespace

void Settlements::write(save::ByteWriter& w) const {
    write(w, saved());
}

void Settlements::write(save::ByteWriter& w, const std::vector<SettlementId>& ids) const {
    // Построенные, в которые вмешались, и прочитанные, до которых ещё
    // не дошли, — одним списком по номеру.
    std::map<SettlementId, Deviation> out;
    for (SettlementId id : ids) {
        if (auto b = built_.find(id); b != built_.end()) {
            out[id] = deviationOf(b->second);
        } else if (auto p = pending_.find(id); p != pending_.end()) {
            out[id] = p->second;
        }
    }

    w.varU32((u32)out.size());
    for (const auto& [id, d] : out) {
        w.writeU64(id);
        w.varU32((u32)d.dead.size());
        for (u64 k : d.dead) w.writeU64(k);
        w.varU32((u32)d.stock.size());
        for (const Stock& s : d.stock) { w.writeU16(s.itemId); w.varU32(s.count); }
        w.varU32((u32)d.sites.size());
        for (u32 a : d.sites) w.varU32(a);
        w.varU32(d.hungerDays);
        w.writeF64(d.simulatedTo);
        // Поселение у события — то, в чьей записи оно лежит.
        w.varU32((u32)d.journal.size());
        for (const Event& e : d.journal) {
            w.writeU64(e.id);
            w.writeU8((u8)e.type);
            w.varU64(e.day);
            w.writeU64(e.source);
            w.writeU64(e.target);
            w.writeU64(e.cause);
        }
        w.writeU64(d.hunger);
        w.writeU64(d.lastLoss);
        w.varU32((u32)d.worked.size());
        for (const auto& [key, day] : d.worked) { w.writeU64(key); w.varU64(day); }
        for (const auto* held : { &d.carried, &d.brought }) {
            w.varU32((u32)held->size());
            for (const auto& [key, goods] : *held) {
                w.writeU64(key);
                w.varU32((u32)goods.size());
                for (const Stock& g : goods) { w.writeU16(g.itemId); w.varU32(g.count); }
            }
        }
        w.varU32((u32)d.owned.size());
        for (const auto& [key, goods] : d.owned) {
            w.writeU64(key);
            w.varU32((u32)goods.size());
            for (const Stock& g : goods) { w.writeU16(g.itemId); w.varU32(g.count); }
        }
        w.varU32((u32)d.outgoing.size());
        for (const Caravan& c : d.outgoing) {
            w.writeU64(c.to);
            w.varU64(c.arrives);
            w.varU32((u32)c.cargo.size());
            for (const Stock& g : c.cargo) { w.writeU16(g.itemId); w.varU32(g.count); }
        }
        // Переселение: кто из базы ушёл, кто пришёл, кто в пути.
        w.varU32((u32)d.departed.size());
        for (u64 k : d.departed) w.writeU64(k);
        w.varU32((u32)d.arrived.size());
        for (const Resident& r : d.arrived) writeResident(w, r);
        w.varU32((u32)d.leaving.size());
        for (const Migrant& m : d.leaving) {
            writeResident(w, m.who);
            w.writeU64(m.to);
            w.varU64(m.arrives);
            w.writeU64(m.why);
        }
        w.varU64(d.freed);
        w.varU64(d.errandDay);
        w.varU64(d.gatherDay);
        w.varU32(d.gathered);
        // Принявшие дело погибшего (SETL-004).
        w.varU32((u32)d.heirs.size());
        for (const auto& [key, job] : d.heirs) { w.writeU64(key); w.writeU8((u8)job); }
        // Кто помогал деревне (INTEG-003).
        w.varU32((u32)d.helpers.size());
        for (u64 h : d.helpers) w.writeU64(h);
    }
}

bool Settlements::read(save::ByteReader& r) {
    catching_.clear();
    built_.clear();
    regions_.clear();
    pending_.clear();
    assaultPenalized_.clear();
    assaultDay_ = ~0ull;
    return readMore(r);
}

bool Settlements::readMore(save::ByteReader& r) {
    u32 n = 0;
    if (!r.varU32v(n) || n > MAX_SETTLEMENTS) return false;
    for (u32 i = 0; i < n; ++i) {
        u64 id = 0;
        u32 dead = 0;
        if (!r.u64v(id) || !r.varU32v(dead) || dead > MAX_DEAD) return false;
        Deviation d;
        d.dead.resize(dead);
        for (u64& k : d.dead) if (!r.u64v(k)) return false;
        std::sort(d.dead.begin(), d.dead.end());
        d.dead.erase(std::unique(d.dead.begin(), d.dead.end()), d.dead.end());
        u32 m = 0;
        if (!r.varU32v(m) || m > MAX_STOCK) return false;
        for (u32 k = 0; k < m; ++k) {
            Stock s;
            if (!r.u16v(s.itemId) || !r.varU32v(s.count)) return false;
            addStock(d.stock, s.itemId, s.count);
        }
        if (!r.varU32v(m) || m > MAX_SITES) return false;
        d.sites.resize(m);
        for (u32& a : d.sites) if (!r.varU32v(a)) return false;
        if (!r.varU32v(d.hungerDays) || !r.f64v(d.simulatedTo)) return false;
        if (!r.varU32v(m) || m > MAX_JOURNAL) return false;
        d.journal.resize(m);
        for (Event& e : d.journal) {
            u8 type = 0;
            if (!r.u64v(e.id) || !r.u8v(type) || type >= (u8)EventType::Count ||
                !r.varU64v(e.day) || !r.u64v(e.source) || !r.u64v(e.target) || !r.u64v(e.cause))
                return false;
            e.type  = (EventType)type;
            e.where = id;
        }
        if (!r.u64v(d.hunger) || !r.u64v(d.lastLoss)) return false;
        if (!r.varU32v(m) || m > MAX_WORKED) return false;
        d.worked.resize(m);
        for (auto& [key, day] : d.worked) if (!r.u64v(key) || !r.varU64v(day)) return false;
        for (auto* held : { &d.carried, &d.brought }) {
            if (!r.varU32v(m) || m > MAX_WORKED) return false;
            held->resize(m);
            for (auto& [key, goods] : *held) {
                u32 k = 0;
                if (!r.u64v(key) || !r.varU32v(k) || k > MAX_STOCK) return false;
                for (u32 g = 0; g < k; ++g) {
                    Stock st;
                    if (!r.u16v(st.itemId) || !r.varU32v(st.count)) return false;
                    addStock(goods, st.itemId, st.count);
                }
            }
        }
        if (!r.varU32v(m) || m > MAX_WORKED) return false;
        d.owned.resize(m);
        for (auto& [key, goods] : d.owned)
            if (!r.u64v(key) || !readStockList(r, goods)) return false;
        if (!r.varU32v(m) || m > MAX_CARAVANS) return false;
        d.outgoing.resize(m);
        for (Caravan& c : d.outgoing) {
            u32 k = 0;
            if (!r.u64v(c.to) || !r.varU64v(c.arrives) || !r.varU32v(k) || k > MAX_STOCK)
                return false;
            for (u32 g = 0; g < k; ++g) {
                Stock st;
                if (!r.u16v(st.itemId) || !r.varU32v(st.count)) return false;
                addStock(c.cargo, st.itemId, st.count);
            }
        }
        if (!r.varU32v(m) || m > MAX_MIGRANTS) return false;
        d.departed.resize(m);
        for (u64& k : d.departed) if (!r.u64v(k)) return false;
        std::sort(d.departed.begin(), d.departed.end());
        d.departed.erase(std::unique(d.departed.begin(), d.departed.end()), d.departed.end());
        if (!r.varU32v(m) || m > MAX_MIGRANTS) return false;
        d.arrived.resize(m);
        for (Resident& a : d.arrived) if (!readResident(r, a)) return false;
        if (!r.varU32v(m) || m > MAX_MIGRANTS) return false;
        d.leaving.resize(m);
        for (Migrant& w : d.leaving)
            if (!readResident(r, w.who) || !r.u64v(w.to) || !r.varU64v(w.arrives) || !r.u64v(w.why))
                return false;
        if (!r.varU64v(d.freed) || !r.varU64v(d.errandDay) || !r.varU64v(d.gatherDay) ||
            !r.varU32v(d.gathered))
            return false;
        if (!r.varU32v(m) || m > MAX_MIGRANTS) return false;
        d.heirs.resize(m);
        for (auto& [key, job] : d.heirs) {
            u8 j = 0;
            if (!r.u64v(key) || !r.u8v(j) || j >= (u8)Profession::Count) return false;
            job = (Profession)j;
        }
        if (!r.varU32v(m) || m > MAX_HELPERS) return false;
        d.helpers.resize(m);
        for (u64& h : d.helpers) if (!r.u64v(h)) return false;
        std::sort(d.helpers.begin(), d.helpers.end());
        d.helpers.erase(std::unique(d.helpers.begin(), d.helpers.end()), d.helpers.end());
        pending_[id] = std::move(d);
    }
    return true;
}

} // namespace settlement
