/**
 * @file lights.cpp
 * @brief Точечные источники света: факелы, фонари, лава, огонь в руке.
 */
#include "lights.h"
#include "../world/block.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace render {

void LightField::scan(world::VoxelWorld& world, const glm::vec3& around,
                      f32 dt)
{
    timer_ += dt;
    const bool moved = glm::length(around - lastScan_) > RESCAN_MOVE;
    if (scanned_ && !moved && timer_ < RESCAN_SEC) return;
    timer_ = 0.f;
    lastScan_ = around;
    scanned_ = true;

    blocks_.clear();

    const i32 cx = (i32)std::floor(around.x);
    const i32 cy = (i32)std::floor(around.y);
    const i32 cz = (i32)std::floor(around.z);

    // Курсор, а не getVoxel на каждый блок: перебор идёт по соседним
    // клеткам, то есть почти всегда по одному и тому же чанку, и
    // поиск чанка с двумя захватами замков здесь — основная цена.
    world::VoxelReader rd(world);

    const i32 y0 = std::max(0, cy - SCAN_RADIUS_Y);
    const i32 y1 = std::min(world::CHUNK_SIZE_Y - 1, cy + SCAN_RADIUS_Y);

    for (i32 y = y0; y <= y1; ++y)
        for (i32 z = cz - SCAN_RADIUS_XZ; z <= cz + SCAN_RADIUS_XZ; ++z)
            for (i32 x = cx - SCAN_RADIUS_XZ; x <= cx + SCAN_RADIUS_XZ; ++x) {
                const u16 b = rd.at(x, y, z);
                if (b == world::AIR || b == world::UNKNOWN) continue;
                const PointLight l = lightOfBlock(b, { x, y, z });
                if (l.power > 0.f) blocks_.push_back(l);
            }
}

namespace {

/// Отрезок от a до b идёт только по клеткам, что пропускают свет.
/// Обход клеток — по порядку пересечения граней (Amanatides — Woo):
/// клетку не пропустить и по диагонали. Клетки a и b не проверяются:
/// источник стоит в своей (фонарь — блок), модель — в своей.
/// Невыгруженное (UNKNOWN) свет пропускает.
bool clearPath(world::VoxelReader& rd, const glm::vec3& a, const glm::vec3& b) {
    glm::ivec3 c = glm::ivec3(glm::floor(a));
    const glm::ivec3 end = glm::ivec3(glm::floor(b));
    const glm::vec3 d = b - a;
    glm::ivec3 step{ 0 };
    glm::vec3 tMax{ 2.f }, tDelta{ 2.f };
    for (int k = 0; k < 3; ++k) {
        if (d[k] > 0.f) {
            step[k] = 1;
            tDelta[k] = 1.f / d[k];
            tMax[k] = ((f32)c[k] + 1.f - a[k]) * tDelta[k];
        } else if (d[k] < 0.f) {
            step[k] = -1;
            tDelta[k] = -1.f / d[k];
            tMax[k] = (a[k] - (f32)c[k]) * tDelta[k];
        }
    }
    const world::BlockRegistry& reg = world::blocks();
    // Источник светит не дальше 16 блоков: клеток на пути — меньше 64.
    for (int i = 0; i < 64; ++i) {
        const int k = tMax.x < tMax.y ? (tMax.x < tMax.z ? 0 : 2) : (tMax.y < tMax.z ? 1 : 2);
        if (tMax[k] > 1.f) return true;   // дошли до b
        c[k] += step[k];
        tMax[k] += tDelta[k];
        if (c == end) return true;
        const u16 id = rd.at(c.x, c.y, c.z);
        if (id != world::AIR && id != world::UNKNOWN && reg.get(id).blocksLight()) return false;
    }
    return true;
}

} // namespace

u32 ModelLighting::seen(const glm::vec3& p) const {
    if (!world || !lights || count == 0) return ~0u;
    world::VoxelReader rd(*world);
    u32 mask = 0;
    for (u32 i = 0; i < count && i < 32; ++i) {
        const PointLight& l = lights[i];
        const glm::vec3 d = l.pos - p;
        // Не достаёт — и бит не нужен: шейдер всё равно отбросит.
        if (glm::dot(d, d) >= l.radius * l.radius) continue;
        if (clearPath(rd, l.pos, p)) mask |= 1u << i;
    }
    return mask;
}

void LightField::addTransient(const PointLight& l) {
    if (l.power <= 0.f) return;
    (l.inMesh ? fixed_ : transient_).push_back(l);
}

u32 LightField::nearest(const glm::vec3& to, PointLight* out, u32 maxOut) const {
    if (!out || maxOut == 0) return 0;

    // Подвижные огни идут первыми и всегда: факел в руке не должен
    // выбиваться из списка стеной факелов в двух шагах позади. И
    // террейн берёт из списка только их (carriedIn): свет блоков у
    // него — в сетке.
    u32 n = 0;
    for (const PointLight& l : transient_) {
        if (n >= maxOut) return n;
        out[n++] = l;
    }

    // Блоки — по расстоянию до точки, ближние вперёд. Частичной
    // сортировкой: полная сортировка сотни светильников ради восьми
    // ближних — работа впустую.
    // Огонь мира — с ними же: он стоит на месте, как светильник.
    struct Scored { f32 d2; const PointLight* l; };
    std::vector<Scored> scored;
    scored.reserve(blocks_.size() + fixed_.size());
    for (const std::vector<PointLight>* list : { &blocks_, &fixed_ })
        for (const PointLight& l : *list) {
            const glm::vec3 d = l.pos - to;
            scored.push_back({ glm::dot(d, d), &l });
        }
    const usize take = std::min<usize>(scored.size(), maxOut - n);
    std::partial_sort(scored.begin(), scored.begin() + (std::ptrdiff_t)take, scored.end(),
                      [](const Scored& a, const Scored& b) { return a.d2 < b.d2; });
    for (usize i = 0; i < take; ++i) out[n++] = *scored[i].l;
    return n;
}

} // namespace render
