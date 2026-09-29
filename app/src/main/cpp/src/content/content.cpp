/**
 * @file content.cpp
 * @brief VoxelRPG: содержимое игры в реестрах движка.
 */
#include "content.h"
#include "../render/flora_models.h"
#include "../world/block_types.h"

namespace content {

void registerAll() {
    world::registerBlockTypes();
    render::registerFloraContent();
}

} // namespace content
