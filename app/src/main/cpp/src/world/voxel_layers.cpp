/**
 * @file voxel_layers.cpp
 * @brief Мир: воксели чанка по слоям — палитра слоя вместо сырых u16.
 */
#include "../core/det_math.h"
STRICT_FP_BEGIN
#include "voxel_layers.h"
#include <cstring>
#include <memory>

namespace world {

namespace {

/// Номер в палитре на 2, 4, 16 или 256 блоков: сколько бит на воксель.
u8 bitsFor(u32 distinct) {
    return distinct <= 2 ? 1 : distinct <= 4 ? 2 : distinct <= 16 ? 4 : 8;
}

} // namespace

void VoxelLayers::pack(Layer& l, const u16* vals) {
    // Один блок на весь слой — самый частый случай: воздух над рельефом,
    // камень под ним.
    bool same = true;
    for (i32 i = 1; i < LAYER && same; ++i) same = vals[i] == vals[0];
    if (same) {
        l.data.reset();
        l.uniform = vals[0];
        l.count = 1;
        l.bits = 0;
        return;
    }

    // Палитра — в порядке первого появления, номер каждого вокселя —
    // сразу: второй проход по палитре не нужен. Соседние воксели слоя
    // почти всегда одного блока — прошлый найденный проверяется первым.
    u16 pal[256];
    u8  idx[LAYER];
    u32 n = 0, last = 0;
    bool raw = false;
    for (i32 i = 0; i < LAYER; ++i) {
        const u16 v = vals[i];
        u32 k = last;
        if (n == 0 || pal[k] != v) {
            for (k = 0; k < n && pal[k] != v; ++k) {}
            if (k == n) {
                if (n == 256) { raw = true; break; }
                pal[n++] = v;
            }
            last = k;
        }
        idx[i] = (u8)k;
    }
    if (raw) {
        // Больше 256 блоков в слое: так генерация не строит, но игрок
        // может — тогда слой как прежде, сырыми u16.
        l.data = std::make_unique<u16[]>((usize)LAYER);
        std::memcpy(l.data.get(), vals, (usize)LAYER * sizeof(u16));
        l.uniform = 0;
        l.count = 0;
        l.bits = 16;
        return;
    }

    const u8 bits = bitsFor(n);
    const u32 cap = 1u << bits;
    l.data = std::make_unique<u16[]>(cap + (usize)LAYER * bits / 16);   // нулями
    u16* d = l.data.get();
    std::memcpy(d, pal, n * sizeof(u16));
    for (i32 i = 0; i < LAYER; ++i) {
        const u32 pos = (u32)i * bits;
        d[cap + (pos >> 4)] |= (u16)((u32)idx[i] << (pos & 15u));
    }
    l.uniform = 0;
    l.count = (u16)n;
    l.bits = bits;
}

void VoxelLayers::unpackLayer(const Layer& l, u16* out) {
    if (l.bits == 0) {
        for (i32 i = 0; i < LAYER; ++i) out[i] = l.uniform;
        return;
    }
    const u16* d = l.data.get();
    if (l.bits == 16) {
        std::memcpy(out, d, (usize)LAYER * sizeof(u16));
        return;
    }
    const u32 cap = 1u << l.bits;
    for (i32 i = 0; i < LAYER; ++i) {
        const u32 pos = (u32)i * l.bits;
        out[i] = d[(d[cap + (pos >> 4)] >> (pos & 15u)) & (cap - 1u)];
    }
}

void VoxelLayers::set(i32 index, u16 id) {
    Layer& l = layers_[(u32)index >> 10];
    const u32 i = (u32)index & (u32)(LAYER - 1);
    if (l.bits == 0) {
        if (l.uniform == id) return;
        // Второй блок в однородном слое — палитра на два, все номера 0.
        l.data = std::make_unique<u16[]>(2 + (usize)LAYER / 16);
        l.data[0] = l.uniform;
        l.count = 1;
        l.bits = 1;
    }
    u16* d = l.data.get();
    if (l.bits == 16) {
        d[i] = id;
        return;
    }
    const u32 cap = 1u << l.bits;
    u32 k = 0;
    while (k < l.count && d[k] != id) ++k;
    if (k == l.count) {
        if (l.count == cap) {
            // Палитра полна: слой — заново, сжатием, уже с новым блоком.
            // Заодно уходят блоки, которых в слое больше нет.
            u16 vals[LAYER];
            unpackLayer(l, vals);
            vals[i] = id;
            pack(l, vals);
            return;
        }
        d[l.count++] = id;
    }
    const u32 pos = i * l.bits;
    const u32 shift = pos & 15u;
    u16& word = d[cap + (pos >> 4)];
    word = (u16)((word & ~((cap - 1u) << shift)) | (k << shift));
}

void VoxelLayers::assign(const u16* raw) {
    for (i32 y = 0; y < HEIGHT; ++y) pack(layers_[(usize)y], raw + (usize)y * LAYER);
}

void VoxelLayers::unpack(u16* out) const {
    for (i32 y = 0; y < HEIGHT; ++y) unpackLayer(layers_[(usize)y], out + (usize)y * LAYER);
}

void VoxelLayers::compact() {
    u16 vals[LAYER];
    for (Layer& l : layers_) {
        if (l.bits == 0) continue;
        unpackLayer(l, vals);
        pack(l, vals);
    }
}

void VoxelLayers::clear(u16 id) {
    for (Layer& l : layers_) {
        l.data.reset();
        l.uniform = id;
        l.count = 1;
        l.bits = 0;
    }
}

usize VoxelLayers::heapBytes() const {
    usize n = 0;
    for (const Layer& l : layers_) {
        if (l.bits == 0) continue;
        n += l.bits == 16 ? (usize)LAYER * sizeof(u16)
                          : ((1u << l.bits) + (usize)LAYER * l.bits / 16) * sizeof(u16);
    }
    return n;
}

u16 VoxelLayers::paletteSize(i32 y) const {
    const Layer& l = layers_[(usize)y];
    return l.bits == 0 ? 1 : l.count;
}

} // namespace world
