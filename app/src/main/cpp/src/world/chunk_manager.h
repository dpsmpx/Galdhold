/**
 * @file chunk_manager.h
 * @brief Мир VoxelRPG: воксельный мир движка над рельефом игры.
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

/// Источник мира VoxelRPG: рельеф, биомы, реки, постройки и растения
/// из зерна — или, если включена настройка, сцена сверки рендеров
/// (world/debug_scene.h).
class TerrainSource final : public WorldSource {
public:
    explicit TerrainSource(u64 seed) : seed_(seed), gen_(seed) {}

    u64  seed() const override { return seed_; }
    void generate(Chunk& c) const override;
    bool acceptsDeltas() const override;
    void models(const Chunk& c, std::vector<FloraInstance>& out) const override;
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

/// Мир VoxelRPG: воксельный мир движка, наполняемый TerrainSource.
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
};

} // namespace world
