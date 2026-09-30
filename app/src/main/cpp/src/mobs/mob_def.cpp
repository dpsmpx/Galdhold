/**
 * @file mob_def.cpp
 * @brief Мобы: реестр видов, описания — из content/mobs.toml.
 */
#include "mob_def.h"
#include "../config/localization.h"
#include "../combat/weapon.h"
#include "../data/toml.h"
#include "../core/log.h"
#include <algorithm>
#include <string>
#include <string_view>
#include <utility>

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

    d.poisonDps  = t.number("poison_dps", d.poisonDps, err);
    d.poisonTime = t.number("poison_time", d.poisonTime, err);
    d.healAmount = t.number("heal_amount", d.healAmount, err);
    d.healPeriod = t.number("heal_period", d.healPeriod, err);
    d.healBelow  = t.number("heal_below", d.healBelow, err);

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

    bool described[MOB_COUNT] = {};
    for (const std::string& k : root.keys()) {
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
