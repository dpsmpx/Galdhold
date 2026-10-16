/**
 * @file weapon.cpp
 * @brief Оружие: реестр, числа боя — из content/weapons.toml.
 */
#include "weapon.h"
#include "../core/log.h"
#include "../data/toml.h"
#include <string>
#include <string_view>
#include <utility>

namespace combat {

namespace {

/// Ключи разделов content/weapons.toml по WeaponId.
constexpr const char* KEYS[WEAPON_COUNT] = {
    "fists",
    "iron_sword",
    "iron_axe",
    "iron_spear",
    "iron_dagger",
    "hunting_bow",
    "heavy_crossbow",
    "throwing_knife",
    "fire_staff",
    "frost_wand",
    "arcane_bracer",
    "ice_needles",
    "flame",
    "hunter_knife",
};
static_assert(sizeof(KEYS) / sizeof(KEYS[0]) == WEAPON_COUNT, "у каждого оружия — свой ключ");

WeaponDef readWeapon(data::Table& t, std::string& name, data::Errors& err) {
    WeaponDef d{};
    name = t.string("name", err);
    d.style = (AttackStyle)t.choice(
        "style", { "melee", "ranged", "magic", "aoe", "buff", "stream" }, 0, err);
    if (!t.has("style")) t.fail(err, "style", "обязательное поле не задано");
    d.damageType = (DamageType)t.choice(
        "damage_type", { "physical", "fire", "frost", "lightning", "poison", "arcane" }, 0, err);
    d.baseDamage        = t.number("damage", err);
    d.reach             = t.number("reach", err);
    d.coneAngle         = t.number("cone", 0.f, err);
    d.projectileSpeed   = t.number("projectile_speed", 0.f, err);
    d.projectileGravity = t.number("projectile_gravity", 0.f, err);
    d.manaCost          = t.number("mana", 0.f, err);
    d.staminaCost       = t.number("stamina", 0.f, err);
    d.critChance        = t.number("crit_chance", 0.f, err);
    d.critMult          = t.number("crit_mult", 1.f, err);
    d.knockback         = t.number("knockback", 0.f, err);
    d.windupTime        = t.number("windup", 0.f, err);
    d.recoveryTime      = t.number("recovery", 0.f, err);
    d.shape = (anim::AttackShape)t.choice(
        "shape", { "none", "slash", "chop", "thrust", "stab", "draw", "cast", "bite" }, 0, err);
    if (!t.has("shape")) t.fail(err, "shape", "обязательное поле не задано");
    d.guardFraction     = t.number("guard", 0.f, err);
    d.thrown            = t.boolean("thrown", false, err);
    d.shortBlade        = t.boolean("short_blade", false, err);
    d.ambushMult        = t.number("ambush", 1.f, err);
    if (d.ambushMult < 1.f || d.ambushMult > 5.f)
        t.fail(err, "ambush", "от 1 до 5: из засады — не слабее обычного");

    if (d.baseDamage < 0.f) t.fail(err, "damage", "урон не бывает отрицательным");
    if (d.reach <= 0.f)     t.fail(err, "reach", "должно быть больше нуля");
    if (d.guardFraction < 0.f || d.guardFraction > 1.f)
        t.fail(err, "guard", "доля — от 0 до 1");
    if (d.critChance < 0.f || d.critChance > 1.f)
        t.fail(err, "crit_chance", "доля — от 0 до 1");
    t.finish(err);
    return d;
}

} // namespace

WeaponRegistry::WeaponRegistry() {
    // До загрузки файла у всего оружия — имя-заглушка: имя не бывает
    // пустым указателем, даже если файл не прочитан.
    for (u16 i = 0; i < WEAPON_MAX_DEFS; ++i) {
        names_[i] = i == WEAPON_NONE ? "Fists" : "nothing";
        defs_[i] = WeaponDef{};
        defs_[i].name = names_[i].c_str();
        defs_[i].critMult = 1.f;
        defs_[i].reach = 1.f;
    }
}

WeaponRegistry& WeaponRegistry::mutableInstance() {
    static WeaponRegistry r;
    return r;
}

void WeaponRegistry::define(u16 id, const WeaponDef& def, std::string name) {
    if (id >= WEAPON_MAX_DEFS) return;
    WeaponRegistry& r = mutableInstance();
    r.names_[id] = std::move(name);
    r.defs_[id] = def;
    r.defs_[id].name = r.names_[id].c_str();
}

bool WeaponRegistry::load(const platform::Assets& assets, data::Errors& err) {
    const usize before = err.count();
    data::Document doc;
    if (!doc.load(assets, "content/weapons.toml", err)) return false;
    data::Table root = doc.root();

    bool described[WEAPON_COUNT] = {};
    for (const std::string& k : root.keys()) {
        i32 id = -1;
        for (u16 i = 0; i < WEAPON_COUNT; ++i)
            if (k == KEYS[i]) { id = i; break; }
        data::Table t = root.table(k, err);
        if (id < 0) {
            root.fail(err, k, "такого оружия нет в combat::WeaponId");
            continue;
        }
        if (!t.valid()) continue;
        std::string name;
        const WeaponDef d = readWeapon(t, name, err);
        define((u16)id, d, std::move(name));
        described[id] = true;
    }
    for (u16 i = 0; i < WEAPON_COUNT; ++i)
        if (!described[i])
            err.add(doc.name() + ": оружие [" + KEYS[i] + "] не описано");

    const bool ok = err.count() == before;
    LOGI("WeaponRegistry: из %s — %d видов оружия%s", doc.name().c_str(),
         (int)WEAPON_COUNT, ok ? "" : ", с ошибками");
    return ok;
}

const WeaponRegistry& WeaponRegistry::instance() { return mutableInstance(); }

const WeaponDef& WeaponRegistry::get(u16 id) const {
    if (id >= WEAPON_MAX_DEFS) return defs_[WEAPON_NONE];
    return defs_[id];
}

u16 weaponByName(std::string_view name) {
    for (u16 w = 1; w < WEAPON_COUNT; ++w)
        if (name == weapons().get(w).name) return w;
    return WEAPON_NONE;
}

} // namespace combat
