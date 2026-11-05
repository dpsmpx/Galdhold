/**
 * @file mob_def.cpp
 * @brief Мобы: реестр видов, описания — из content/mobs.toml.
 */
#include "mob_def.h"
#include "../config/localization.h"
#include "../combat/weapon.h"
#include "../data/toml.h"
#include "../core/log.h"
#include "../content/random_streams.h"
#include "../content/identity.h"
#include "../sim/keyed_random.h"
#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mobs {

namespace {

/// Ключи видов в файле контента. Порядок — как в MobId; проверка ниже
/// следит, чтобы ни один вид не остался без ключа.
constexpr const char* KEYS[MOB_COUNT] = {
    "",              // MOB_NONE
    "sheep",
    "cow",
    "chicken",
    "wolf",
    "skeleton",
    "goblin",
    "slime",
    "witch",
    "boar",
    "bandit",
    "boss_warden",
    "boss_hollow",
};
static_assert(sizeof(KEYS) / sizeof(KEYS[0]) == MOB_COUNT, "у каждого вида — свой ключ");

/// Архетип: поля таблицы → Archetype. Пределы — чтобы опечатка в
/// файле не сделала из волка неуязвимую черепаху: поправка, а не
/// второй вид.
Archetype readArchetype(data::Table& t, data::Errors& err) {
    Archetype a{};
    a.aggroMult    = t.number("aggro_mult", a.aggroMult, err);
    a.fleeBelow    = t.number("flee_below", a.fleeBelow, err);
    a.keepDistance = t.number("keep_distance", a.keepDistance, err);
    a.holdTime     = t.number("hold_time", a.holdTime, err);
    a.burstMult    = t.number("burst_mult", a.burstMult, err);
    a.ambush       = t.boolean("ambush", a.ambush, err);
    a.leash        = t.number("leash", a.leash, err);
    a.shyRange     = t.number("shy_range", a.shyRange, err);
    a.approachTo   = t.number("approach_to", a.approachTo, err);
    if (a.aggroMult < 0.3f || a.aggroMult > 2.f)   t.fail(err, "aggro_mult", "от 0.3 до 2");
    if (a.fleeBelow < 0.f || a.fleeBelow > 0.8f)   t.fail(err, "flee_below", "от 0 до 0.8");
    if (a.keepDistance < 0.f || a.keepDistance > 8.f) t.fail(err, "keep_distance", "от 0 до 8");
    if (a.holdTime < 0.f || a.holdTime > 5.f)      t.fail(err, "hold_time", "от 0 до 5 секунд");
    if (a.burstMult < 1.f || a.burstMult > 1.6f)   t.fail(err, "burst_mult", "от 1 до 1.6");
    if (a.leash < 0.f || (a.leash > 0.f && a.leash < 6.f)) t.fail(err, "leash", "0 или от 6 блоков");
    if (a.shyRange < 0.f || a.shyRange > 16.f)     t.fail(err, "shy_range", "от 0 до 16");
    if (a.approachTo < 0.f || a.approachTo > 8.f)  t.fail(err, "approach_to", "от 0 до 8");
    t.finish(err);
    return a;
}

/// Число роли: у своей роли — в пределах [lo, hi]; у чужой — ошибка:
/// число, которое ни на что не влияет, вводило бы в заблуждение того,
/// кто правит файл.
f32 roleNumber(data::Table& t, const char* key, CombatRole own, CombatRole role, f32 def,
               f32 lo, f32 hi, const char* range, data::Errors& err) {
    if (!t.has(key)) return def;
    const f32 v = t.number(key, def, err);
    if (role != own) {
        t.fail(err, key, std::string("поле роли ") + COMBAT_ROLE_KEYS[(u32)own] +
                         ", а у вида роль " + COMBAT_ROLE_KEYS[(u32)role]);
        return def;
    }
    if (v < lo || v > hi) {
        t.fail(err, key, range);
        return def;
    }
    return v;
}

/// Стиль боя вида: `style` и поля его роли. Без поля — Plain, прежнее
/// поведение.
CombatStyle readStyle(data::Table& t, data::Errors& err) {
    static_assert((u32)CombatRole::Count == 8, "ключи ролей — ниже, по порядку CombatRole");
    CombatStyle s{};
    s.role = (CombatRole)t.choice(
        "style",
        { COMBAT_ROLE_KEYS[0], COMBAT_ROLE_KEYS[1], COMBAT_ROLE_KEYS[2], COMBAT_ROLE_KEYS[3],
          COMBAT_ROLE_KEYS[4], COMBAT_ROLE_KEYS[5], COMBAT_ROLE_KEYS[6], COMBAT_ROLE_KEYS[7] },
        (u32)s.role, err);
    const CombatRole r = s.role;
    using R = CombatRole;
    s.retreat     = roleNumber(t, "retreat", R::Skirmisher, r, s.retreat, 1.5f, 6.f,
                               "от 1.5 до 6 блоков", err);
    s.retreatTime = roleNumber(t, "retreat_time", R::Skirmisher, r, s.retreatTime, 0.2f, 3.f,
                               "от 0.2 до 3 секунд", err);
    s.chargeMin   = roleNumber(t, "charge_min", R::Charger, r, s.chargeMin, 2.f, 8.f,
                               "от 2 до 8 блоков", err);
    s.chargeMax   = roleNumber(t, "charge_max", R::Charger, r, s.chargeMax, 4.f, 16.f,
                               "от 4 до 16 блоков", err);
    if (r == R::Charger && s.chargeMax < s.chargeMin + 1.f) {
        t.fail(err, "charge_max", "не меньше charge_min + 1");
        s.chargeMax = s.chargeMin + 1.f;
    }
    s.chargePrep  = roleNumber(t, "charge_prep", R::Charger, r, s.chargePrep, 0.3f, 2.f,
                               "от 0.3 до 2 секунд", err);
    s.chargeSpeed = roleNumber(t, "charge_speed", R::Charger, r, s.chargeSpeed, 6.f, 16.f,
                               "от 6 до 16 блоков в секунду", err);
    s.chargeTime  = roleNumber(t, "charge_time", R::Charger, r, s.chargeTime, 0.4f, 3.f,
                               "от 0.4 до 3 секунд", err);
    s.chargeTurn  = roleNumber(t, "charge_turn", R::Charger, r, s.chargeTurn, 0.2f, 2.f,
                               "от 0.2 до 2 секунд", err);
    s.chargeStun  = roleNumber(t, "charge_stun", R::Charger, r, s.chargeStun, 0.5f, 4.f,
                               "от 0.5 до 4 секунд", err);
    s.chargeOvershoot = roleNumber(t, "charge_overshoot", R::Charger, r, s.chargeOvershoot, 1.f, 8.f,
                                   "от 1 до 8 блоков", err);
    s.guardStamina = roleNumber(t, "guard_stamina", R::Fencer, r, s.guardStamina, 20.f, 200.f,
                                "от 20 до 200", err);
    s.guardRegen   = roleNumber(t, "guard_regen", R::Fencer, r, s.guardRegen, 0.f, 40.f,
                                "от 0 до 40 в секунду", err);
    s.guardOpen    = roleNumber(t, "guard_open", R::Fencer, r, s.guardOpen, 0.2f, 2.f,
                                "от 0.2 до 2 секунд", err);
    s.guardRange   = roleNumber(t, "guard_range", R::Fencer, r, s.guardRange, 2.f, 12.f,
                                "от 2 до 12 блоков", err);
    s.keepMin      = roleNumber(t, "keep_min", R::Archer, r, s.keepMin, 3.f, 10.f,
                                "от 3 до 10 блоков", err);
    s.keepMax      = roleNumber(t, "keep_max", R::Archer, r, s.keepMax, 6.f, 20.f,
                                "от 6 до 20 блоков", err);
    if (r == R::Archer && s.keepMax < s.keepMin + 2.f) {
        t.fail(err, "keep_max", "не меньше keep_min + 2");
        s.keepMax = s.keepMin + 2.f;
    }
    s.shotSpeed    = roleNumber(t, "shot_speed", R::Archer, r, s.shotSpeed, 10.f, 40.f,
                                "от 10 до 40 блоков в секунду", err);
    s.shotCooldown = roleNumber(t, "shot_cooldown", R::Archer, r, s.shotCooldown, 0.5f, 5.f,
                                "от 0.5 до 5 секунд", err);
    s.watchAngle   = roleNumber(t, "watch_angle", R::Stalker, r, s.watchAngle, 20.f, 80.f,
                                "от 20 до 80 градусов", err);
    s.circle       = roleNumber(t, "circle", R::Stalker, r, s.circle, 3.f, 8.f,
                                "от 3 до 8 блоков", err);
    s.circleSpeed  = roleNumber(t, "circle_speed", R::Stalker, r, s.circleSpeed, 0.3f, 1.f,
                                "от 0.3 до 1", err);
    s.slow         = roleNumber(t, "slow", R::Sticky, r, s.slow, 0.1f, 0.9f,
                                "от 0.1 до 0.9", err);
    s.slowTime     = roleNumber(t, "slow_time", R::Sticky, r, s.slowTime, 0.5f, 6.f,
                                "от 0.5 до 6 секунд", err);
    s.healPrep     = roleNumber(t, "heal_prep", R::Poisoner, r, s.healPrep, 0.3f, 3.f,
                                "от 0.3 до 3 секунд", err);
    s.healRetry    = roleNumber(t, "heal_retry", R::Poisoner, r, s.healRetry, 0.1f, 1.f,
                                "от 0.1 до 1", err);
    return s;
}

/// Один вид: поля таблицы → MobDef. Умолчания — у самого MobDef.
MobDef readMob(data::Table& t, std::string& name, data::Errors& err) {
    MobDef d{};
    name          = t.string("name", err);
    d.category    = (MobCategory)t.choice("category", { "passive", "hostile" }, 0, err);
    if (!t.has("category")) t.fail(err, "category", "обязательное поле не задано");

    d.maxHealth    = t.number("max_health", err);
    d.walkSpeed    = t.number("walk_speed", err);
    d.chaseSpeed   = t.number("chase_speed", err);
    d.attackDamage = t.number("attack_damage", d.attackDamage, err);
    d.attackRange  = t.number("attack_range", d.attackRange, err);
    d.aggroRange   = t.number("aggro_range", d.aggroRange, err);
    d.windupTime   = t.number("windup", d.windupTime, err);
    d.attackShape  = (anim::AttackShape)t.choice(
        "attack_shape",
        { "none", "slash", "chop", "thrust", "stab", "draw", "cast", "bite" },
        (u32)d.attackShape, err);

    if (t.has("weapon")) {
        const std::string w = t.string("weapon", err);
        // По имени из реестра оружия: так файл не зависит от номеров,
        // а опечатка в имени видна сразу.
        d.weaponId = combat::weaponByName(w);
        if (d.weaponId == combat::WEAPON_NONE)
            t.fail(err, "weapon", "«" + w + "» — такого оружия в реестре нет");
    }

    d.bodyRadius = t.number("body_radius", err);
    d.bodyHeight = t.number("body_height", err);
    d.eyeHeight  = t.number("eye_height", err);

    d.hostile   = t.boolean("hostile", d.hostile, err);
    d.canSwim   = t.boolean("can_swim", d.canSwim, err);
    d.canFly    = t.boolean("can_fly", d.canFly, err);
    d.dayActive = t.boolean("day_active", d.dayActive, err);
    d.xpReward  = (u64)std::max<i64>(0, t.integer("xp", (i64)d.xpReward, err));

    d.isBoss         = t.boolean("boss", d.isBoss, err);
    d.phaseCount     = (u8)std::clamp<i64>(t.integer("phases", d.phaseCount, err), 1, 8);
    d.enrageMult     = t.number("enrage_mult", d.enrageMult, err);
    d.slamRadius     = t.number("slam_radius", d.slamRadius, err);
    d.slamDamage     = t.number("slam_damage", d.slamDamage, err);
    d.slamWindupMult = t.number("slam_windup_mult", d.slamWindupMult, err);

    // Встреча с боссом (ROADMAP 3.2.10): серия, отдых тарана, обвал.
    {
        const i64 n = t.integer("series", d.series, err);
        if (n < 0 || n > 6) t.fail(err, "series", "от 0 до 6 ударов");
        d.series = (u8)std::clamp<i64>(n, 0, 6);
    }
    d.seriesGap      = t.number("series_gap", d.seriesGap, err);
    d.seriesPause    = t.number("series_pause", d.seriesPause, err);
    if (d.series >= 2 && (d.seriesGap < 0.1f || d.seriesGap > 1.5f))
        t.fail(err, "series_gap", "от 0.1 до 1.5 секунды");
    if (d.series >= 2 && (d.seriesPause < 0.5f || d.seriesPause > 5.f))
        t.fail(err, "series_pause", "от 0.5 до 5 секунд: передышка — окно для ответа");
    d.chargeRest     = t.number("charge_rest", d.chargeRest, err);
    d.chargeRestLate = t.number("charge_rest_late", d.chargeRest, err);
    if (d.chargeRest < 0.f || d.chargeRest > 20.f) t.fail(err, "charge_rest", "от 0 до 20 секунд");
    if (d.chargeRestLate < 0.f || d.chargeRestLate > d.chargeRest)
        t.fail(err, "charge_rest_late", "от 0 до charge_rest: со второй фазы — не реже");
    {
        const i64 ph = t.integer("rock_phase", d.rockPhase, err);
        if (ph < 0 || ph > d.phaseCount) t.fail(err, "rock_phase", "от 0 до числа фаз");
        d.rockPhase = (u8)std::clamp<i64>(ph, 0, 8);
        const i64 rc = t.integer("rock_count", d.rockCount, err);
        if (rc < 1 || rc > 6) t.fail(err, "rock_count", "от 1 до 6 камней");
        d.rockCount = (u8)std::clamp<i64>(rc, 1, 6);
    }
    d.rockEvery  = t.number("rock_every", d.rockEvery, err);
    d.rockWarn   = t.number("rock_warn", d.rockWarn, err);
    d.rockDamage = t.number("rock_damage", d.rockDamage, err);
    d.rockRadius = t.number("rock_radius", d.rockRadius, err);
    d.pillarStun = t.number("pillar_stun", d.pillarStun, err);
    d.roarPhase  = t.number("roar_phase", d.roarPhase, err);
    d.roarWake   = t.number("roar_wake", d.roarWake, err);
    if (d.pillarStun < 0.f || d.pillarStun > 3.f) t.fail(err, "pillar_stun", "от 0 до 3 секунд");
    if (d.roarPhase < 0.f || d.roarPhase > 3.f) t.fail(err, "roar_phase", "от 0 до 3 секунд");
    if (d.roarWake < 0.f || d.roarWake > 3.f) t.fail(err, "roar_wake", "от 0 до 3 секунд");
    if (d.rockPhase > 0) {
        if (d.rockWarn < 0.6f || d.rockWarn > 3.f)
            t.fail(err, "rock_warn", "от 0.6 до 3 секунд: метку должно быть видно до удара");
        if (d.rockEvery < d.rockWarn + 0.5f || d.rockEvery > 15.f)
            t.fail(err, "rock_every", "от rock_warn + 0.5 до 15 секунд");
        if (d.rockDamage <= 0.f) t.fail(err, "rock_damage", "больше нуля");
        if (d.rockRadius < 0.6f || d.rockRadius > 3.f) t.fail(err, "rock_radius", "от 0.6 до 3 блоков");
    }

    d.poisonDps  = t.number("poison_dps", d.poisonDps, err);
    d.poisonTime = t.number("poison_time", d.poisonTime, err);
    d.healAmount = t.number("heal_amount", d.healAmount, err);
    d.healPeriod = t.number("heal_period", d.healPeriod, err);
    d.healBelow  = t.number("heal_below", d.healBelow, err);

    if (t.has("archetypes")) {
        const std::vector<std::string> list = t.strings("archetypes", err);
        if (list.size() > MAX_ARCHETYPES_PER_MOB)
            t.fail(err, "archetypes", "не больше " + std::to_string(MAX_ARCHETYPES_PER_MOB));
        for (const std::string& k : list) {
            const u8 a = MobRegistry::instance().archetypeByKey(k);
            if (a == 0xFF) { t.fail(err, "archetypes", "«" + k + "» — такого архетипа нет в [archetypes]"); continue; }
            if (d.archetypeCount < MAX_ARCHETYPES_PER_MOB) d.archetypes[d.archetypeCount++] = a;
        }
    }

    {
        const i64 lo = t.integer("pack_min", d.packMin, err);
        const i64 hi = t.integer("pack_max", std::max<i64>(lo, d.packMax), err);
        if (lo < 1 || hi < lo || hi > (i64)GROUP_MAX)
            t.fail(err, "pack_max", "группа — от 1 до " + std::to_string(GROUP_MAX) + ", pack_min ≤ pack_max");
        d.packMin = (u8)std::clamp<i64>(lo, 1, GROUP_MAX);
        d.packMax = (u8)std::clamp<i64>(hi, d.packMin, GROUP_MAX);
    }

    d.style = readStyle(t, err);

    // Числа, которые не бывают нулём или меньше: тело без размера
    // проваливается сквозь мир, а тварь без здоровья умирает, не
    // родившись.
    if (d.maxHealth <= 0.f)  t.fail(err, "max_health", "должно быть больше нуля");
    if (d.bodyRadius <= 0.f) t.fail(err, "body_radius", "должно быть больше нуля");
    if (d.bodyHeight <= 0.f) t.fail(err, "body_height", "должно быть больше нуля");
    if (d.windupTime <= 0.f) t.fail(err, "windup", "замах мгновенным не бывает");

    t.finish(err);
    return d;
}

} // namespace

MobRegistry::MobRegistry() {
    // MOB_NONE — «никто». Имя ему нужно не для показа, а чтобы
    // get() на неизвестный id возвращал def с ЧИТАЕМЫМ name:
    // именно его подставляют в текст квеста, и нулевой указатель
    // там валит игру в printf, а не в понятном месте.
    names_[MOB_NONE] = "nothing";
    for (u16 i = 0; i < MOB_COUNT; ++i) defs_[i].name = names_[i].c_str();
    archetypeKeys_[0] = "steady";
    archetypes_[0].key = archetypeKeys_[0].c_str();
}

const Archetype& MobRegistry::archetype(u8 id) const {
    return archetypes_[id < archetypeCount_ ? id : 0];
}

u8 MobRegistry::archetypeByKey(std::string_view key) const {
    for (u8 i = 0; i < archetypeCount_; ++i)
        if (key == archetypeKeys_[i]) return i;
    return 0xFF;
}

GroupRole groupRoleFor(u64 groupIdentity, u32 member) {
    if (member == 0) return GroupRole::Striker;
    const u64 k = content::aspectOf(groupIdentity, content::RAND_ID_GROUP_ROLE, member);
    return (GroupRole)(1 + sim::belowOf(k, (u32)GroupRole::Count - 1));
}

u8 pickArchetype(const MobDef& def, u64 identity) {
    if (identity == 0 || def.archetypeCount == 0) return 0;
    const u64 k = content::aspectOf(identity, content::RAND_ID_ARCHETYPE);
    return def.archetypes[sim::belowOf(k, def.archetypeCount)];
}

MobRegistry& MobRegistry::mutableInstance() {
    static MobRegistry r;
    return r;
}

const MobRegistry& MobRegistry::instance() { return mutableInstance(); }

void MobRegistry::define(u16 id, const MobDef& def, std::string name) {
    if (id == MOB_NONE || id >= MOB_COUNT) return;
    MobRegistry& r = mutableInstance();
    r.names_[id] = std::move(name);
    r.defs_[id] = def;
    // Строка имени живёт в реестре: массив строк не переезжает, и
    // указатель в определении остаётся верным.
    r.defs_[id].name = r.names_[id].c_str();
}

bool MobRegistry::load(const platform::Assets& assets, data::Errors& err) {
    const usize before = err.count();
    data::Document doc;
    if (!doc.load(assets, "content/mobs.toml", err)) return false;
    data::Table root = doc.root();

    // Архетипы — раньше видов: вид ссылается на них по ключу. «Обычный»
    // (steady) — номер 0 и в файле не описывается: поправок у него нет.
    {
        MobRegistry& r = mutableInstance();
        r.archetypeCount_ = 1;
        if (root.has("archetypes")) {
            data::Table at = root.table("archetypes", err);
            for (const std::string& k : at.keys()) {
                if (k == "steady") { at.fail(err, k, "«steady» — архетип по умолчанию, без поправок; описывать не нужно"); continue; }
                if (r.archetypeCount_ >= MAX_ARCHETYPES) { at.fail(err, k, "архетипов больше предела"); continue; }
                data::Table a = at.table(k, err);
                if (!a.valid()) continue;
                const u8 n = r.archetypeCount_++;
                r.archetypes_[n] = readArchetype(a, err);
                r.archetypeKeys_[n] = k;
                r.archetypes_[n].key = r.archetypeKeys_[n].c_str();
            }
        }
    }

    // Сила по месту (LOOP-006). Пределы — чтобы опечатка в файле не
    // сделала тварей бессмертными или беззубыми (CONTENT-001).
    if (root.has("danger")) {
        data::Table t = root.table("danger", err);
        if (t.valid()) {
            DangerCurve c;
            c.calmRadius  = t.number("calm_radius", c.calmRadius, err);
            c.perThousand = t.number("per_thousand", c.perThousand, err);
            c.maxPower    = t.number("max_power", c.maxPower, err);
            c.blight      = t.number("blight", c.blight, err);
            if (!(c.calmRadius >= 0.f && c.calmRadius <= 10000.f))
                t.fail(err, "calm_radius", "0–10000 блоков");
            if (!(c.perThousand >= 0.f && c.perThousand <= 4.f))
                t.fail(err, "per_thousand", "0–4");
            if (!(c.maxPower >= 1.f && c.maxPower <= 10.f))
                t.fail(err, "max_power", "1–10");
            if (!(c.blight >= 1.f && c.blight <= 4.f))
                t.fail(err, "blight", "1–4");
            mutableInstance().danger_ = c;
        }
    }

    bool described[MOB_COUNT] = {};
    for (const std::string& k : root.keys()) {
        if (k == "archetypes" || k == "danger") continue;
        u16 id = MOB_NONE;
        for (u16 i = 1; i < MOB_COUNT; ++i)
            if (k == KEYS[i]) { id = i; break; }
        data::Table t = root.table(k, err);
        if (id == MOB_NONE) {
            root.fail(err, k, "такого вида нет в mobs::MobId");
            continue;
        }
        if (!t.valid()) continue;
        std::string name;
        const MobDef d = readMob(t, name, err);
        define(id, d, std::move(name));
        described[id] = true;
    }
    for (u16 i = 1; i < MOB_COUNT; ++i)
        if (!described[i])
            err.add(doc.name() + ": вид [" + KEYS[i] + "] не описан");

    const bool ok = err.count() == before;
    LOGI("MobRegistry: из %s — %d видов%s", doc.name().c_str(), (int)MOB_COUNT - 1,
         ok ? "" : ", с ошибками");
    return ok;
}

f32 dangerPower(const DangerCurve& c, f32 fromStart, bool blight) {
    // NaN и минус — «у начала пути».
    const f32 beyond = fromStart > c.calmRadius ? fromStart - c.calmRadius : 0.f;
    const f32 byDistance = std::min(1.f + c.perThousand * beyond / 1000.f, c.maxPower);
    return byDistance * (blight ? c.blight : 1.f);
}

u16 mobByKey(std::string_view key) {
    for (u16 i = 1; i < MOB_COUNT; ++i)
        if (key == KEYS[i]) return i;
    return MOB_NONE;
}

const char* MobRegistry::name(u16 id) const {
    return config::tr(get(id).name);
}

const MobDef& MobRegistry::get(u16 id) const {
    if (id >= MOB_COUNT) return defs_[MOB_NONE];
    return defs_[id];
}

} // namespace mobs
