/**
 * @file flora_batch.cpp
 * @brief Рендер: сборка кадра растений — экземпляры по мешам, без видеокарты.
 */
#include "flora_batch.h"
#include "../world/chunk.h"
#include "flora_catalog.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace render {

using world::FloraClass;
using world::FloraInstance;

FloraQuality floraQuality(config::VegetationQuality v, config::ObjectDetail d, i32 lodDistance,
                          bool far, bool shadowFull) {
    using config::VegetationQuality;
    FloraQuality q;
    constexpr u32 MED = (u32)FloraClass::Medium, SMALL = (u32)FloraClass::Small;
    switch (v) {
        case VegetationQuality::High:
            break;
        case VegetationQuality::Medium:
            q.range[MED] = 0.8f;  q.range[SMALL] = 0.75f;
            q.density[SMALL] = 0.7f;
            break;
        case VegetationQuality::Low:
            q.range[MED] = 0.6f;  q.range[SMALL] = 0.5f;
            q.density[MED] = 0.75f; q.density[SMALL] = 0.4f;
            break;
        case VegetationQuality::Off:
        default:
            q.range[MED] = 0.f;   q.range[SMALL] = 0.f;
            q.density[MED] = 0.f; q.density[SMALL] = 0.f;
            break;
    }
    // Где кончается полная детальность — ползунок «Полная детальность
    // до» (GraphicsSettings::lodDistance); при LOD_DISTANCE_BASE ступени
    // стоят, где стояли. Full — без ступеней. «Низко» — прежняя близкая
    // дальность: половина LOD_DISTANCE_BASE, не дальше ползунка. Её
    // ставит и ступень лестницы автонастройки (Р15), и дальний ползунок
    // не мешает стражу 30 кадров снять цену растений вдали.
    const f32 dist = (f32)std::clamp(lodDistance, config::LOD_DISTANCE_MIN,
                                     config::LOD_DISTANCE_MAX) /
                     (f32)config::LOD_DISTANCE_BASE;
    q.lodScale = d == config::ObjectDetail::Low  ? 0.5f * std::min(dist, 1.f)
               : d == config::ObjectDetail::Full ? FloraQuality::LOD_OFF
                                                 : dist;
    // «Растительность дальше»: край подлеска и мелочи отодвигается, но
    // не у выключенной растительности — нуль остаётся нулём. Деревья —
    // и так до тумана. Порядок дальностей классов (деревья ≥ подлесок ≥
    // мелочь) сохраняется: множитель один на оба класса.
    if (far) {
        q.range[MED]   *= config::FLORA_FAR_SCALE;
        q.range[SMALL] *= config::FLORA_FAR_SCALE;
    }
    q.shadowSameLod = shadowFull;
    return q;
}

void FloraBatch::begin(const glm::vec3& camera, const FloraQuality& q) {
    camera_ = camera;
    quality_ = q;
    shadow_ = false;
    ortho_ = false;
    pending_.clear();
}

void FloraBatch::beginShadow(const glm::vec3& camera, f32 range, const FloraQuality& q) {
    begin(camera, q);
    shadow_ = true;
    shadowRange_ = range;
}

void FloraBatch::beginOrtho(f32 pixelsPerBlock) {
    camera_ = glm::vec3(0.f);
    quality_ = FloraQuality{};
    shadow_ = false;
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
    const world::FloraKindDef& kind = world::floraKinds().get(f.kind);
    if (!kind.onTrunk) {
        const f32 vs = kind.voxelSize;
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
    f32 px = world::floraKinds().get(k).voxelSize * pixelsPerBlock;
    u32 lod = 0;
    while (lod + 1 < FLORA_LODS && px < ORTHO_MIN_VOXEL_PX) { px *= 2.f; ++lod; }
    return lod;
}

void FloraBatch::addChunk(const glm::vec3& origin, const std::vector<FloraInstance>& list,
                          const std::vector<world::CornerLight>* light) {
    const bool lit = light && light->size() == list.size();
    constexpr f32 CH = (f32)world::CHUNK_SIZE;
    // До ближней точки чанка: дальше дальности класса — весь класс
    // чанка мимо, и все следующие тоже (в чанке записи лежат по
    // классам, и дальность у следующего класса только короче).
    const f32 ex = std::max(std::max(origin.x - camera_.x, camera_.x - (origin.x + CH)), 0.f);
    const f32 ez = std::max(std::max(origin.z - camera_.z, camera_.z - (origin.z + CH)), 0.f);
    const f32 nearest = std::sqrt(ex * ex + ez * ez);
    const world::FloraKinds& kinds = world::floraKinds();
    const u32 models = kinds.modelCount();

    const u32 cap = ortho_ ? ORTHO_MAX_INSTANCES : MAX_INSTANCES;

    for (usize i = 0; i < list.size(); ++i) {
        const FloraInstance& f = list[i];
        const world::FloraKindDef& kind = kinds.get(f.kind);
        const FloraClass cls = kind.cls;
        const u32 ci = (u32)cls;
        const FloraRange& R = FLORA_RANGES[ci];
        // Дальность класса с поправкой качества; у карты теней — ещё и
        // не дальше самих теней. Мелочь в карту теней не идёт вовсе.
        f32 visible = ortho_ ? R.visible : R.visible * quality_.range[ci];
        if (shadow_) visible = cls == FloraClass::Small ? 0.f : std::min(visible, shadowRange_);
        // Классы идут по порядку, и дальность у следующего не длиннее:
        // качество укорачивает подлесок и мелочь, а деревья не трогает
        // (floraQuality), так что порядок дальностей сохраняется.
        if (!ortho_ && nearest > visible) break;
        if (pending_.size() >= cap) return;
        // Прореживание — по месту: одно и то же растение либо есть
        // всегда, либо нет никогда, и трава не мерцает.
        if (!ortho_ && quality_.density[ci] < 1.f) {
            u32 h = ((u32)f.lx * 73856093u) ^ ((u32)f.lz * 19349663u) ^ ((u32)f.y * 83492791u) ^
                    ((u32)(i32)std::floor(origin.x) * 2654435761u) ^
                    ((u32)(i32)std::floor(origin.z) * 40503u);
            h ^= h >> 15; h *= 0x2c1b3c6du; h ^= h >> 12;
            if ((f32)(h & 0xFFFFu) >= quality_.density[ci] * 65536.f) continue;
        }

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
            if (d > visible) continue;
            const f32 ls = quality_.lodScale;
            lod = d < R.lod1 * ls ? 0u : d < R.lod2 * ls ? 1u : d < R.lod3 * ls ? 2u : 3u;
            // Карта теней мельче экрана: ступень грубее почти ничего не
            // теряет. «Полные тени растений» — той же ступенью.
            if (shadow_ && !quality_.shadowSameLod) lod = std::min(lod + 1u, FLORA_LODS - 1u);
            // У границы дальности мелочь вырастает из земли, а не
            // выскакивает: последние восемь блоков размер идёт от нуля.
            if (cls != FloraClass::Tree) scale *= std::clamp((visible - d) * 0.125f, 0.f, 1.f);
        }
        if (scale < 0.02f) continue;

        // Поворот — четверть оборота, у всех: повёрнутая вкось модель
        // ложится вокселями поперёк сетки мира. Раньше так поворачивали
        // одни деревья, а трава и камни — на любой угол.
        const u32 yaw = (u32)world::floraQuarter(f) << 6;
        const u32 sc = (u32)std::lround(std::clamp(scale / FLORA_MAX_SCALE, 0.f, 1.f) * 255.f);
        const u32 sway = (u32)std::lround(kind.sway * 255.f);
        // Оттенок ±8% — по месту: два соседних куста не близнецы.
        const u32 h = (u32)f.offset * 31u + (u32)f.yaw * 17u + (u32)f.lx * 7u + (u32)f.lz * 13u;
        const u32 tone = 77u + h % 101u;

        Pending p;
        p.key = lod * models + kinds.modelIndex(f);
        p.inst.pos = base;
        p.inst.params = yaw | (sc << 8) | (sway << 16) | (tone << 24);
        p.inst.light  = lit ? (*light)[i] : 0u;
        pending_.push_back(p);
    }
}

void FloraBatch::finish(const std::vector<u32>* meshQuads) {
    const u32 models = world::floraKinds().modelCount();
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
