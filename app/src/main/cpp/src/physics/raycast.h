/**
 * @file raycast.h
 * @brief Физика: AABB-коллизия с вокселями, raycast, контроллер персонажа.
 */
#pragma once
#include "../core/types.h"
#include "../world/voxel_world.h"
#include <glm/glm.hpp>

namespace physics {

struct RayHit {
    bool       hit      = false;
    glm::ivec3 block    {0};
    glm::ivec3 normal   {0};   // единичный вектор, указывает на грань входа (против луча)
    f32        distance = 0.f;
    u16        blockType = 0;
};

/// Во что луч упирается.
enum class RayMode : u8 {
    /// Только в твёрдое: камера, падающий предмет, столкновения.
    Solid,
    /// Во всё, что игрок может выбрать прицелом, — твёрдое и ещё
    /// факел: он сквозной, но его ставят и снимают. Жидкость и воздух
    /// луч проходит насквозь.
    Pick,
};

/// Можно ли выбрать блок прицелом (см. RayMode::Pick).
bool pickable(u16 blockId);

/// DDA-обход воксельной сетки (Amanatides & Woo, 1987).
/// Возвращает первое попадание в блок (какой считается — `mode`)
/// или miss.
RayHit raycastVoxels(world::VoxelWorld& world,
                     const glm::vec3& origin,
                     const glm::vec3& dir,
                     f32 maxDist,
                     RayMode mode = RayMode::Solid);

/// Луч против коробки `lo`..`hi` (метод плит): расстояние входа, от 0
/// (начало внутри) до `maxDist`, или −1 — мимо или дальше.
f32 rayBox(const glm::vec3& origin, const glm::vec3& dir,
           const glm::vec3& lo, const glm::vec3& hi, f32 maxDist);

/// Как далеко позади точки `pivot` (по направлению `back`) встанет
/// камера от третьего лица, если хочет на `want`: упёрлась в твёрдое —
/// на 0.35 м перед ним, но не ближе 0.6 м к точке. Одно правило для
/// камеры и для прицела: луч прицела идёт из той же камеры. Камера
/// отходит от стены плавно (render::Camera::followTarget), и прицел
/// берёт её настоящую стрелу, если потребитель её знает; это правило —
/// когда её нет.
f32 cameraBoom(world::VoxelWorld& world, const glm::vec3& pivot,
               const glm::vec3& back, f32 want);

} // namespace physics
