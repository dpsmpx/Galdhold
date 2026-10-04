/**
 * @file stable_kinds.h
 * @brief Виды ключевых устойчивых номеров Galdhold (ecs::keyedStableId).
 *
 * Номер из ключа получает сущность, которую игра создаёт заново по
 * одному и тому же ключу: житель деревни — по постоянному ключу особи,
 * участник — по своему номеру. Вид разводит ключи разных родов, чтобы
 * житель с ключом 0 не совпал с участником 0.
 */
#pragma once
#include "../core/types.h"

namespace content {

enum StableKind : u32 {
    STABLE_PARTICIPANT = 1,   ///< ключ — номер участника
    STABLE_NPC         = 2,   ///< ключ — NpcTag::persistKey
};

} // namespace content
