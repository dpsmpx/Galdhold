/**
 * @file damage.cpp
 * @brief Бой: урон, оружие, зачарования, система «Резонанс», статусы.
 */
#include "damage.h"
#include "../sim/keyed_random.h"
#include <cmath>

namespace combat {

f32 computeFinalDamage(const DamageInstance& dmg, const DamageResistance& res) {
    if (dmg.amount <= 0.f) return 0.f;

    f32 raw = dmg.amount;
    if (dmg.isCritical) raw *= dmg.criticalMult;

    f32 r = res.get(dmg.type);
    if (r < 0.f) r = 0.f;
    if (r > 0.9f) r = 0.9f;

    f32 final = raw * (1.f - r);
    if (final < 0.f) final = 0.f;
    return final;
}

bool rollCritical(f32 critChance, u64 key) {
    return sim::chanceOf(key, critChance);
}

} // namespace combat
