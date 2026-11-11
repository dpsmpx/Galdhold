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
    /// Поверхность мира для движка — рельеф генератора до рек
    /// (reliefHeight): её же кладёт в Chunk::surfaceY генерация чанка.
    i32  surfaceHeight(i32 wx, i32 wz) const override { return gen_.reliefHeight(wx, wz); }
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
    /// Запас вокруг тела для VoxelWorld::isReadyAround: полширины самой
    /// широкой твари Galdhold с шагом такта — с запасом. Знание игры, а не
    /// движка (проверяющий, 1 ноября 2026).
    static constexpr f32 BODY_READY_MARGIN = 2.f;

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

    /// Есть ли над головой того, кто стоит ногами в `feet`,
    /// непрозрачное перекрытие.
    bool roofed(const glm::vec3& feet) const;
    /// Внутри ли дерева-подземелья или замка — подземелий над землёй
    /// (по сетке построек, без вокселей). Музыке: под их крышей играет
    /// подземелье, а под любой другой — нет (дом, башня, навес). Дерево —
    /// по кругу ствола (world::insideTreeTrunk); TREE_HALL_REACH — дальше
    /// ствол с корой и раздачей у корней не бывает (TRUNK_R дерева), им
    /// ищутся ячейки сетки.
    static constexpr i32 TREE_HALL_REACH = 13;
    bool insideHallBuilding(const glm::vec3& feet) const;
    /// Под землёй ли он: перекрытие над головой, а ноги ниже поверхности
    /// мира (с площадками построек, generator().reliefHeight) хотя бы на
    /// UNDERGROUND_DEPTH блоков. Крыша дома стоит над поверхностью: в
    /// доме под соломой — не подземелье (аудит связности: там играла
    /// музыка подземелья). Дерево-данж и замок стоят над землёй — для
    /// них музыка спрашивает insideHallBuilding (main.cpp, isUnderground).
    static constexpr i32 UNDERGROUND_DEPTH = 2;
    bool underground(const glm::vec3& feet) const;

    /// Растение на луче. Растение — модель без блока, и луч по блокам
    /// его не видит: оно ищется в записях растений загруженных чанков,
    /// по коробке модели (plantBox), — то, что стоит при нынешних
    /// вокселях и не сорвано. Ближайшее не дальше maxDist из тех, что
    /// пропускает `want` (вид и вариант); `dir` — единичный.
    struct PlantHit {
        glm::ivec3 cell{ 0 };     ///< блок, в котором оно стоит
        f32        dist = 0.f;    ///< до входа луча в коробку
        FloraKind  kind{};
        u8         variant = 0;
    };
    using PlantWant = bool (*)(FloraKind kind, u8 variant);
    bool plantOnRay(const glm::vec3& origin, const glm::vec3& dir, f32 maxDist, PlantWant want,
                    PlantHit& hit) const;

    /// Куст на луче (решение автора 13 октября 2026: ветки с куста —
    /// рукой; ROADMAP 3.4.14: куст срезают лезвием) — plantOnRay по
    /// кустам: простому, сухому и ягодному.
    bool bushOnRay(const glm::vec3& origin, const glm::vec3& dir, f32 maxDist,
                   glm::ivec3& cell, f32& dist) const;
};

/// Коробка модели растения для луча: полуширина и высота от земли, в
/// блоках, — по лепке (render/flora_models.cpp). false — у вида
/// коробки нет: дерево (его берут по стволу) или мелочь, которую не
/// трогают.
bool plantBox(FloraKind kind, f32& half, f32& height);

} // namespace world
