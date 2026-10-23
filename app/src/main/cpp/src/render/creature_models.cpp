/**
 * @file creature_models.cpp
 * @brief Рендер: воксельные модели существ — меши частей и их место в кадре.
 */
#include "creature_models.h"
#include "../entity/part_models.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace render {

namespace {

/// Отпечаток содержимого модели: размер, воксель и цвет каждой клетки.
u64 fingerprint(const VoxelModel& m) {
    u64 h = 1469598103934665603ull;
    auto eat = [&](u64 v) { h = (h ^ v) * 1099511628211ull; };
    eat((u64)(u32)m.sx); eat((u64)(u32)m.sy); eat((u64)(u32)m.sz);
    u32 vs = 0;
    static_assert(sizeof(vs) == sizeof(m.voxelSize));
    std::memcpy(&vs, &m.voxelSize, sizeof(vs));
    eat(vs);
    for (u32 c : m.cells) eat(c);
    return h;
}

glm::vec4 toVec4(const glm::quat& q) { return glm::vec4(q.x, q.y, q.z, q.w); }

} // namespace

u32 CreatureModels::intern(const VoxelModel& m) {
    const u64 key = fingerprint(m);
    const auto it = byContent_.find(key);
    if (it != byContent_.end()) return it->second;
    const u32 id = (u32)meshes_.size();
    meshes_.push_back(meshVoxelModel(m));
    byContent_.emplace(key, id);
    return id;
}

void CreatureModels::addRig(const entity::Rig& rig) {
    if (parts_.count(&rig)) return;
    std::vector<u32> ids;
    for (u8 i = 0; i < rig.count && i < entity::MAX_PARTS; ++i) {
        if (!rig.parts[i].visible) continue;
        ids.push_back(intern(entity::partModel(rig, i)));
    }
    parts_.emplace(&rig, std::move(ids));
}

u32 CreatureModels::addModel(const VoxelModel& m) { return intern(m); }

u32 CreatureModels::partMesh(const entity::Rig& rig, u8 visibleIndex) const {
    const auto it = parts_.find(&rig);
    if (it == parts_.end() || visibleIndex >= it->second.size()) return NONE;
    return it->second[visibleIndex];
}

void placeCreature(const CreatureModels& models, const entity::Rig& rig,
                   const entity::Pose& pose, const glm::vec3& root, f32 yaw,
                   f32 flash, ModelInstances& out, ModelInstances* headTo)
{
    entity::ResolvedPart parts[entity::MAX_PARTS];
    const u8 n = entity::resolve(rig, pose, root, yaw, parts, entity::MAX_PARTS);
    const f32 fl = std::clamp(flash, 0.f, 1.f);
    // Голова и её дети — по номеру ВИДИМОЙ части, как их выдаёт resolve.
    bool onHead[entity::MAX_PARTS]{};
    if (headTo) {
        bool under[entity::MAX_PARTS]{};
        u8 k = 0;
        for (u8 i = 0; i < rig.count && i < entity::MAX_PARTS; ++i) {
            const entity::Part& p = rig.parts[i];
            under[i] = p.role == entity::PartRole::Head ||
                       (p.parent >= 0 && p.parent < (i8)i && under[p.parent]);
            if (p.visible && k < entity::MAX_PARTS) onHead[k++] = under[i];
        }
    }
    for (u8 k = 0; k < n; ++k) {
        const u32 mesh = models.partMesh(rig, k);
        if (mesh == CreatureModels::NONE) continue;
        VoxelModelInstance inst{};
        inst.pos   = parts[k].center -
                     parts[k].rot * glm::vec3(0.f, parts[k].size.y * 0.5f, 0.f);
        inst.scale = 1.f;
        inst.rot   = toVec4(parts[k].rot);
        inst.tintGpu = packInstanceColor(0xFFFFFFFFu);
        inst.flash = fl;
        (onHead[k] ? *headTo : out).push_back({ mesh, inst });
    }
}

/// Насколько стоящая модель в руке поднята от «вперёд» к «вверх».
constexpr f32 UPRIGHT_LIFT = 0.5f;

glm::quat holdRotation() {
    // Клинок (+X модели) — вниз по предплечью, плоскость (Y модели) —
    // вбок; потом наклон вперёд на полрадиана.
    const glm::quat down = glm::angleAxis(-1.5707963f, glm::vec3(0.f, 0.f, 1.f));
    const glm::quat tilt = glm::angleAxis(-0.5f, glm::vec3(1.f, 0.f, 0.f));
    return tilt * down;
}

glm::vec3 gripPoint(const VoxelModel& m, bool upright) {
    const f32 vs = m.voxelSize;
    // Стоящую модель держат за древко на четвёртом вокселе от низа —
    // по оси, посередине.
    if (upright) return { 0.f, (f32)std::min(3, std::max(0, m.sy - 1)) * vs + vs * 0.5f, 0.f };
    const f32 gx = (f32)std::min(2, std::max(0, m.sx - 1)) + 0.5f;
    return { gx * vs - (f32)m.sx * vs * 0.5f, (f32)m.sy * vs * 0.5f, 0.f };
}

void placeHeld(u32 mesh, const VoxelModel& model, const entity::Grip& grip,
               f32 flash, ModelInstances& out, bool upright, f32 scale)
{
    if (!grip.valid || mesh == CreatureModels::NONE) return;
    // Стоящую модель (факел) держат не как клинок: остриё клинка идёт
    // вниз по предплечью, а пламя вниз — это факел, который гасят.
    // В кисти (после holdRotation) ось +Z модели смотрит вперёд и
    // чуть вверх, а −X — вверх по предплечью. Верх стоящей модели
    // кладётся на +Z и поднимается к −X на UPRIGHT_LIFT: факел несут
    // перед собой пламенем вверх.
    const glm::quat lay = upright
        ? glm::angleAxis(-UPRIGHT_LIFT, glm::vec3(0.f, 1.f, 0.f)) *
          glm::angleAxis(1.5707963f, glm::vec3(1.f, 0.f, 0.f))
        : glm::quat(1.f, 0.f, 0.f, 0.f);
    placeHeldAt(mesh, model, grip.pos, grip.rot * holdRotation() * lay, flash, out, upright, scale);
}

void placeHeldAt(u32 mesh, const VoxelModel& model, const glm::vec3& at, const glm::quat& rot,
                 f32 flash, ModelInstances& out, bool upright, f32 scale)
{
    if (mesh == CreatureModels::NONE) return;
    VoxelModelInstance inst{};
    // Великан держит оружие под свою руку: модель та же, крупнее, и
    // хват — в той же точке кисти.
    inst.pos   = at - rot * (gripPoint(model, upright) * scale);
    inst.scale = scale;
    inst.rot   = toVec4(rot);
    inst.tintGpu = packInstanceColor(0xFFFFFFFFu);
    inst.flash = std::clamp(flash, 0.f, 1.f);
    out.push_back({ mesh, inst });
}

} // namespace render
