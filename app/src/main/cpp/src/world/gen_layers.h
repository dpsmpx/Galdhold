/**
 * @file gen_layers.h
 * @brief Мир: слои генерации — карта с высоты по звеньям цепочки.
 *
 * Генератор проверяют с высоты птичьего полёта: там видно, есть ли у
 * мира крупные формы или это ровный шум, как лежат хребты, куда текут
 * реки и где кончается один биом и начинается другой. Из кадра с земли
 * этого не понять — туман съедает всё дальше трёхсот блоков.
 *
 * Жило это только на хосте (tools/worldmap): на устройстве слоёв не
 * было, и то, что игрок видит в своём мире, сверить с картой было
 * нечем. Теперь раскраска одна — здесь; её зовут и worldmap, и экран
 * «Слои мира» в игре (ui::Screen::GenLayers).
 *
 * Та же генерация, что в игре (TerrainGenerator, гидрология), без
 * рендера: колонка за колонкой, пиксель за пикселем.
 */
#pragma once
#include "../core/types.h"
#include "terrain.h"
#include "hydrology.h"
#include <atomic>
#include <string>
#include <vector>

namespace world {

/// Слой — звено цепочки генерации.
enum class GenLayer : u8 {
    Relief = 0,    ///< сводная карта: рельеф с отмывкой, цвет поверхности, вода
    Height,        ///< итоговая высота
    Macro,         ///< крупный рельеф: высота, по которой течёт вода
    Meso,          ///< средние формы: высота минус крупная
    Slope,         ///< крутизна
    Landform,      ///< тип рельефа
    Region,        ///< характер области
    Humidity,      ///< климат: влажность
    Temperature,   ///< климат: температура
    Biome,         ///< биом
    Water,         ///< реки, озёра, море
    Basins,        ///< водосборы гидросети: у каждого свой цвет
    Influence,     ///< близость воды — сырость
    Vegetation,    ///< доля деревьев
    Decor,         ///< густота мелочи: трава, цветы, камни
    Count
};
constexpr u32 GEN_LAYER_COUNT = (u32)GenLayer::Count;

/// Имя слоя для командной строки: «relief», «basins»...
const char* genLayerId(GenLayer l);
/// Имя слоя для экрана — английский текст, он же ключ словаря
/// содержимого (config::tr).
const char* genLayerTitle(GenLayer l);
/// Слой по имени командной строки; false — такого нет.
bool genLayerById(const std::string& id, GenLayer& out);

/// Колонка карты: всё, что нужно раскраске любого слоя.
struct GenLayerCell {
    TerrainGenerator::Column col;
    hydro::ColumnWater water;
    i32 ground = 0;            ///< земля после рек
    i32 wx = 0, wz = 0;
};

/// Сетка колонок px×px вокруг центра, шаг — scale блоков.
struct GenLayerGrid {
    i32 px = 0;
    i32 scale = 1;
    i32 cx = 0, cz = 0;        ///< центр, блоки
    std::vector<GenLayerCell> cells;   ///< построчно: j * px + i

    const GenLayerCell& at(i32 i, i32 j) const;
    /// Блок, на который приходится пиксель (i, j).
    i32 worldX(i32 i) const { return cx - px * scale / 2 + i * scale; }
    i32 worldZ(i32 j) const { return cz - px * scale / 2 + j * scale; }
};

/// Посчитать колонки. `cancel` — прервать на полпути (экран закрыли,
/// мир сменился): проверяется на каждой строке. `rowsDone` — сколько
/// строк готово, для полосы прогресса. false — прервано.
bool buildGenLayerGrid(const TerrainGenerator& gen, i32 cx, i32 cz, i32 px, i32 scale,
                       GenLayerGrid& out, const std::atomic<bool>* cancel = nullptr,
                       std::atomic<i32>* rowsDone = nullptr);

/// Вода в колонке: река, озеро или море.
bool genLayerWet(const GenLayerCell& c);

/// Цвет пикселя (i, j) слоя: три байта RGB в `rgb`.
void genLayerPixel(const TerrainGenerator& gen, const GenLayerGrid& g,
                   i32 i, i32 j, GenLayer layer, u8* rgb);

/// Весь слой: RGB, построчно сверху вниз, px×px×3.
void renderGenLayer(const TerrainGenerator& gen, const GenLayerGrid& g,
                    GenLayer layer, std::vector<u8>& rgb);

} // namespace world
