/**
 * @file precip_instances.cpp
 * @brief Рендер: капли дождя и снежинки — в инстансы куба.
 */
#include "precip_instances.h"
#include "voxel_model.h"
#include "../core/orientation.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace render {

void precipInstances(const world::Precipitation& p, f32 snowMix,
                     const glm::vec3& eye, std::vector<MobInstance>& out)
{
    precipInstances(p.drops(), snowMix, eye, out);
}

void precipInstances(const std::vector<world::Drop>& drops, f32 snowMix,
                     const glm::vec3& eye, std::vector<MobInstance>& out)
{
    out.clear();
    const bool snow = snowMix > 0.5f;

    // Дождь — штрих, а не точка. Капля, нарисованная кубиком, читается
    // как грязь на экране; вытянутая вдоль падения — как дождь.
    const glm::vec3 rainSize{ 0.035f, 0.035f, 0.85f };
    const glm::vec3 snowSize{ 0.11f,  0.11f,  0.11f };

    // Дождь почти прозрачен: сплошная сетка непрозрачных полос
    // закрывает мир. Снег плотный и белый — его и должно быть видно.
    const u32 rainColor = 0xA5BEDC78u;   // rgba(165,190,220,120)
    const u32 snowColor = 0xFAFAFFE1u;   // rgba(250,250,255,225)

    out.reserve(drops.size());
    for (const world::Drop& d : drops) {
        if (!d.alive) continue;
        const glm::vec3 to = d.pos - eye;
        const f32 distSq = to.x * to.x + to.y * to.y + to.z * to.z;
        if (distSq <= PRECIP_NEAR_HIDE * PRECIP_NEAR_HIDE) continue;
        // Прозрачность у глаза — долей от своей: снег плотнее дождя, и
        // гаснуть обязан от своей, а не от общей.
        f32 fade = 1.f;
        if (distSq < PRECIP_NEAR_FULL * PRECIP_NEAR_FULL)
            fade = (std::sqrt(distSq) - PRECIP_NEAR_HIDE) /
                   (PRECIP_NEAR_FULL - PRECIP_NEAR_HIDE);
        auto faded = [fade](u32 rgba) {
            const u32 a = (u32)((f32)(rgba & 0xFFu) * fade + 0.5f);
            return (rgba & 0xFFFFFF00u) | std::min(a, 255u);
        };
        MobInstance inst{};
        inst.pos = d.pos;
        if (snow) {
            inst.size = snowSize;
            inst.colorGpu = packInstanceColor(faded(snowColor));
            inst.rot = orient::yawQuat(d.sway);
        } else {
            inst.size = rainSize;
            inst.colorGpu = packInstanceColor(faded(rainColor));
            inst.rot = orient::dirQuat(d.vel);
        }
        out.push_back(inst);
    }
}

} // namespace render
