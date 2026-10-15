/**
 * @file boss_profile.cpp
 * @brief Мобы: профиль встречи с боссом (content/bosses.toml).
 */
#include "boss_profile.h"
#include "mob_ai.h"
#include "mob_def.h"
#include "../content/identity.h"
#include "../content/random_streams.h"
#include "../core/log.h"
#include "../data/toml.h"
#include "../sim/keyed_random.h"
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace mobs {

namespace {

std::vector<BossProfile>& mutableProfiles() {
    static std::vector<BossProfile> v;
    return v;
}

BossWrath& mutableWrath() {
    static BossWrath w;
    return w;
}

f32& mutableMusicRadius() {
    static f32 r = 28.f;
    return r;
}

constexpr const char* START_KEYS[(u32)BossStart::Count] = { "wait", "sleep", "prowl" };

} // namespace

const std::vector<BossProfile>& bossProfiles() { return mutableProfiles(); }
const BossWrath& bossWrath() { return mutableWrath(); }
f32 bossMusicRadius() { return mutableMusicRadius(); }

const char* bossStartName(BossStart s) {
    return (u32)s < (u32)BossStart::Count ? START_KEYS[(u32)s] : "?";
}

bool loadBossProfiles(const platform::Assets& assets, data::Errors& err) {
    const usize before = err.count();
    data::Document doc;
    if (!doc.load(assets, "content/bosses.toml", err)) return false;
    data::Table root = doc.root();

    std::vector<BossProfile> list;
    for (data::Table& t : root.tables("profile", err)) {
        BossProfile p;
        p.key = t.string("key", err);
        for (const BossProfile& o : list)
            if (o.key == p.key) t.fail(err, "key", "«" + p.key + "» уже есть");
        p.start = (BossStart)t.choice("start", { START_KEYS[0], START_KEYS[1], START_KEYS[2] },
                                      (u32)BossStart::Wait, err);
        p.wakeRange = t.number("wake_range", p.wakeRange, err);
        if (p.start == BossStart::Sleep && (p.wakeRange < 3.f || p.wakeRange > 14.f))
            t.fail(err, "wake_range", "от 3 до 14 блоков");
        const i64 h = t.integer("helpers", 0, err);
        if (h < 0 || h > 3) t.fail(err, "helpers", "от 0 до 3");
        p.helpers = (u8)std::clamp<i64>(h, 0, 3);
        const std::string helper = t.string("helper", "skeleton", err);
        p.helperMob = mobByKey(helper);
        if (p.helperMob == MOB_NONE) t.fail(err, "helper", "«" + helper + "» — такой твари нет");
        else if (mobRegistry().get(p.helperMob).isBoss) t.fail(err, "helper", "помощник — не босс");
        p.chargeRest = t.number("charge_rest", 1.f, err);
        if (p.chargeRest < 0.4f || p.chargeRest > 2.f) t.fail(err, "charge_rest", "от 0.4 до 2");
        const i64 sb = t.integer("series_bonus", 0, err);
        if (sb < 0 || sb > 2) t.fail(err, "series_bonus", "от 0 до 2");
        p.seriesBonus = (u8)std::clamp<i64>(sb, 0, 2);
        const i64 w = t.integer("weight", 1, err);
        if (w < 1) t.fail(err, "weight", "хотя бы единица");
        p.weight = (u32)std::max<i64>(1, w);
        t.finish(err);
        list.push_back(std::move(p));
    }
    if (list.empty()) root.fail(err, "profile", "нужен хотя бы один профиль");

    BossWrath wr;
    data::Table w = root.table("wrath", err);
    if (w.valid()) {
        wr.chargeRest = w.number("charge_rest", err);
        if (wr.chargeRest < 0.4f || wr.chargeRest > 1.f) w.fail(err, "charge_rest", "от 0.4 до 1: злее — не ленивее");
        const i64 h = w.integer("helpers", err);
        if (h < 0 || h > 2) w.fail(err, "helpers", "от 0 до 2");
        wr.helpers = (u8)std::clamp<i64>(h, 0, 2);
        const i64 sb = w.integer("series_bonus", err);
        if (sb < 0 || sb > 2) w.fail(err, "series_bonus", "от 0 до 2");
        wr.seriesBonus = (u8)std::clamp<i64>(sb, 0, 2);
        w.finish(err);
    }
    f32 musicRadius = mutableMusicRadius();
    data::Table mu = root.table("music", err);
    if (mu.valid()) {
        musicRadius = mu.number("radius", err);
        if (musicRadius < 8.f || musicRadius > 64.f) mu.fail(err, "radius", "от 8 до 64 блоков");
        mu.finish(err);
    }
    root.finish(err);

    const bool ok = err.count() == before;
    if (ok) {
        mutableProfiles() = std::move(list);
        mutableWrath() = wr;
        mutableMusicRadius() = musicRadius;
    }
    LOGI("BossProfiles: из %s — профилей %zu%s", doc.name().c_str(), bossProfiles().size(),
         ok ? "" : ", с ошибками — прежние");
    return ok;
}

i32 pickBossProfile(u64 encounterIdentity) {
    const std::vector<BossProfile>& v = bossProfiles();
    if (v.empty()) return -1;
    u32 total = 0;
    for (const BossProfile& p : v) total += p.weight;
    u32 roll = sim::belowOf(content::aspectOf(encounterIdentity, content::RAND_ID_ENCOUNTER), total);
    for (usize i = 0; i < v.size(); ++i) {
        if (roll < v[i].weight) return (i32)i;
        roll -= v[i].weight;
    }
    return (i32)v.size() - 1;
}

void applyBossProfile(BossFight& bf, u64 encounterIdentity, u8 wrath) {
    const i32 at = pickBossProfile(encounterIdentity);
    bf.profile = at;
    bf.wrath = wrath;
    if (at < 0) return;
    const BossProfile& p = bossProfiles()[(usize)at];
    bf.asleep = p.start == BossStart::Sleep;
    bf.prowl = p.start == BossStart::Prowl;
    bf.wakeRange = p.wakeRange;
    bf.helpers = p.helpers;
    bf.helperMob = p.helperMob;
    bf.chargeRestMult = p.chargeRest;
    bf.seriesBonus = p.seriesBonus;
    if (wrath > 0) {
        const BossWrath& w = bossWrath();
        bf.chargeRestMult *= w.chargeRest;
        bf.helpers = (u8)std::min<u32>(3u, (u32)bf.helpers + w.helpers);
        bf.seriesBonus = (u8)std::min<u32>(2u, (u32)bf.seriesBonus + w.seriesBonus);
    }
}

} // namespace mobs
