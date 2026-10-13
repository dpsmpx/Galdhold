/**
 * @file chunk_manager.h
 * @brief Мир Galdhold: воксельный мир движка над рельефом игры.
 */
#pragma once
#include "voxel_world.h"
#include "block_types.h"
#include "flora_types.h"
#include "terrain.h"
#include "features.h"
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace world {

/// Источник мира Galdhold: рельеф, биомы, реки, постройки и растения
/// из зерна.
class TerrainSource final : public WorldSource {
public:
    explicit TerrainSource(u64 seed) : seed_(seed), gen_(seed) {}

    u64  seed() const override { return seed_; }
    void generate(Chunk& c) const override;
    void models(const Chunk& c, const ChunkNeighbors& nb,
                std::vector<FloraInstance>& out) const override;
    i32  surfaceHeight(i32 wx, i32 wz) const override { return gen_.surfaceHeight(wx, wz); }
    u16  boundaryBlock() const override { return BEDROCK; }
    void prefetch(const glm::vec3& focus, i32 viewDistance,
                  std::vector<std::function<void()>>& tasks) override;

    const TerrainGenerator& generator() const { return gen_; }

private:
    u64 seed_;
    TerrainGenerator gen_;

    /// Плитки гидросети — заранее, в фоне.
    ///
    /// Плитка водосборов стоит десятки миллисекунд на хосте и сотни на
    /// телефоне, и считается один раз на две тысячи блоков пути. Если
    /// ждать, пока её спросит генерация первого чанка, все рабочие
    /// потоки встанут на ней разом — ровно тогда, когда игрок видит
    /// край мира. Поэтому плитки, к которым игрок подходит, заказываются
    /// заранее, пока до их чанков ещё сотни блоков.
    ///
    /// Уже заказанные плитки. Трогает только prefetch(), то есть
    /// главный поток.
    std::vector<std::pair<i32, i32>> hydroRequested_;
    i32 hydroCheckedCx_ = 0x7FFFFFFF, hydroCheckedCz_ = 0x7FFFFFFF;
};

/// Мир Galdhold: воксельный мир движка, наполняемый TerrainSource.
class ChunkManager : public VoxelWorld {
public:
    explicit ChunkManager(u64 seed, i32 viewDistance = 8);
    /// Вне заголовка нарочно: деструктор — ключевая функция класса, и
    /// таблица виртуальных функций вместе со сведениями о типе
    /// создаётся только в chunk_manager.cpp. Иначе её строил бы каждый
    /// включивший, в том числе тесты, собранные с RTTI, — и ссылался бы
    /// на сведения о типе VoxelWorld, которых в сборке без RTTI нет.
    ~ChunkManager() override;

    const TerrainGenerator& generator() const {
        return static_cast<const TerrainSource&>(source()).generator();
    }

    /// Куст на луче (решение автора 13 октября 2026: ветки с куста —
    /// рукой). Куст — модель без блока, и луч по блокам его не видит: он
    /// ищется в записях растений загруженных чанков, по коробке модели.
    /// Ближайший не дальше maxDist; cell — блок, в котором он стоит,
    /// dist — до входа луча в коробку. `dir` — единичный.
    bool bushOnRay(const glm::vec3& origin, const glm::vec3& dir, f32 maxDist,
                   glm::ivec3& cell, f32& dist) const;
};

} // namespace world
