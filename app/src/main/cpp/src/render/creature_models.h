/**
 * @file creature_models.h
 * @brief Рендер: воксельные модели существ — меши частей и их место в кадре.
 */
#pragma once
#include "../core/types.h"
#include "../entity/rig.h"
#include "voxel_model.h"
#include "voxel_model_renderer.h"
#include <glm/glm.hpp>
#include <unordered_map>
#include <utility>
#include <vector>

namespace render {

/// Экземпляры кадра: номер меша и где он стоит.
using ModelInstances = std::vector<std::pair<u32, VoxelModelInstance>>;

/// Меши моделей существ: по мешу на каждую видимую часть оснастки.
///
/// Одинаковые модели — одним мешем: левая и правая нога зверя,
/// голени четырёх ног, руки двуногого одинаковой толщины. Сравнивается
/// содержимое модели (размер и цвет каждого вокселя), а не роль части,
/// поэтому совпадает только то, что и выглядит одинаково.
class CreatureModels {
public:
    static constexpr u32 NONE = 0xFFFFFFFFu;

    /// Модели всех видимых частей оснастки. Та же оснастка второй раз
    /// ничего не добавляет.
    void addRig(const entity::Rig& rig);

    /// Отдельная модель — метка, предмет в руке. Возвращает номер меша.
    u32 addModel(const VoxelModel& m);

    /// Меш `k`-й ВИДИМОЙ части — в том порядке, в каком их выдаёт
    /// entity::resolve. NONE — оснастка не добавлена.
    u32 partMesh(const entity::Rig& rig, u8 visibleIndex) const;

    const std::vector<VoxelMesh>& meshes() const { return meshes_; }
    usize rigCount() const { return parts_.size(); }

private:
    u32 intern(const VoxelModel& m);

    std::vector<VoxelMesh> meshes_;
    std::unordered_map<u64, u32> byContent_;
    std::unordered_map<const entity::Rig*, std::vector<u32>> parts_;
};

/// Существо в кадре: по экземпляру модели на видимую часть.
///
/// Модель части стоит на Y = 0, а оснастка знает середину коробки —
/// экземпляр опускается на полвысоты вдоль оси самой части, и модель
/// встаёт ровно туда, где была коробка. `flash` — доля вспышки урона,
/// 0..1: шейдер ведёт цвет к красному ровно так, как вела коробка.
///
/// `headTo` — куда положить голову и всё, что на ней (уши, рога):
/// nullptr — вместе с телом. От первого лица голову своего тела в кадре
/// не рисуют — камера в ней, — а тень у героя с головой
/// (VoxelModelRenderer::shadowOnly).
void placeCreature(const CreatureModels& models, const entity::Rig& rig,
                   const entity::Pose& pose, const glm::vec3& root, f32 yaw,
                   f32 flash, ModelInstances& out, ModelInstances* headTo = nullptr);

/// Как держат предмет: из осей модели в оси предплечья.
///
/// Модели предметов лежат плашмя, клинком вдоль +X и рукоятью у
/// начала. В руке клинок идёт вниз вдоль предплечья (−Y), плоскостью
/// вбок, и чуть вперёд — так он виден с игровой камеры и не
/// протыкает собственную ногу.
glm::quat holdRotation();

/// Предмет в руке: модель `mesh` (с вокселями `model`) у кисти `grip`.
///
/// Точка хвата — третий воксель от начала модели: там у всех
/// предметов рукоять (у меча навершие, у топора и копья — низ
/// древка). Экземпляр ставится так, чтобы эта точка пришлась в кисть.
///
/// `upright` — модель стоящая, длинной осью вверх (факел): её держат
/// за низ древка, и верх модели идёт туда же, куда у клинка остриё.
void placeHeld(u32 mesh, const VoxelModel& model, const entity::Grip& grip,
               f32 flash, ModelInstances& out, bool upright = false,
               f32 scale = 1.f);

/// Предмет хватом в точке `at`, повёрнутый `rot` целиком — из осей
/// модели в мир, без правила кисти. От первого лица факел держат
/// стоймя, а не вдоль предплечья.
void placeHeldAt(u32 mesh, const VoxelModel& model, const glm::vec3& at, const glm::quat& rot,
                 f32 flash, ModelInstances& out, bool upright = false, f32 scale = 1.f);

/// Где у модели хват, в её собственных координатах меша.
glm::vec3 gripPoint(const VoxelModel& model, bool upright = false);

} // namespace render
