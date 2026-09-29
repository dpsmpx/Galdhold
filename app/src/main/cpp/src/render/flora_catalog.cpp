/**
 * @file flora_catalog.cpp
 * @brief Рендер: модели растений и мелких вещей, заданные потребителем.
 */
#include "flora_catalog.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace render {

namespace {
FloraModelSet gModels{};
}

void setFloraModels(const FloraModelSet& set) { gModels = set; }
const FloraModelSet& floraModels() { return gModels; }

std::vector<VoxelMesh> buildFloraMeshes() {
    return gModels.buildMeshes ? gModels.buildMeshes() : std::vector<VoxelMesh>{};
}

f32 floraHalfWidth(world::FloraKind k, u8 variant, u8 size) {
    return gModels.halfWidth ? gModels.halfWidth(k, variant, size) : 0.5f;
}

std::vector<FloraExtent> floraExtents(const std::vector<VoxelMesh>& meshes) {
    std::vector<FloraExtent> out(world::floraKinds().modelCount());
    for (u32 m = 0; m < (u32)out.size(); ++m) {
        const u32 i = m * FLORA_LODS;
        if (i >= meshes.size()) break;
        const VoxelMesh& mesh = meshes[i];
        const f32 ax = std::max(std::fabs(mesh.boundsMin.x), std::fabs(mesh.boundsMax.x));
        const f32 az = std::max(std::fabs(mesh.boundsMin.z), std::fabs(mesh.boundsMax.z));
        out[m].height = std::max(mesh.boundsMax.y, 0.f);
        out[m].radius = std::sqrt(ax * ax + az * az);
    }
    return out;
}

} // namespace render
