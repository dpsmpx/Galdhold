/**
 * @file world_source.h
 * @brief Мир: источник, которым движок наполняет чанки.
 */
#pragma once
#include "chunk.h"
#include <glm/glm.hpp>
#include <functional>
#include <vector>

namespace world {

/// Источник мира: откуда берутся воксели чанков.
///
/// Движок хранит чанки, подгружает их вокруг наблюдателя, строит меши
/// и отвечает на чтение и запись вокселей, но сам мира не придумывает.
/// Рельеф Galdhold, сцена сверки рендеров, ровная площадка полигона —
/// реализации этого интерфейса (решение Р1, docs/direction/DECISIONS.md).
///
/// generate() и models() зовутся из рабочих потоков, одновременно для
/// разных чанков: реализация обязана быть потокобезопасной.
class WorldSource {
public:
    virtual ~WorldSource() = default;

    /// Зерно мира — корень ключей случайности.
    virtual u64 seed() const = 0;

    /// Наполнить чанк (координата — c.coord): воксели, surfaceY,
    /// seaLevel, растения, запечённое течение воды. Зовётся под
    /// уникальным замком вокселей чанка.
    virtual void generate(Chunk& c) const = 0;

    /// Модели, которые стоят в чанке при нынешних вокселях: растения из
    /// c.flora, чья опора цела, и блоки, которые рисуются моделью.
    /// Зовётся при каждом мешировании, под разделяемым замком вокселей
    /// чанка и его соседей nb: модель у края опирается и на блок соседа
    /// (факел на стене соседнего чанка). Соседа может не быть — тогда
    /// его блоки неизвестны (sampleVoxel), а придёт он — чанк
    /// перемешируется. Записи с FLORA_GONE (сорвано, VoxelWorld::editFlora)
    /// движок отбрасывает сам — после models().
    virtual void models(const Chunk& c, const ChunkNeighbors& nb,
                        std::vector<FloraInstance>& out) const {
        (void)c; (void)nb; (void)out;
    }

    /// Высота поверхности колонки, когда чанка ещё нет: запасной путь
    /// VoxelReader::surfaceAt.
    virtual i32 surfaceHeight(i32 wx, i32 wz) const = 0;

    /// Что мир отвечает ниже дна и там, где чанк ещё не построен.
    /// Обязан быть твёрдым: всё, что опирается на мир, иначе шагнёт в
    /// пустоту.
    virtual u16 boundaryBlock() const = 0;

    /// Фоновая подготовка вокруг наблюдателя — то, что дорого считать
    /// в момент генерации чанка. Зовётся из update() на главном потоке;
    /// задачи из tasks мир ставит в фон и дожидается при разрушении.
    virtual void prefetch(const glm::vec3& focus, i32 viewDistance,
                          std::vector<std::function<void()>>& tasks) {
        (void)focus; (void)viewDistance; (void)tasks;
    }
};

} // namespace world
