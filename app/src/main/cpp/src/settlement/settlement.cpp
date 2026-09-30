/**
 * @file settlement.cpp
 * @brief Поселение: состояние деревни как данные — жители, склад, время.
 */
#include "settlement.h"
#include "../content/random_streams.h"
#include "../core/log.h"
#include "../items/item_def.h"
#include "../npc/npc_def.h"
#include "../npc/npc_spawner.h"
#include "../save/save_format.h"
#include "../sim/keyed_random.h"
#include "../world/day_cycle.h"
#include "../world/terrain.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

namespace settlement {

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

const Resident* Settlement::resident(u64 key) const {
    for (const Resident& r : residents) if (r.key == key) return &r;
    return nullptr;
}

u32 Settlement::capacityOf(u16 itemId) const {
    for (const Stock& s : capacity) if (s.itemId == itemId) return s.count;
    return STORE_MIN;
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

/// Профессия жителя по его виду; селянину — по укладу деревни.
///
/// Доли селян — это уклад: хлебная кормит хлебом, лесная живёт лесом и
/// охотой, каменная — рудником. Номер жителя входит в ключ, поэтому
/// деревня одна и та же при каждом вопросе.
Profession professionOf(u16 npcType, world::VillageStyle style, u64 worldSeed,
                        SettlementId id, u32 index)
{
    switch (npcType) {
        case npc::NPC_QUEST_GIVER: return Profession::Elder;
        case npc::NPC_TRADER:      return Profession::Trader;
        case npc::NPC_BLACKSMITH:  return Profession::Smith;
        case npc::NPC_HEALER:      return Profession::Healer;
        case npc::NPC_GUARD:       return Profession::Guard;
        default: break;
    }
    // Доли в процентах: земледелец, лесоруб, рудокоп, охотник.
    static constexpr u8 SHARES[(u32)world::VillageStyle::Count][4] = {
        { 60, 15, 10, 15 },   // хлебная
        { 20, 20, 50, 10 },   // каменная
        { 35, 20, 15, 30 },   // сторожевая
        { 20, 45,  0, 35 },   // лесная
    };
    const u8* sh = SHARES[(u32)style < (u32)world::VillageStyle::Count ? (u32)style : 0u];
    const u32 roll = sim::belowOf(
        sim::randomKey(worldSeed, content::RAND_SETTLER_JOB, id, 0, index), 100);
    static constexpr Profession JOBS[4] = {
        Profession::Farmer, Profession::Woodcutter, Profession::Miner, Profession::Hunter };
    u32 acc = 0;
    for (u32 i = 0; i < 4; ++i) {
        acc += sh[i];
        if (roll < acc) return JOBS[i];
    }
    return Profession::Farmer;
}

void addStock(std::vector<Stock>& stock, u16 itemId, u32 count) {
    if (itemId == 0 || count == 0) return;
    auto it = std::lower_bound(stock.begin(), stock.end(), itemId,
                               [](const Stock& s, u16 id) { return s.itemId < id; });
    if (it != stock.end() && it->itemId == itemId) it->count += count;
    else stock.insert(it, Stock{ itemId, count });
}

/// Места добычи по укладу: поле, лес, рудник, угодья. Запас и прибавка
/// за сутки — в единицах, одна единица — одна принесённая штука.
///
/// Поле отрастает за сутки целиком: оно ограничивает, сколько
/// земледельцев в деле, а не сколько они соберут за всё время. Рудник
/// не восстанавливается вовсе.
std::vector<Site> sitesOf(world::VillageStyle style, u32 h) {
    const bool farm  = style == world::VillageStyle::Farmstead;
    const bool stone = style == world::VillageStyle::Stonemason;
    const bool wood  = style == world::VillageStyle::Woodland;
    Site field { SiteKind::Field,  0, farm ? 120u : 80u, 0 };
    field.regrow = field.max;
    Site forest{ SiteKind::Forest, 0, (300u + h % 300u) * (wood ? 2u : 1u), wood ? 12u : 6u };
    Site mine  { SiteKind::Mine,   0, (200u + (h >> 9) % 400u) * (stone ? 2u : 1u), 0 };
    Site hunt  { SiteKind::Hunt,   0, 40u + (h >> 18) % 40u + (wood ? 40u : 0u), wood ? 6u : 3u };
    std::vector<Site> out = { field, forest, mine, hunt };
    for (Site& s : out) s.amount = s.max;
    return out;
}

/// Сколько человек кормит за сутки работник этой профессии.
u32 feeds(Profession p) {
    u32 n = 0;
    for (const Stock& o : professions().get(p).outputs)
        if (items::items().isFood(o.itemId)) n += o.count;
    return n;
}

} // namespace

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
    const world::VillageStyle style = site.style;

    // Состав и места жителей — правила, по которым деревню заселял
    // спавнер (npc::generateVillageNpcs): теперь они живут здесь, а
    // спавнер берёт их отсюда.
    auto add = [&](u16 type, f32 ox, f32 oz) {
        const i32 px = cx + (i32)ox;
        const i32 pz = cz + (i32)oz;
        const i32 py = terrain.surfaceHeight(px, pz);
        Resident r;
        const u32 index = (u32)out.residents.size();
        r.key     = npc::npcPersistentKey(sx, sz, index);
        r.npcType = type;
        r.job     = professionOf(type, style, worldSeed, out.id, index);
        r.home    = { (f32)px + 0.5f, (f32)py + 0.5f, (f32)pz + 0.5f };
        out.residents.push_back(r);
    };

    // Старейшина у колодца — есть везде: без него некому выдавать
    // задания, а сюжет идёт через него.
    add(npc::NPC_QUEST_GIVER, 2.f, 2.f);

    // Торговцы. В ремесленной их больше: там есть чем торговать.
    add(npc::NPC_TRADER, -3.f, 2.f);
    if (style == world::VillageStyle::Stonemason || ((h >> 20) & 1))
        add(npc::NPC_TRADER, 3.f, -3.f);

    // Кузнец. В ремесленной — двое: она тем и живёт. В лесной его нет
    // вовсе — до кузни оттуда ходят к соседям.
    if (style != world::VillageStyle::Woodland)
        add(npc::NPC_BLACKSMITH, -5.f, -3.f);
    if (style == world::VillageStyle::Stonemason)
        add(npc::NPC_BLACKSMITH, 6.f, -5.f);

    // Лекарь. В сторожевой он нужнее прочего, в лесной его нет.
    if (style != world::VillageStyle::Woodland)
        add(npc::NPC_HEALER, 5.f, 5.f);

    // Стража. В сторожевой её вдвое: деревню держат как заставу.
    i32 guards = 3 + (i32)((h >> 22) & 0x3);
    if (style == world::VillageStyle::Garrison) guards *= 2;
    else if (style == world::VillageStyle::Woodland) guards = 1 + (guards / 2);
    for (i32 i = 0; i < guards; ++i) {
        const f32 ang = (f32)i / (f32)guards * 6.28318f;
        const f32 r = 12.f + (f32)((h >> (i * 2)) & 0x7);
        add(npc::NPC_GUARD, std::cos(ang) * r, std::sin(ang) * r);
    }

    // Селяне. В хлебной их больше всех: она тем и живёт.
    i32 villagers = 3 + (i32)((h >> 26) & 0x3);
    if (style == world::VillageStyle::Farmstead) villagers += 3;
    for (i32 i = 0; i < villagers; ++i) {
        const f32 ang = (f32)((h >> (i + 4)) & 0xFF) / 255.f * 6.28318f;
        // До девяти жителей: сдвиг 8 + 3·8 = 32 для 32-битного h — UB.
        // «& 31» даёт то же, что процессор делал и так.
        const f32 r = 6.f + (f32)((h >> ((i * 3 + 8) & 31)) & 0xF);
        add(npc::NPC_VILLAGER, std::cos(ang) * r, std::sin(ang) * r);
    }

    // Деревня себя кормит. Доли укладов — про то, чем она живёт, но
    // при трёх селянах на двадцать ртов доля ничего не гарантирует:
    // земледельцев не хватает — ими становятся селяне с конца списка.
    // Кормить нужно и рты, и мастерские, которые перерабатывают еду
    // (лекарь варит настой из яблок).
    if (const u32 perFarmer = feeds(Profession::Farmer); perFarmer > 0) {
        u32 demand = (u32)out.residents.size();
        for (const Resident& r : out.residents)
            for (const Stock& in : professions().get(r.job).inputs)
                if (items::items().isFood(in.itemId)) demand += in.count;
        const u32 need = (demand + perFarmer - 1) / perFarmer;
        u32 farmers = out.count(Profession::Farmer);
        for (auto it = out.residents.rbegin(); it != out.residents.rend() && farmers < need; ++it) {
            if (it->npcType != npc::NPC_VILLAGER || it->job == Profession::Farmer) continue;
            it->job = Profession::Farmer;
            ++farmers;
        }
    }

    // Склад — по нормам профессий (content/professions.toml).
    for (const Resident& r : out.residents)
        for (const Stock& s : professions().get(r.job).reserve)
            addStock(out.stock, s.itemId, s.count);
    // Ёмкость — втрое против начального запаса: есть куда работать.
    for (const Stock& s : out.stock)
        out.capacity.push_back(Stock{ s.itemId, std::max(STORE_MIN, s.count * 3u) });

    out.worldSeed = worldSeed;
    out.sites = sitesOf(style, h);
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

const Flow* Report::flow(u16 itemId) const {
    for (const Flow& f : items) if (f.itemId == itemId) return &f;
    return nullptr;
}

namespace {

/// Сколько прошлых суток помнит поиск цикла.
constexpr usize CYCLE_WINDOW = 16;

/// Итог одних суток.
struct DayLog {
    std::vector<Flow> items;
    u64 extracted[(u32)SiteKind::Count] = {};
    u64 regrown[(u32)SiteKind::Count]   = {};
};

void addFlow(std::vector<Flow>& flows, u16 itemId, u64 produced, u64 consumed) {
    auto it = std::lower_bound(flows.begin(), flows.end(), itemId,
                               [](const Flow& f, u16 id) { return f.itemId < id; });
    if (it == flows.end() || it->itemId != itemId) it = flows.insert(it, Flow{ itemId, 0, 0 });
    it->produced += produced;
    it->consumed += consumed;
}

void merge(Report& r, const DayLog& d, u64 times) {
    for (const Flow& f : d.items) addFlow(r.items, f.itemId, f.produced * times, f.consumed * times);
    for (u32 k = 0; k < (u32)SiteKind::Count; ++k) {
        r.extracted[k] += d.extracted[k] * times;
        r.regrown[k]   += d.regrown[k] * times;
    }
}

/// Взять со склада; строк с нулём не оставлять.
void takeStock(std::vector<Stock>& stock, u16 itemId, u32 count) {
    for (auto it = stock.begin(); it != stock.end(); ++it) {
        if (it->itemId != itemId) continue;
        it->count -= std::min(it->count, count);
        if (it->count == 0) stock.erase(it);
        return;
    }
}

/// Всё, от чего зависят следующие сутки. Два равных состояния дальше
/// живут одинаково: в сутках нет ничего, кроме состояния и номера дня,
/// а номер дня решает только, кто умрёт от голода, — смерть же меняет
/// число живых, и такие сутки с прошлыми не совпадут.
struct State {
    std::vector<Stock> stock;
    std::vector<u32>   sites;
    u32 hungerDays = 0;
    u32 alive = 0;

    bool operator==(const State& o) const {
        if (hungerDays != o.hungerDays || alive != o.alive || sites != o.sites ||
            stock.size() != o.stock.size()) return false;
        for (usize i = 0; i < stock.size(); ++i)
            if (stock[i].itemId != o.stock[i].itemId || stock[i].count != o.stock[i].count)
                return false;
        return true;
    }
};

State stateOf(const Settlement& s) {
    State st;
    st.stock = s.stock;
    for (const Site& site : s.sites) st.sites.push_back(site.amount);
    st.hungerDays = s.hungerDays;
    st.alive = s.alive();
    return st;
}

/// Одни сутки поселения: еда, работа, отрастание мест.
void liveDay(Settlement& s, u64 day, DayLog& log, std::vector<Crossing>& crossings) {
    // ---- Еда: штука в сутки на живого, того, чего больше ----
    const u32 mouths = s.alive();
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
        if (s.hungerDays == 0) crossings.push_back({ day, Threshold::HungerBegan, 0 });
        ++s.hungerDays;
        if (s.hungerDays % STARVE_DAYS == 0) {
            // Кто — по ключу поселения и дня: тот же мир — та же смерть.
            u32 pick = sim::belowOf(
                sim::randomKey(s.worldSeed, content::RAND_STARVATION, s.id, day), mouths);
            for (Resident& r : s.residents) {
                if (!r.alive || pick-- != 0) continue;
                r.alive = false;
                crossings.push_back({ day, Threshold::Starved, r.key });
                break;
            }
        }
    } else if (s.hungerDays > 0) {
        s.hungerDays = 0;
        crossings.push_back({ day, Threshold::HungerEnded, 0 });
    }

    // ---- Работа: по порядку жителей ----
    for (const Resident& r : s.residents) {
        if (!r.alive) continue;
        const ProfessionDef& d = professions().get(r.job);
        if (d.outputs.empty()) continue;

        bool room = false;
        for (const Stock& o : d.outputs) room = room || s.stockOf(o.itemId) < s.capacityOf(o.itemId);
        if (!room) continue;
        bool supplied = true;
        for (const Stock& in : d.inputs) supplied = supplied && s.stockOf(in.itemId) >= in.count;
        if (!supplied) continue;

        Site* site = s.siteOf(d.site);
        if (d.site != SiteKind::None && !site) continue;
        u32 avail = site ? site->amount : ~0u;
        u32 used = 0;
        for (const Stock& o : d.outputs) {
            const u32 have = s.stockOf(o.itemId);
            const u32 cap  = s.capacityOf(o.itemId);
            const u32 n = std::min({ o.count, have < cap ? cap - have : 0u, avail - used });
            if (n == 0) continue;
            addStock(s.stock, o.itemId, n);
            addFlow(log.items, o.itemId, n, 0);
            used += n;
        }
        if (used == 0) continue;
        for (const Stock& in : d.inputs) {
            takeStock(s.stock, in.itemId, in.count);
            addFlow(log.items, in.itemId, 0, in.count);
        }
        if (site) {
            site->amount -= used;
            log.extracted[(u32)site->kind] += used;
            // Выбранный за день лес — будни, а не новость: новость —
            // то, что уже не вернётся.
            if (site->amount == 0 && site->regrow == 0)
                crossings.push_back({ day, Threshold::SiteExhausted, (u64)site->kind });
        }
    }

    // ---- Места отрастают ----
    for (Site& site : s.sites) {
        const u32 add = std::min(site.regrow, site.max - std::min(site.amount, site.max));
        site.amount += add;
        log.regrown[(u32)site.kind] += add;
    }
}

} // namespace

Report advance(Settlement& s, f64 now) {
    Report rep;
    const u64 from = dayOf(s.simulatedTo);
    const u64 to   = dayOf(now);
    // Время идёт только вперёд: загруженное поселение, посчитанное
    // дальше, чем сейчас мир, назад не откатывается.
    if (now > s.simulatedTo) s.simulatedTo = now;
    if (to <= from) return rep;
    rep.days = to - from;

    // Прошлые сутки: состояние после них и их итог. Первая запись —
    // состояние до первых суток.
    struct Past { State state; DayLog log; };
    std::vector<Past> past;
    past.push_back({ stateOf(s), {} });

    u64 day = from;
    while (day < to) {
        if (rep.livedDays >= MAX_LIVED_DAYS) { rep.truncated = true; break; }
        ++day;
        Past today;
        liveDay(s, day, today.log, rep.crossings);
        ++rep.livedDays;
        merge(rep, today.log, 1);
        today.state = stateOf(s);

        // Состояние уже было — дальше поселение повторяет цикл из
        // суток между тем разом и этим. Целые повторы — умножением.
        for (usize j = past.size(); j-- > 0;) {
            if (!(past[j].state == today.state)) continue;
            const u64 period = past.size() - j;
            const u64 cycles = (to - day) / period;
            if (cycles > 0) {
                for (usize k = j + 1; k < past.size(); ++k) merge(rep, past[k].log, cycles);
                merge(rep, today.log, cycles);
                day += cycles * period;
            }
            break;
        }
        past.push_back(std::move(today));
        if (past.size() > CYCLE_WINDOW + 1) past.erase(past.begin());
    }
    if (rep.truncated)
        LOGW("Поселение (%d, %d): цикла нет за %llu суток, остальные %llu не посчитаны",
             s.sx, s.sz, (unsigned long long)MAX_LIVED_DAYS,
             (unsigned long long)(to - day));
    return rep;
}

// ============================================================
// Settlements
// ============================================================

namespace {

/// Сохранённое — поверх базы.
void apply(Settlement& s, const Deviation& d) {
    for (Resident& r : s.residents)
        if (std::binary_search(d.dead.begin(), d.dead.end(), r.key)) r.alive = false;
    s.stock = d.stock;
    for (usize i = 0; i < s.sites.size() && i < d.sites.size(); ++i)
        s.sites[i].amount = std::min(d.sites[i], s.sites[i].max);
    s.hungerDays = d.hungerDays;
    s.simulatedTo = std::max(s.simulatedTo, d.simulatedTo);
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
    return d;
}

} // namespace

Settlement* Settlements::at(const world::TerrainGenerator& terrain, i32 sx, i32 sz,
                            u64 worldSeed)
{
    const SettlementId id = settlementId(sx, sz);
    auto it = built_.find(id);
    if (it == built_.end()) {
        Settlement s;
        if (!baseline(terrain, sx, sz, worldSeed, s)) return nullptr;
        if (auto p = pending_.find(id); p != pending_.end()) {
            apply(s, p->second);
            pending_.erase(p);
        }
        it = built_.emplace(id, std::move(s)).first;
    }

    Settlement& s = it->second;
    const Report rep = advance(s, now_);
    for (const Crossing& c : rep.crossings)
        if (c.what == Threshold::Starved)
            LOGI("Поселение (%d, %d), сутки %llu: житель умер от голода",
                 sx, sz, (unsigned long long)c.day);
    return &s;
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

bool Settlements::markDead(SettlementId home, u64 residentKey) {
    auto it = built_.find(home);
    if (it == built_.end()) return false;
    for (Resident& r : it->second.residents) {
        if (r.key != residentKey) continue;
        if (!r.alive) return false;
        r.alive = false;
        it->second.touched = true;
        return true;
    }
    return false;
}

usize Settlements::deviationCount() const {
    usize n = pending_.size();
    for (const auto& [id, s] : built_) n += s.touched ? 1u : 0u;
    return n;
}

void Settlements::clear() {
    built_.clear();
    pending_.clear();
    now_ = 0.0;
}

namespace {
/// Предел на чтение: испорченный файл не должен просить памяти на
/// миллиард жителей.
constexpr u32 MAX_SETTLEMENTS = 100000;
constexpr u32 MAX_DEAD        = 4096;
constexpr u32 MAX_STOCK       = 4096;
constexpr u32 MAX_SITES       = 64;
} // namespace

void Settlements::write(save::ByteWriter& w) const {
    // Построенные, в которые вмешались, и прочитанные, до которых ещё
    // не дошли, — одним списком по номеру.
    std::map<SettlementId, Deviation> out = pending_;
    for (const auto& [id, s] : built_)
        if (s.touched) out[id] = deviationOf(s);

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
    }
}

bool Settlements::read(save::ByteReader& r) {
    built_.clear();
    pending_.clear();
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
        pending_[id] = std::move(d);
    }
    return true;
}

} // namespace settlement
