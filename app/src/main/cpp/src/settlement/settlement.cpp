/**
 * @file settlement.cpp
 * @brief Поселение: состояние деревни как данные — жители, склад, время.
 */
#include "settlement.h"
#include "../content/random_streams.h"
#include "../npc/npc_def.h"
#include "../npc/npc_spawner.h"
#include "../save/save_format.h"
#include "../sim/keyed_random.h"
#include "../world/terrain.h"
#include <algorithm>
#include <cmath>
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

    // Склад — по нормам профессий (content/professions.toml).
    for (const Resident& r : out.residents)
        for (const Stock& s : professions().get(r.job).reserve)
            addStock(out.stock, s.itemId, s.count);
    return true;
}

// ============================================================
// Settlements
// ============================================================

Settlement* Settlements::at(const world::TerrainGenerator& terrain, i32 sx, i32 sz,
                            u64 worldSeed)
{
    const SettlementId id = settlementId(sx, sz);
    if (auto it = built_.find(id); it != built_.end()) return &it->second;

    Settlement s;
    if (!baseline(terrain, sx, sz, worldSeed, s)) return nullptr;

    // Отклонение — поверх базы.
    if (auto dv = deviations_.find(id); dv != deviations_.end()) {
        const Deviation& d = dv->second;
        for (Resident& r : s.residents)
            if (std::binary_search(d.dead.begin(), d.dead.end(), r.key)) r.alive = false;
        if (d.stockChanged) s.stock = d.stock;
        if (d.simulatedTo > s.simulatedTo) s.simulatedTo = d.simulatedTo;
    }
    return &built_.emplace(id, std::move(s)).first->second;
}

bool Settlements::isDead(u64 residentKey) const {
    for (const auto& [id, d] : deviations_)
        if (std::binary_search(d.dead.begin(), d.dead.end(), residentKey)) return true;
    return false;
}

bool Settlements::markDead(SettlementId home, u64 residentKey) {
    auto it = built_.find(home);
    if (it == built_.end()) return false;
    for (Resident& r : it->second.residents) {
        if (r.key != residentKey) continue;
        if (!r.alive) return false;
        r.alive = false;
        std::vector<u64>& dead = deviations_[home].dead;
        dead.insert(std::lower_bound(dead.begin(), dead.end(), residentKey), residentKey);
        return true;
    }
    return false;
}

usize Settlements::deviationCount() const {
    usize n = 0;
    for (const auto& [id, d] : deviations_) n += d.empty() ? 0u : 1u;
    return n;
}

void Settlements::clear() {
    built_.clear();
    deviations_.clear();
}

namespace {
/// Предел на чтение: испорченный файл не должен просить памяти на
/// миллиард жителей.
constexpr u32 MAX_SETTLEMENTS = 100000;
constexpr u32 MAX_DEAD        = 4096;
constexpr u32 MAX_STOCK       = 4096;
} // namespace

void Settlements::write(save::ByteWriter& w) const {
    w.varU32((u32)deviationCount());
    for (const auto& [id, d] : deviations_) {
        if (d.empty()) continue;
        w.writeU64(id);
        w.varU32((u32)d.dead.size());
        for (u64 k : d.dead) w.writeU64(k);
        w.writeU8(d.stockChanged ? 1u : 0u);
        if (d.stockChanged) {
            w.varU32((u32)d.stock.size());
            for (const Stock& s : d.stock) { w.writeU16(s.itemId); w.varU32(s.count); }
        }
        w.writeF64(d.simulatedTo);
    }
}

bool Settlements::read(save::ByteReader& r) {
    built_.clear();
    deviations_.clear();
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
        u8 stockChanged = 0;
        if (!r.u8v(stockChanged)) return false;
        d.stockChanged = stockChanged != 0;
        if (d.stockChanged) {
            u32 m = 0;
            if (!r.varU32v(m) || m > MAX_STOCK) return false;
            for (u32 k = 0; k < m; ++k) {
                Stock s;
                if (!r.u16v(s.itemId) || !r.varU32v(s.count)) return false;
                addStock(d.stock, s.itemId, s.count);
            }
        }
        if (!r.f64v(d.simulatedTo)) return false;
        deviations_[id] = std::move(d);
    }
    return true;
}

} // namespace settlement
