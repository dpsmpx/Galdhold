/**
 * @file precip_instances.h
 * @brief Рендер: капли дождя и снежинки — в инстансы куба.
 *
 * Без рендера и без мира: одни данные. Так их проверяют тесты и
 * рисует tools/vkcheck — тем же кодом, что и игра.
 */
#pragma once
#include "../core/types.h"
#include "box_instance.h"
#include "../world/precipitation.h"
#include "../config/graphics.h"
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
/// Частицы и погода (config::ParticleQuality) — в числа: сколько капель
/// и осколков и как далеко. Логику погоды не трогает.
struct ParticleBudget {
    f32 precipDensity = 1.f;  ///< доля капель — и в симуляции, и в кадре
    f32 precipRange   = 0.f;  ///< дальше капли не рисуются; 0 — без предела
    f32 debrisDensity = 1.f;  ///< доля осколков, стабильно по номеру в пуле
    f32 debrisRange   = 0.f;  ///< дальше осколки не рисуются; 0 — без предела
};
ParticleBudget particleBudget(config::ParticleQuality q);

void precipInstances(const world::Precipitation& p, f32 snowMix,
                     const glm::vec3& eye, std::vector<BoxInstance>& out,
                     const ParticleBudget& budget = ParticleBudget{});
/// То же по готовому списку капель: так их рисует tools/vkcheck, у
/// которого нет мира, чтобы капли в нём падали.
void precipInstances(const std::vector<world::Drop>& drops, f32 snowMix,
                     const glm::vec3& eye, std::vector<BoxInstance>& out,
                     const ParticleBudget& budget = ParticleBudget{});

/// Ближе — капли не рисуется вовсе; до PRECIP_NEAR_FULL она набирает
/// прозрачность. Капля длиннее осколка, поэтому и пороги дальше.
constexpr f32 PRECIP_NEAR_HIDE = 0.60f;
constexpr f32 PRECIP_NEAR_FULL = 1.60f;

} // namespace render
