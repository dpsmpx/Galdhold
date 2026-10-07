/**
 * @file block.cpp
 * @brief Мир: реестр блоков — свойства материала, воздух и «неизвестно».
 */
// Генерация мира одинакова бит в бит на любой платформе (DECISIONS Р2):
// строгая плавающая точка — до всех включений (core/det_math.h).
#include "../core/det_math.h"
STRICT_FP_BEGIN
#include "block.h"
#include "../core/log.h"

namespace world {

BlockRegistry& blocks() {
    static BlockRegistry inst;
    return inst;
}

BlockRegistry::BlockRegistry() {
    // Воздух есть в любом мире: пустота прозрачна, не держит, не
    // светит и не разрушается.
    BlockDef air{};
    air.name = "Air";
    air.isTransparent = 1;
    air.hardness = -1.f;
    defs_[AIR] = air;
}

void BlockRegistry::registerBlock(u16 id, const BlockDef& def) {
    if (id >= MAX_BLOCKS) { LOGE("Block id %u > MAX_BLOCKS", id); return; }
    defs_[id] = def;
    if (id > maxId_) maxId_ = id;
}

void BlockRegistry::setImpact(u16 id, const BlockImpact& impact) {
    if (id >= MAX_BLOCKS) return;
    defs_[id].impact = impact;
}

const BlockDef& BlockRegistry::get(u16 id) const {
    if (id >= MAX_BLOCKS) return defs_[AIR];
    return defs_[id];
}

} // namespace world
