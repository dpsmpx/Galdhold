/**
 * @file abilities.cpp
 * @brief Прогрессия: способности, которые получают, а не имеют с начала.
 */
#include "abilities.h"
#include <cstring>

namespace progression {

namespace {
struct Named { Ability a; const char* id; };
constexpr Named NAMES[] = {
    { ABILITY_GUARD,    "guard" },
    { ABILITY_PARRY,    "parry" },
    { ABILITY_FINISHER, "finisher" },
    { ABILITY_DASH,     "dash" },
};
} // namespace

const char* abilityId(Ability a) {
    for (const Named& n : NAMES)
        if (n.a == a) return n.id;
    return nullptr;
}

u8 abilityById(const char* id) {
    if (!id) return 0;
    for (const Named& n : NAMES)
        if (std::strcmp(n.id, id) == 0) return n.a;
    return 0;
}

} // namespace progression
