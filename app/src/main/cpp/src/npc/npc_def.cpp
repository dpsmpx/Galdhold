/**
 * @file npc_def.cpp
 * @brief NPC: реестр видов жителей, описания — из content/npcs.toml.
 */
#include "npc_def.h"
#include "../config/localization.h"
#include "../combat/weapon.h"
#include "../data/toml.h"
#include "../core/log.h"
#include <string>
#include <utility>

namespace npc {

namespace {

/// Ключи видов в файле контента. Порядок — как в NpcTypeId.
constexpr const char* KEYS[NPC_COUNT] = {
    "",              // NPC_NONE
    "villager",
    "quest_giver",
    "trader",
    "blacksmith",
    "guard",
    "healer",
    "courier",
    "innkeeper",
    "craftsman",
};
static_assert(sizeof(KEYS) / sizeof(KEYS[0]) == NPC_COUNT, "у каждого вида — свой ключ");

NpcDef readNpc(data::Table& t, std::string& name, std::string& dialogue, data::Errors& err) {
    NpcDef d{};
    name = t.string("name", err);
    if (!t.has("role"))    t.fail(err, "role", "обязательное поле не задано");
    if (!t.has("faction")) t.fail(err, "faction", "обязательное поле не задано");
    d.role = (NpcRole)t.choice(
        "role", { "villager", "quest_giver", "trader", "blacksmith", "guard", "healer", "courier" },
        0, err);
    d.faction = (factions::FactionId)t.choice(
        "faction", { "none", "villagers", "traders", "mages", "bandits", "wildlings" }, 0, err);

    d.maxHealth    = t.number("max_health", err);
    d.moveSpeed    = t.number("move_speed", err);
    d.attackDamage = t.number("attack_damage", d.attackDamage, err);
    d.attackRange  = t.number("attack_range", d.attackRange, err);
    d.aggroRange   = t.number("aggro_range", d.aggroRange, err);
    d.bodyRadius   = t.number("body_radius", err);
    d.bodyHeight   = t.number("body_height", err);
    d.hostile      = t.boolean("hostile", d.hostile, err);
    d.defender     = t.boolean("defender", d.defender, err);

    if (t.has("weapon")) {
        const std::string w = t.string("weapon", err);
        d.weaponId = combat::weaponByName(w);
        if (d.weaponId == combat::WEAPON_NONE)
            t.fail(err, "weapon", "«" + w + "» — такого оружия в реестре нет");
    }

    d.bodyColor   = t.color("body_color", err);
    d.headColor   = t.color("head_color", err);
    d.accentColor = t.color("accent_color", err);
    dialogue      = t.string("dialogue", err);

    if (d.maxHealth <= 0.f)  t.fail(err, "max_health", "должно быть больше нуля");
    if (d.bodyRadius <= 0.f) t.fail(err, "body_radius", "должно быть больше нуля");
    if (d.bodyHeight <= 0.f) t.fail(err, "body_height", "должно быть больше нуля");

    t.finish(err);
    return d;
}

} // namespace

NpcRegistry::NpcRegistry() {
    names_[NPC_NONE] = "nobody";
    for (u16 i = 0; i < NPC_COUNT; ++i) {
        defs_[i].name = names_[i].c_str();
        defs_[i].dialogueRoot = dialogues_[i].c_str();
    }
}

NpcRegistry& NpcRegistry::mutableInstance() {
    static NpcRegistry r;
    return r;
}

const NpcRegistry& NpcRegistry::instance() { return mutableInstance(); }

void NpcRegistry::define(u16 id, const NpcDef& def, std::string name, std::string dialogue) {
    if (id == NPC_NONE || id >= NPC_COUNT) return;
    NpcRegistry& r = mutableInstance();
    r.names_[id] = std::move(name);
    r.dialogues_[id] = std::move(dialogue);
    r.defs_[id] = def;
    // Строки живут в реестре: массивы не переезжают, указатели верны.
    r.defs_[id].name = r.names_[id].c_str();
    r.defs_[id].dialogueRoot = r.dialogues_[id].c_str();
}

bool NpcRegistry::load(const platform::Assets& assets, data::Errors& err) {
    const usize before = err.count();
    data::Document doc;
    if (!doc.load(assets, "content/npcs.toml", err)) return false;
    data::Table root = doc.root();

    bool described[NPC_COUNT] = {};
    for (const std::string& k : root.keys()) {
        u16 id = NPC_NONE;
        for (u16 i = 1; i < NPC_COUNT; ++i)
            if (k == KEYS[i]) { id = i; break; }
        data::Table t = root.table(k, err);
        if (id == NPC_NONE) {
            root.fail(err, k, "такого вида нет в npc::NpcTypeId");
            continue;
        }
        if (!t.valid()) continue;
        std::string name, dialogue;
        const NpcDef d = readNpc(t, name, dialogue, err);
        define(id, d, std::move(name), std::move(dialogue));
        described[id] = true;
    }
    for (u16 i = 1; i < NPC_COUNT; ++i)
        if (!described[i])
            err.add(doc.name() + ": вид [" + KEYS[i] + "] не описан");

    const bool ok = err.count() == before;
    LOGI("NpcRegistry: из %s — %u видов%s", doc.name().c_str(), (unsigned)NPC_COUNT - 1,
         ok ? "" : ", с ошибками");
    return ok;
}

const char* NpcRegistry::name(u16 id) const {
    return config::tr(get(id).name);
}

const NpcDef& NpcRegistry::get(u16 id) const {
    if (id >= NPC_COUNT) return defs_[NPC_NONE];
    return defs_[id];
}

} // namespace npc
