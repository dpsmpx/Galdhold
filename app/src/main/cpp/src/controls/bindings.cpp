/**
 * @file bindings.cpp
 * @brief Управление: какие клавиши и кнопки геймпада что делают (К5, W4).
 */
#include "bindings.h"
#include "../config/settings.h"
#include <cstddef>
#include <cstring>
#include <string>

namespace controls {

namespace {

using K = platform::KeyCode;
using P = platform::Key;

struct ActionDef {
    const char* id;
    const char* title;
    K key;
    bool hasPad;
    P pad;
};

/// Умолчания — ровно то, что было зашито в платформе до W4: игрок,
/// не трогавший настроек, не заметит разницы.
constexpr ActionDef DEFS[ACTION_COUNT] = {
    { "move_forward", "Move forward", K::W,     false, P::PadA },
    { "move_back",    "Move back",    K::S,     false, P::PadA },
    { "move_left",    "Move left",    K::A,     false, P::PadA },
    { "move_right",   "Move right",   K::D,     false, P::PadA },
    { "look_up",      "Look up",      K::Up,    false, P::PadA },
    { "look_down",    "Look down",    K::Down,  false, P::PadA },
    { "look_left",    "Look left",    K::Left,  false, P::PadA },
    { "look_right",   "Look right",   K::Right, false, P::PadA },
    { "jump",         "Jump",         K::Space, true,  P::PadA },
    { "attack",       "Attack",       K::F,     true,  P::PadX },
    { "block",        "Block",        K::R,     true,  P::PadR2 },
    { "mine",         "Mine",         K::Z,     true,  P::PadL1 },
    { "place",        "Place block",  K::C,     true,  P::PadR1 },
    { "interact",     "Interact",     K::E,     true,  P::PadY },
    { "use_item",     "Use item",     K::Q,     true,  P::PadB },
    { "dash",         "Dash",         K::LCtrl, true,  P::PadL2 },
    { "sprint",       "Sprint",       K::LShift, true, P::PadThumbL },
    { "inventory",    "Bag",          K::I,     false, P::PadA },
    { "quests",       "Quest log",    K::J,     false, P::PadA },
    { "pause",        "Pause",        K::P,     false, P::PadA },
    // Первое или третье лицо сразу (решение автора 13 октября 2026).
    { "camera_view",  "Camera view",  K::F5,    false, P::PadA },
    { "belt_1",       "Belt slot 1",  K::Num1,  false, P::PadA },
    { "belt_2",       "Belt slot 2",  K::Num2,  false, P::PadA },
    { "belt_3",       "Belt slot 3",  K::Num3,  false, P::PadA },
    { "belt_4",       "Belt slot 4",  K::Num4,  false, P::PadA },
    { "belt_5",       "Belt slot 5",  K::Num5,  false, P::PadA },
    { "belt_6",       "Belt slot 6",  K::Num6,  false, P::PadA },
    { "belt_7",       "Belt slot 7",  K::Num7,  false, P::PadA },
    { "belt_8",       "Belt slot 8",  K::Num8,  false, P::PadA },
    { "belt_9",       "Belt slot 9",  K::Num9,  false, P::PadA },
};

struct PadDef { P key; const char* name; };
constexpr PadDef PADS[] = {
    { P::PadA, "PadA" }, { P::PadB, "PadB" }, { P::PadX, "PadX" }, { P::PadY, "PadY" },
    { P::PadL1, "PadL1" }, { P::PadR1, "PadR1" }, { P::PadL2, "PadL2" }, { P::PadR2, "PadR2" },
    { P::PadThumbL, "PadThumbL" }, { P::PadThumbR, "PadThumbR" },
};

constexpr const char* KEY_PREFIX = "bind_key_";
constexpr const char* PAD_PREFIX = "bind_pad_";

bool actionById(const char* id, Action& out) {
    for (u32 i = 0; i < ACTION_COUNT; ++i)
        if (std::strcmp(DEFS[i].id, id) == 0) { out = (Action)i; return true; }
    return false;
}

} // namespace

const char* actionId(Action a)    { return (u32)a < ACTION_COUNT ? DEFS[(u32)a].id : "?"; }
const char* actionTitle(Action a) { return (u32)a < ACTION_COUNT ? DEFS[(u32)a].title : "?"; }
bool padBindable(Action a)        { return (u32)a < ACTION_COUNT && DEFS[(u32)a].hasPad; }

bool padButton(platform::Key k) { return padName(k) != nullptr; }

const char* padName(platform::Key k) {
    for (const PadDef& p : PADS) if (p.key == k) return p.name;
    return nullptr;
}

bool padByName(const char* name, platform::Key& out) {
    if (!name) return false;
    for (const PadDef& p : PADS)
        if (std::strcmp(p.name, name) == 0) { out = p.key; return true; }
    return false;
}

bool reservedKey(platform::KeyCode k) {
    return k == K::Unknown || k == K::Escape || k == K::F3 || k == K::F11 || k >= K::Count;
}

Bindings Bindings::defaults() {
    Bindings b;
    for (u32 i = 0; i < ACTION_COUNT; ++i) {
        b.key[i] = DEFS[i].key;
        b.hasPad[i] = DEFS[i].hasPad;
        b.pad[i] = DEFS[i].pad;
    }
    return b;
}

Bindings Bindings::from(const config::Settings& s) {
    Bindings b = defaults();
    // Тем же обменом, что и переназначение (bindKey, bindPad), а не
    // присваиванием: файл можно править руками, и одна клавиша у двух
    // действий оставила бы второе без клавиши — actionForKey находит
    // первое. Записанное storeTo читается так же точно: в нём клавиши
    // и так у всех разные.
    for (const auto& [name, value] : s.inputBinds) {
        Action a;
        if (name.rfind(KEY_PREFIX, 0) == 0) {
            if (!actionById(name.c_str() + std::strlen(KEY_PREFIX), a)) continue;
            b.bindKey(a, platform::keyCodeByName(value.c_str()));   // закреплённую — нет
        } else if (name.rfind(PAD_PREFIX, 0) == 0) {
            if (!actionById(name.c_str() + std::strlen(PAD_PREFIX), a) || !padBindable(a)) continue;
            P p;
            if (value == "None")                  b.hasPad[(u32)a] = false;
            else if (padByName(value.c_str(), p)) b.bindPad(a, p);
        }
    }
    return b;
}

void Bindings::storeTo(config::Settings& s) const {
    auto& v = s.inputBinds;
    for (usize i = 0; i < v.size(); )
        if (v[i].first.rfind("bind_", 0) == 0) v.erase(v.begin() + (std::ptrdiff_t)i);
        else ++i;
    const Bindings def = defaults();
    for (u32 i = 0; i < ACTION_COUNT; ++i) {
        if (key[i] != def.key[i])
            v.emplace_back(std::string(KEY_PREFIX) + DEFS[i].id, platform::keyCodeName(key[i]));
        if (!DEFS[i].hasPad) continue;
        if (hasPad[i] != def.hasPad[i] || (hasPad[i] && pad[i] != def.pad[i]))
            v.emplace_back(std::string(PAD_PREFIX) + DEFS[i].id,
                           hasPad[i] ? padName(pad[i]) : "None");
    }
}

Action Bindings::actionForKey(platform::KeyCode k) const {
    if (k == K::Unknown) return Action::Count;
    for (u32 i = 0; i < ACTION_COUNT; ++i) if (key[i] == k) return (Action)i;
    return Action::Count;
}

Action Bindings::actionForPad(platform::Key k) const {
    for (u32 i = 0; i < ACTION_COUNT; ++i) if (hasPad[i] && pad[i] == k) return (Action)i;
    return Action::Count;
}

bool Bindings::bindKey(Action a, platform::KeyCode k) {
    if ((u32)a >= ACTION_COUNT || reservedKey(k)) return false;
    const u32 ai = (u32)a;
    for (u32 i = 0; i < ACTION_COUNT; ++i)
        if (i != ai && key[i] == k) key[i] = key[ai];
    key[ai] = k;
    return true;
}

bool Bindings::bindPad(Action a, platform::Key k) {
    if (!padBindable(a) || !padButton(k)) return false;
    const u32 ai = (u32)a;
    for (u32 i = 0; i < ACTION_COUNT; ++i) {
        if (i == ai || !hasPad[i] || pad[i] != k) continue;
        if (hasPad[ai]) pad[i] = pad[ai];
        else            hasPad[i] = false;
    }
    hasPad[ai] = true;
    pad[ai] = k;
    return true;
}

} // namespace controls
