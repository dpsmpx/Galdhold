/**
 * @file flora_types.h
 * @brief Мир: растения и мелкие природные вещи — что это и где стоит.
 *
 * Рельеф собран из крупных блоков, а всё, что на нём растёт и лежит,
 * — из мелких вокселей, в разы мельче блока: дерево, куст, пучок
 * травы, цветы, камешки, коряга. Именно разница масштабов и даёт миру
 * богатую поверхность при крупноблочной земле.
 *
 * Растение в чанке — не блоки, а короткая запись: вид, вариант,
 * поворот, размер и место. Рисует его рендер экземплярами общих
 * моделей (render/flora_models.h). У деревьев и кактусов есть ствол —
 * невидимые блоки TRUNK / CACTUS_CORE в сетке мира: на них держится
 * всё, что знает о блоках, — столкновения, поиск пути, рубка, огонь,
 * сохранение правок.
 */
#pragma once
#include "../core/types.h"
#include "block_types.h"

namespace world {

enum class FloraKind : u8 {
    // ---- деревья: у них ствол (невидимые блоки) ----
    Oak = 0,
    Birch,
    Pine,
    Acacia,
    Palm,
    DeadTree,
    Cactus,
    // ---- подлесок и кустарник ----
    Bush,
    DryBush,      ///< сухой куст: степь, пустыня
    Fern,
    // ---- трава и цветы ----
    Grass,        ///< пучок травы
    TallGrass,
    Flowers,      ///< цвет — вариант
    Reeds,        ///< тростник у воды
    // ---- камни и мелочь ----
    Pebbles,
    Rock,         ///< валун меньше блока
    Log,          ///< упавший ствол
    Stump,
    Mushroom,
    // ---- не растения: блоки, которые рисуются моделью ----
    /// Поставленный факел. Блок TORCH в сетке мира — невидимый для
    /// мешера чанка: грани во весь блок делали из него крупный
    /// оранжевый куб, а в сумке и в руке он — палка с паклей и
    /// пламенем из мелких вокселей. Теперь и в мире стоит та же
    /// модель предмета (items::itemModel), по записи на блок
    /// (world::collectBlockModels).
    Torch,
    /// Станок ремесла, поставленный игроком (world::WORKBENCH, ANVIL,
    /// ALCHEMY_TABLE): вариант — какой станок. Тоже модель предмета.
    Station,
    Count
};

/// Блок станка по варианту записи и обратно.
inline u16 stationBlockOf(u8 variant) {
    return variant == 0 ? WORKBENCH : (variant == 1 ? ANVIL : ALCHEMY_TABLE);
}
inline u8 stationVariantOf(u16 block) {
    return block == WORKBENCH ? 0 : (block == ANVIL ? 1 : 2);
}

/// Сколько вариантов у каждого вида (модели разные, не только цвет).
constexpr u8 FLORA_VARIANTS[(u32)FloraKind::Count] = {
    3, 3, 3, 2, 2, 2, 3,   // деревья
    3, 2, 2,               // подлесок
    3, 2, 4, 2,            // трава, цветы (4 цвета), тростник
    2, 3, 2, 1, 2,         // камни, коряга, пень, грибы
    1,                     // факел
    3,                     // станки: верстак, наковальня, алхимия
};

/// Класс по дальности отрисовки: мелочь видна вблизи, деревья — до
/// горизонта. Порядок классов — порядок записей в списке чанка.
enum class FloraClass : u8 { Tree = 0, Medium, Small, Count };

inline FloraClass floraClass(FloraKind k) {
    // Факел — классом деревьев: виден до тумана, не прореживается
    // качеством растительности и не «вырастает» у границы дальности.
    // Поставленное игроком не может исчезать с настройкой травы.
    if (k <= FloraKind::Cactus || k == FloraKind::Torch || k == FloraKind::Station)
        return FloraClass::Tree;
    if (k <= FloraKind::Fern || k == FloraKind::Rock || k == FloraKind::Log ||
        k == FloraKind::Stump || k == FloraKind::Reeds) return FloraClass::Medium;
    return FloraClass::Small;
}

/// Есть ли у вида ствол в сетке мира (рубится, держит столкновение).
inline bool floraIsTree(FloraKind k) { return k <= FloraKind::Cactus; }

/// Запись о растении в чанке. 10 байт: у густого леса их сотни на
/// чанк, и память важнее удобства.
///
/// Растение стоит В СЕТКЕ мира, а не где придётся. Раньше мелочь
/// сдвигалась внутри блока на любую долю (±0.4), поворачивалась на
/// любой угол и растягивалась в 0.5..1.3 раза: пучок травы, повёрнутый
/// на 37°, висел поперёк стыка двух блоков, а воксели соседних кустов
/// были разного размера и не совпадали ни с сеткой земли, ни друг с
/// другом. Теперь:
///  - поворот — только четверть оборота;
///  - размер экземпляра не тянется вовсе: у деревьев вместо него
///    ступень размера, под которую модель собрана заново тем же
///    вокселем (FLORA_SIZE_SCALE);
///  - сдвиг — целым числом вокселей растения, и мелочь не выходит за
///    свой блок (render::FloraBatch::basePosition).
/// Сетка модели чётной ширины и стоит серединой на середине блока,
/// поэтому грани её вокселей лежат ровно на сетке в 1/8 (у деревьев
/// — 1/4) блока при любой четверти поворота.
struct FloraInstance {
    u8        lx = 0, lz = 0;   ///< колонка в чанке
    i16       y = 0;            ///< первый воздух над землёй: здесь стоит
    FloraKind kind = FloraKind::Grass;
    u8        variant = 0;
    u8        yaw = 0;          ///< четверть поворота — два старших бита
    u8        size = 1;         ///< ступень размера (деревья), иначе 0
    u8        offset = 0x88;    ///< сдвиг в вокселях: младшие 4 бита — x, старшие — z, 8 — середина
    u8        trunk = 0;        ///< высота ствола в блоках (деревья), иначе 0
};
static_assert(sizeof(FloraInstance) == 10, "запись растения — 10 байт");

/// Ступени размера дерева. Модель под каждую собирается заново тем же
/// вокселем, а не растягивается: у растянутой воксели крупнее, чем у
/// соседки, и мимо сетки земли.
constexpr u32 FLORA_SIZES = 3;
constexpr f32 FLORA_SIZE_SCALE[FLORA_SIZES] = { 0.8f, 1.0f, 1.2f };
/// Сколько ступеней размера у вида: у деревьев — все, у мелочи — одна.
inline u32 floraSizeCount(FloraKind k) { return floraIsTree(k) ? FLORA_SIZES : 1u; }
/// Ступень размера, ближайшая к желаемому множителю.
inline u8 floraSizeFor(FloraKind k, f32 scale) {
    if (!floraIsTree(k)) return 0;
    u8 best = 0;
    for (u8 i = 1; i < FLORA_SIZES; ++i) {
        const f32 d = scale - FLORA_SIZE_SCALE[i], db = scale - FLORA_SIZE_SCALE[best];
        if (d * d < db * db) best = i;
    }
    return best;
}
/// Множитель размера модели записи (1 у мелочи).
inline f32 floraSizeScale(const FloraInstance& f) {
    return floraIsTree(f.kind) ? FLORA_SIZE_SCALE[f.size < FLORA_SIZES ? f.size : 1] : 1.f;
}
/// Четверть поворота, 0..3.
inline u32 floraQuarter(const FloraInstance& f) { return (u32)f.yaw >> 6; }
/// Сдвиг от середины блока в вокселях растения, −8..7. Сколько из
/// него встаёт, не выводя растение за блок, решает рендер: он знает
/// ширину модели.
inline i32 floraOffVoxX(const FloraInstance& f) { return (i32)(f.offset & 15) - 8; }
inline i32 floraOffVoxZ(const FloraInstance& f) { return (i32)(f.offset >> 4) - 8; }

/// Шире ли модель вида своего блока — нависает ли она над соседними.
/// Такие ставятся только на ровное место: край куста над обрывом висел
/// бы в воздухе. Совпадение с шириной моделей проверяется
/// (hostcheck, «растения в сетке»).
inline bool floraSpansNeighbours(FloraKind k) {
    switch (k) {
        case FloraKind::Bush:
        case FloraKind::DryBush:
        case FloraKind::Fern:
        case FloraKind::Rock:
        case FloraKind::Log:
            return true;
        default:
            return floraIsTree(k);
    }
}

} // namespace world
