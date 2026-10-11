/**
 * @file motion.h
 * @brief Тело в движении: куда смотрит, фаза шага и походка — из скорости.
 */
#pragma once
#include "../core/types.h"

namespace ecs { class Registry; }

namespace entity {

/// Один проход на кадр по всем телам с ecs::Facing и ecs::Velocity:
/// модельный yaw догоняет направление движения (orient::advanceFacing),
/// фаза шага (anim::advanceGait) и состояние передвижения
/// (anim::advanceLocomotion) — из той же фактической скорости. Рендер
/// это состояние только читает. Один на игру и на мир ролика
/// (present::Presentation): походка у жителя ролика та же, что в игре.
void advanceBodies(ecs::Registry& registry, f32 dt);

} // namespace entity
