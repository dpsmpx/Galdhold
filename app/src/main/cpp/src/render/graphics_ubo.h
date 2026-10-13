/**
 * @file graphics_ubo.h
 * @brief Рендер: настройки графики — в буфер камеры (CameraUbo).
 *
 * Одно правило на игру и на tools/vkcheck: как уровень неба, живая
 * вода, затенение углов, яркость, ветер в растениях и каскады теней
 * превращаются в числа, которые читают шейдеры. Без этого инструмент
 * проверял бы свою раскладку полей, а не игровую.
 */
#pragma once
#include "camera.h"
#include "shadow_cascades.h"
#include "../config/graphics.h"
#include <algorithm>

namespace render {

/// Сдвиг глубины в карте теней, блоков. Карта хранит тыльные грани
/// (лицевые отсечены), до них от освещённой поверхности — не меньше
/// тонкой пластины листвы; десятая с половиной доля блока снимает
/// шум квантования глубины и не отрывает тень от предмета.
constexpr f32 SHADOW_BIAS_BLOCKS = 0.15f;

inline void applyGraphicsUbo(CameraUbo& u, const config::GraphicsSettings& g,
                             const ShadowSetup& sh, u32 mapSize)
{
    u.quality = glm::vec4((f32)g.sky, g.liveWater() ? 1.f : 0.f, (f32)g.ao, g.brightness);
    const u32 n = std::min(sh.count, MAX_SHADOW_CASCADES);
    // Четыре выборки PCF — со среднего уровня: на Low карта мелкая, и
    // её край мягкий и так, а лишние три выборки на пиксель — лишние.
    const f32 pcf = g.shadows >= config::ShadowQuality::Medium ? 4.f : 1.f;
    u.quality2 = glm::vec4(g.vegetationAnim ? 1.f : 0.f, (f32)n, pcf,
                           mapSize ? 1.f / (f32)mapSize : 0.f);
    u.shadowSplits = glm::vec4(0.f);
    u.shadowTexel  = glm::vec4(0.f);
    u.shadowBias   = glm::vec4(0.f);
    for (u32 i = 0; i < MAX_SHADOW_CASCADES; ++i) u.shadowMat[i] = glm::mat4(1.f);
    for (u32 i = 0; i < n; ++i) {
        const ShadowCascade& c = sh.cascades[i];
        u.shadowSplits[i] = c.splitFar;
        u.shadowTexel[i]  = c.texel;
        // Глубина в карте — доля отрезка от камеры света до дальней
        // стороны шара: сдвиг в блоках переводится в эти доли.
        const f32 range = 2.f * c.radius + SHADOW_CASTER_REACH;
        u.shadowBias[i]   = SHADOW_BIAS_BLOCKS / std::max(range, 1.f);
        u.shadowMat[i]    = c.viewProj;
    }
    // Последний каскад гаснет на последней шестой части своей длины.
    if (n) u.shadowSplits.w = sh.cascades[n - 1].splitFar * 0.84f;
}

} // namespace render
