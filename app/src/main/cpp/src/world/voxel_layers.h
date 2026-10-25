/**
 * @file voxel_layers.h
 * @brief Мир: воксели чанка по слоям — палитра слоя вместо сырых u16.
 */
#pragma once
#include "../core/types.h"
#include <array>
#include <memory>

namespace world {

/// Воксели чанка по слоям высоты: слой — 32 × 32 = 1024 вокселя.
///
/// Сырые u16 на воксель — 256 КБ на чанк, а слой почти всегда прост:
/// выше рельефа — один воздух, глубже — один камень, у поверхности —
/// три-четыре блока. Замер 16 октября 2026 (генерация игры, 256 чанков,
/// 4 зерна): 58 % слоёв — один блок, больше 22 блоков в слое нет;
/// оценка — 17 КБ на чанк вместо 256 КБ, готовое хранилище (1104 чанка,
/// 6 зёрен) — 13,8 КБ (ROADMAP «Глубокая оптимизация памяти»). Поэтому
/// слой хранится:
///   - одним номером блока, если он весь из одного (bits = 0);
///   - палитрой своих блоков и номерами в ней по 1, 2, 4 или 8 бит;
///   - сырыми u16 (bits = 16), если блоков в слое больше 256.
/// Чтение — за постоянное время. Запись при нужде расширяет слой (блок
/// не помещается в палитру); сужает слой только сжатие — assign() и
/// compact(): блок, который ушёл из слоя, остаётся в палитре до него.
///
/// Потоков класс не знает: доступ — под Chunk::voxelMutex, как и к
/// прежнему массиву. Запись может переложить слой в новый буфер, и
/// читатель без замка прочёл бы освобождённую память.
class VoxelLayers {
public:
    static constexpr i32 SIDE   = 32;           ///< world::CHUNK_SIZE
    static constexpr i32 HEIGHT = 128;          ///< world::CHUNK_SIZE_Y
    static constexpr i32 LAYER  = SIDE * SIDE;  ///< вокселей в слое
    static constexpr i32 VOLUME = LAYER * HEIGHT;

    /// Весь чанк — блок 0 (воздух), кучи нет.
    VoxelLayers() = default;
    VoxelLayers(const VoxelLayers&) = delete;
    VoxelLayers& operator=(const VoxelLayers&) = delete;

    /// Блок по индексу world::chunkIndex: слой — index / LAYER.
    u16 get(i32 index) const {
        const Layer& l = layers_[(u32)index >> 10];
        if (l.bits == 0) return l.uniform;
        const u16* d = l.data.get();
        const u32 i = (u32)index & (u32)(LAYER - 1);
        if (l.bits == 16) return d[i];
        // Номера — в 16-битных словах за палитрой: 1, 2, 4 и 8 делят 16,
        // и номер не переходит через край слова.
        const u32 cap = 1u << l.bits;
        const u32 pos = i * l.bits;
        return d[(d[cap + (pos >> 4)] >> (pos & 15u)) & (cap - 1u)];
    }

    /// Записать блок; слой расширяется, если блоку нет места в палитре.
    void set(i32 index, u16 id);

    /// Сжать из сырого массива: каждый слой — в самый узкий формат.
    void assign(const u16* raw);
    /// Развернуть в сырой массив из VOLUME значений.
    void unpack(u16* out) const;
    /// Сузить каждый слой до самого узкого формата.
    void compact();
    /// Весь чанк — один блок; куча отпускается.
    void clear(u16 id = 0);

    /// Байт в куче: палитры и номера смешанных слоёв.
    usize heapBytes() const;
    /// Формат слоя y: 0 (один блок), 1, 2, 4, 8 или 16 бит.
    u8 bitsOf(i32 y) const { return layers_[(usize)y].bits; }
    /// Блоков в палитре слоя y (у однородного — 1).
    u16 paletteSize(i32 y) const;

    /// Может ли в слое y стоять блок, для которого pred(id) — правда:
    /// смотрит палитру слоя, а не его 1024 вокселя. Блок, ушедший из
    /// слоя, остаётся в палитре до сжатия, поэтому «да» — повод
    /// посмотреть слой, а «нет» — точно нет. У слоя сырыми u16 палитры
    /// нет — он перебирается целиком.
    template <class Pred>
    bool layerMayHold(i32 y, Pred&& pred) const {
        const Layer& l = layers_[(usize)y];
        if (l.bits == 0) return pred(l.uniform);
        const u16* d = l.data.get();
        const u32 n = l.bits == 16 ? (u32)LAYER : (u32)l.count;
        for (u32 i = 0; i < n; ++i)
            if (pred(d[i])) return true;
        return false;
    }
    /// Блок слоя y, если слой однородный: тогда true и id в out.
    bool uniformLayer(i32 y, u16& out) const {
        const Layer& l = layers_[(usize)y];
        if (l.bits != 0) return false;
        out = l.uniform;
        return true;
    }

private:
    struct Layer {
        /// bits 1..8: палитра на (1 << bits) блоков, за ней номера —
        /// LAYER * bits / 16 слов; bits 16 — сами блоки, LAYER штук;
        /// bits 0 — пусто.
        std::unique_ptr<u16[]> data;
        u16 uniform = 0;   ///< блок слоя при bits 0
        u16 count = 0;     ///< занято в палитре
        u8  bits = 0;
    };

    /// Слой из 1024 значений — в самый узкий формат.
    static void pack(Layer& l, const u16* vals);
    /// Слой — в 1024 значения.
    static void unpackLayer(const Layer& l, u16* out);

    std::array<Layer, HEIGHT> layers_{};
};

} // namespace world
