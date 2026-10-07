/**
 * @file entity_key.h
 * @brief Ключ решения сущности по реестру: зерно и такт — из
 * ecs::Registry::sim, «чей» — устойчивый номер сущности.
 *
 * Отдельно от sim/keyed_random.h: тот берёт и генератор мира, которому
 * реестр сущностей ни к чему.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/registry.h"
#include "keyed_random.h"

namespace sim {

/// Ключ решения сущности в текущем такте.
inline u64 entityKey(const ecs::Registry& reg, u32 stream, ecs::Entity who, u64 what = 0) {
    return randomKey(reg.sim().seed, stream, reg.stableId(who), reg.sim().tick, what);
}

} // namespace sim
