/**
 * @file flora_catalog.h
 * @brief Рендер: модели растений и мелких вещей — что движку дают снаружи.
 *
 * Сами модели строит потребитель движка (у Galdhold —
 * render/flora_models.h): движок знает только, сколько их
 * (world::FloraKinds), как их нумеровать и где взять меши. Здесь —
 * то, через что он их получает.
 */
#pragma once
#include "../core/types.h"
#include "../world/flora_kinds.h"
#include "voxel_model.h"
#include <vector>

namespace render {

/// Ступени детальности: воксель своего размера, вдвое, вчетверо и
/// вовосьмеро крупнее. Ближние растения — первая, лес у горизонта —
/// последняя (её видят только деревья: мелочь так далеко не рисуется).
constexpr u32 FLORA_LODS = 4;

/// Модели растений, заданные потребителем.
struct FloraModelSet {
    /// Все меши: номер модели (world::FloraKinds::modelIndex) *
    /// FLORA_LODS + ступень.
    std::vector<VoxelMesh> (*buildMeshes)() = nullptr;
    /// Полуширина модели первой ступени, в блоках: докуда она достаёт
    /// от оси по X и Z при любой четверти поворота.
    f32 (*halfWidth)(world::FloraKind k, u8 variant, u8 size) = nullptr;
};

/// Задать модели. Звать на старте, до первого рендера растений.
void setFloraModels(const FloraModelSet& set);
const FloraModelSet& floraModels();

/// Все меши моделей; пусто, если модели не заданы.
std::vector<VoxelMesh> buildFloraMeshes();
/// Полуширина модели; половина блока, если модели не заданы.
f32 floraHalfWidth(world::FloraKind k, u8 variant, u8 size);

/// Габарит модели в её собственных единицах (до размера экземпляра):
/// высота над основанием и радиус от оси, покрывающий любой поворот.
struct FloraExtent { f32 height = 0.f; f32 radius = 0.f; };

/// Габарит первой ступени каждой модели — по мешам из buildFloraMeshes,
/// индекс — номер модели. Первая ступень самая подробная, и её
/// коробка не меньше коробки любой другой.
std::vector<FloraExtent> floraExtents(const std::vector<VoxelMesh>& meshes);

} // namespace render
