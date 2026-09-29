/**
 * @file flora_kinds.cpp
 * @brief Мир: реестр видов растений и мелких моделей в чанке.
 */
#include "flora_kinds.h"

namespace world {

FloraKinds& floraKinds() {
    static FloraKinds inst;
    return inst;
}

void FloraKinds::set(FloraKind k, const FloraKindDef& d) {
    const u32 i = (u8)k;
    defs_[i] = d;
    if (i + 1 > count_) count_ = i + 1;
    // Номера моделей идут подряд по видам: пересчитываем начала.
    for (u32 j = 0; j < count_; ++j)
        first_[j + 1] = first_[j] + (u32)defs_[j].variants * defs_[j].sizes;
}

} // namespace world
