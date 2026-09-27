/**
 * @file flora_batch.cpp
 * @brief Рендер: сборка кадра растений — экземпляры по мешам, без видеокарты.
 */
#include "flora_batch.h"
#include "../world/chunk.h"
#include "flora_models.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace render {

using world::FloraClass;
using world::FloraInstance;

void FloraBatch::begin(const glm::vec3& camera) {
    camera_ = camera;
    ortho_ = false;
    pending_.clear();
}

void FloraBatch::beginOrtho(f32 pixelsPerBlock) {
    camera_ = glm::vec3(0.f);
    ortho_ = true;
    orthoPx_ = pixelsPerBlock;
    pending_.clear();
}

glm::vec3 FloraBatch::basePosition(const glm::vec3& origin, const FloraInstance& f) {
    // Дерево стоит ровно на своём стволе — на середине блока.
    //
    // Мелочь сдвинута внутри блока ЦЕЛЫМ числом своих вокселей и не
    // дальше, чем позволяет её ширина: модель не выходит за свой блок.
    // Раньше сдвиг был любой в ±0.4 блока, и пучок травы шириной в
    // блок висел поперёк стыка с соседним. Шире блока (куст, камень)
    // — не сдвигается вовсе: стоит серединой на середине.
    f32 ox = 0.f, oz = 0.f;
    if (!world::floraIsTree(f.kind)) {
        const f32 vs = floraVoxelSize(f.kind);
        const f32 hw = floraHalfWidth(f.kind, f.variant, f.size);
        const i32 room = std::max(0, (i32)std::floor((0.5f - hw) / vs + 1e-4f));
        ox = (f32)std::clamp(world::floraOffVoxX(f), -room, room) * vs;
        oz = (f32)std::clamp(world::floraOffVoxZ(f), -room, room) * vs;
    }
    return { origin.x + (f32)f.lx + 0.5f + ox,
             origin.y + (f32)f.y,
             origin.z + (f32)f.lz + 0.5f + oz };
}

u32 FloraBatch::orthoLod(world::FloraKind k, f32 pixelsPerBlock) {
    f32 px = floraVoxelSize(k) * pixelsPerBlock;
    u32 lod = 0;
    while (lod + 1 < FLORA_LODS && px < ORTHO_MIN_VOXEL_PX) { px *= 2.f; ++lod; }
    return lod;
}

void FloraBatch::addChunk(const glm::vec3& origin, const std::vector<FloraInstance>& list) {
    constexpr f32 CH = (f32)world::CHUNK_SIZE;
    // До ближней точки чанка: дальше дальности класса — весь класс
    // чанка мимо, и все следующие тоже (в чанке записи лежат по
    // классам, и дальность у следующего класса только короче).
    const f32 ex = std::max(std::max(origin.x - camera_.x, camera_.x - (origin.x + CH)), 0.f);
    const f32 ez = std::max(std::max(origin.z - camera_.z, camera_.z - (origin.z + CH)), 0.f);
    const f32 nearest = std::sqrt(ex * ex + ez * ez);
    const u32 models = floraModelCount();

    const u32 cap = ortho_ ? ORTHO_MAX_INSTANCES : MAX_INSTANCES;

    for (const FloraInstance& f : list) {
        const FloraClass cls = world::floraClass(f.kind);
        const FloraRange& R = FLORA_RANGES[(u32)cls];
        if (!ortho_ && nearest > R.visible) break;
        if (pending_.size() >= cap) return;

        const glm::vec3 base = basePosition(origin, f);
        const f32 px = base.x, pz = base.z;

        // Размер экземпляра — единица: растение не тянется, иначе его
        // воксели разойдутся с сеткой. Меньше единицы он бывает только
        // у границы дальности, где мелочь вырастает из земли.
        f32 scale = 1.f;
        u32 lod = 0;
        if (ortho_) {
            lod = orthoLod(f.kind, orthoPx_);
        } else {
            const f32 dx = px - camera_.x, dz = pz - camera_.z;
            const f32 d = std::sqrt(dx * dx + dz * dz);
            if (d > R.visible) continue;
            lod = d < R.lod1 ? 0u : d < R.lod2 ? 1u : d < R.lod3 ? 2u : 3u;
            // У границы дальности мелочь вырастает из земли, а не
            // выскакивает: последние восемь блоков размер идёт от нуля.
            if (cls != FloraClass::Tree) scale *= std::clamp((R.visible - d) * 0.125f, 0.f, 1.f);
        }
        if (scale < 0.02f) continue;

        // Поворот — четверть оборота, у всех: повёрнутая вкось модель
        // ложится вокселями поперёк сетки мира. Раньше так поворачивали
        // одни деревья, а трава и камни — на любой угол.
        const u32 yaw = (u32)world::floraQuarter(f) << 6;
        const u32 sc = (u32)std::lround(std::clamp(scale / FLORA_MAX_SCALE, 0.f, 1.f) * 255.f);
        const u32 sway = (u32)std::lround(floraSway(f.kind) * 255.f);
        // Оттенок ±8% — по месту: два соседних куста не близнецы.
        const u32 h = (u32)f.offset * 31u + (u32)f.yaw * 17u + (u32)f.lx * 7u + (u32)f.lz * 13u;
        const u32 tone = 77u + h % 101u;

        Pending p;
        p.key = lod * models + floraModelIndex(f);
        p.inst.pos = base;
        p.inst.params = yaw | (sc << 8) | (sway << 16) | (tone << 24);
        pending_.push_back(p);
    }
}

void FloraBatch::finish(const std::vector<u32>* meshQuads) {
    const u32 models = floraModelCount();
    const u32 keys = models * FLORA_LODS;
    counts_.assign(keys + 1, 0u);
    for (const Pending& p : pending_) ++counts_[p.key + 1];
    for (u32 k = 0; k < keys; ++k) counts_[k + 1] += counts_[k];

    // Раскладка подсчётом: ключей полторы сотни, экземпляров — тысячи.
    // Ключ идёт ступень за ступенью, поэтому ближние (первая ступень)
    // рисуются раньше дальних, и ранний тест глубины их отбрасывает.
    sorted_.resize(pending_.size());
    cursor_.assign(counts_.begin(), counts_.end() - 1);
    for (const Pending& p : pending_) sorted_[cursor_[p.key]++] = p.inst;

    draws_.clear();
    quads_ = 0;
    for (u32 key = 0; key < keys; ++key) {
        const u32 first = counts_[key], count = counts_[key + 1] - first;
        if (count == 0) continue;
        const u32 lod = key / models, model = key % models;
        const u32 mesh = model * FLORA_LODS + lod;
        const u32 q = meshQuads && mesh < meshQuads->size() ? (*meshQuads)[mesh] : 0u;
        if (meshQuads && q == 0) continue;
        draws_.push_back({ mesh, first, count });
        quads_ += count * q;
    }
}

} // namespace render
