/**
 * @file precip_instances.h
 * @brief Рендер: капли дождя и снежинки — в инстансы куба.
 *
 * Без рендера и без мира: одни данные. Так их проверяют тесты и
 * рисует tools/vkcheck — тем же кодом, что и игра.
 */
#pragma once
#include "../core/types.h"
#include "mob_renderer.h"
#include "../world/precipitation.h"
#include <glm/glm.hpp>
#include <vector>

namespace render {

/// Превратить капли в инстансы куба.
///
/// Отдельно от самого рендера, потому что проверять надо именно это:
/// капля обязана лететь ВДОЛЬ своей скорости (иначе дождь идёт
/// кубиками), снежинка — быть крупной и белой, а мёртвых частиц в
/// списке быть не должно вовсе.
///
/// У самого глаза капля гаснет, как и осколок (PRECIP_NEAR_HIDE /
/// PRECIP_NEAR_FULL): ближняя плоскость стоит на 0.1 блока, и штрих
/// длиной почти в блок, пролетающий у лица, закрывал полэкрана.
void precipInstances(const world::Precipitation& p, f32 snowMix,
                     const glm::vec3& eye, std::vector<MobInstance>& out);
/// То же по готовому списку капель: так их рисует tools/vkcheck, у
/// которого нет мира, чтобы капли в нём падали.
void precipInstances(const std::vector<world::Drop>& drops, f32 snowMix,
                     const glm::vec3& eye, std::vector<MobInstance>& out);

/// Ближе — капли не рисуется вовсе; до PRECIP_NEAR_FULL она набирает
/// прозрачность. Капля длиннее осколка, поэтому и пороги дальше.
constexpr f32 PRECIP_NEAR_HIDE = 0.60f;
constexpr f32 PRECIP_NEAR_FULL = 1.60f;

} // namespace render
