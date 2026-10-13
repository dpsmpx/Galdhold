/**
 * @file raycast.cpp
 * @brief Физика: AABB-коллизия с вокселями, raycast, контроллер персонажа.
 */
#include "raycast.h"
#include "../world/block.h"
#include <algorithm>
#include <cmath>

namespace physics {

bool pickable(u16 blockId) {
    if (blockId == world::AIR || blockId == world::UNKNOWN) return false;
    const world::BlockDef& d = world::blocks().get(blockId);
    if (d.isLiquid()) return false;
    return d.isSolid || d.hardness >= 0.f;
}

RayHit raycastVoxels(world::VoxelWorld& world,
                     const glm::vec3& origin,
                     const glm::vec3& dir,
                     f32 maxDist,
                     RayMode mode)
{
    RayHit hit;

    const f32 dirLen = glm::length(dir);
    if (dirLen < 1e-6f) return hit;
    const glm::vec3 d = dir / dirLen;

    i32 x = (i32)std::floor(origin.x);
    i32 y = (i32)std::floor(origin.y);
    i32 z = (i32)std::floor(origin.z);

    const i32 stepX = (d.x > 0.f) - (d.x < 0.f);
    const i32 stepY = (d.y > 0.f) - (d.y < 0.f);
    const i32 stepZ = (d.z > 0.f) - (d.z < 0.f);

    constexpr f32 INF = 1e30f;
    f32 tMaxX = (stepX != 0)
        ? ((f32)(x + (stepX > 0 ? 1 : 0)) - origin.x) / d.x
        : INF;
    f32 tMaxY = (stepY != 0)
        ? ((f32)(y + (stepY > 0 ? 1 : 0)) - origin.y) / d.y
        : INF;
    f32 tMaxZ = (stepZ != 0)
        ? ((f32)(z + (stepZ > 0 ? 1 : 0)) - origin.z) / d.z
        : INF;

    const f32 tDeltaX = (stepX != 0) ? std::abs(1.f / d.x) : INF;
    const f32 tDeltaY = (stepY != 0) ? std::abs(1.f / d.y) : INF;
    const f32 tDeltaZ = (stepZ != 0) ? std::abs(1.f / d.z) : INF;

    glm::ivec3 normal{0, 0, 0};
    f32 t = 0.f;

    // Начальный воксель: если игрок внутри блока — вернуть его.
    // Луч идёт по соседним клеткам, то есть почти всегда по одному
    // чанку: читаем через курсор, а не ищем чанк на каждый шаг.
    auto& reg = world::blocks();
    auto stops = [&](u16 b) {
        return mode == RayMode::Pick ? pickable(b) : reg.isSolid(b);
    };
    world::VoxelReader rd(world);
    u16 b0 = rd.at(x, y, z);
    if (stops(b0)) {
        hit.hit = true;
        hit.block = { x, y, z };
        hit.distance = 0.f;
        hit.blockType = b0;
        return hit;
    }

    constexpr i32 MAX_STEPS = 512;
    for (i32 i = 0; i < MAX_STEPS; ++i) {
        if (tMaxX < tMaxY) {
            if (tMaxX < tMaxZ) {
                x += stepX; t = tMaxX; tMaxX += tDeltaX; normal = { -stepX, 0, 0 };
            } else {
                z += stepZ; t = tMaxZ; tMaxZ += tDeltaZ; normal = { 0, 0, -stepZ };
            }
        } else {
            if (tMaxY < tMaxZ) {
                y += stepY; t = tMaxY; tMaxY += tDeltaY; normal = { 0, -stepY, 0 };
            } else {
                z += stepZ; t = tMaxZ; tMaxZ += tDeltaZ; normal = { 0, 0, -stepZ };
            }
        }

        if (t > maxDist) break;

        u16 b = rd.at(x, y, z);
        if (stops(b)) {
            hit.hit = true;
            hit.block = { x, y, z };
            hit.normal = normal;
            hit.distance = t;
            hit.blockType = b;
            return hit;
        }
    }

    return hit;
}

f32 cameraBoom(world::VoxelWorld& world, const glm::vec3& pivot,
               const glm::vec3& back, f32 want) {
    const RayHit hit = raycastVoxels(world, pivot, back, want);
    return hit.hit ? std::max(0.6f, hit.distance - 0.35f) : want;
}

f32 rayBox(const glm::vec3& origin, const glm::vec3& dir,
           const glm::vec3& lo, const glm::vec3& hi, f32 maxDist) {
    f32 t0 = 0.f, t1 = maxDist;
    for (int a = 0; a < 3; ++a) {
        if (std::fabs(dir[a]) < 1e-8f) {
            if (origin[a] < lo[a] || origin[a] > hi[a]) return -1.f;
            continue;
        }
        const f32 inv = 1.f / dir[a];
        f32 n = (lo[a] - origin[a]) * inv, f = (hi[a] - origin[a]) * inv;
        if (n > f) std::swap(n, f);
        t0 = std::max(t0, n);
        t1 = std::min(t1, f);
        if (t0 > t1) return -1.f;
    }
    return t0;
}

} // namespace physics
