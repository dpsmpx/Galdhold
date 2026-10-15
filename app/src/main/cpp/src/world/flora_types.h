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
#include "flora_kinds.h"

namespace world {

/// Виды Galdhold. Движок объявляет FloraKind без перечня
/// (world/flora_kinds.h); перечень — здесь.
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
    /// (world::collectBlockModels). Вариант 0 — на полу, 1 — на стене,
    /// в железной скобе (TORCH_ON_WALL, world::torchWall).
    Torch,
    /// Станок ремесла (world::WORKBENCH, ANVIL, ALCHEMY_TABLE), алтарь
    /// зачарования (ENCHANT_ALTAR) или вещь интерьера (PROP_*): вариант
    /// — какой. Станок и алтарь — модель предмета, вещь — своя модель
    /// (items::propModel), повёрнутая по соседям (propQuarter).
    Station,
    // ---- подлесок, добавленный позже: номер вида — зерно его модели,
    // и вставка в середину перелепила бы все виды после неё ----
    /// Ягодный куст (ROADMAP 3.4.14): вариант — вид ягод и обобран ли
    /// (berryBushVariant). Ягоды рвут рукой, куст срезают топором
    /// или коротким клинком (items/gathering.h).
    BerryBush,
    Count
};

// ---- Ягодный куст ----

/// Ягоды — три вида по биому (решение автора 14 октября 2026):
/// красные — лес и луг, синие — тайга и холодные склоны, жёлтые —
/// степь и болото.
enum class Berry : u8 { Red = 0, Blue, Yellow, Count };

/// Вариант записи ягодного куста: вид ягод и обобран ли он. Обобранный
/// — тот же куст без ягод; через двое суток мира ягоды снова на нём
/// (WorldDeltaStore::regrow).
constexpr u8 berryBushVariant(Berry b, bool picked) { return (u8)((u8)b * 2u + (picked ? 1u : 0u)); }
constexpr Berry berryOf(u8 variant) {
    return (u8)(variant / 2u) < (u8)Berry::Count ? (Berry)(variant / 2u) : Berry::Red;
}
constexpr bool berriesPicked(u8 variant) { return (variant & 1u) != 0; }

/// Блок станка, алтаря или вещи по варианту записи и обратно: 0–2 —
/// станки, 3 — алтарь, дальше — вещи интерьеров по порядку PROP_*.
inline u16 stationBlockOf(u8 variant) {
    switch (variant) {
        case 0:  return WORKBENCH;
        case 1:  return ANVIL;
        case 2:  return ALCHEMY_TABLE;
        case 3:  return ENCHANT_ALTAR;
        default: return variant - 4u < PROP_COUNT ? (u16)(PROP_TABLE + (variant - 4u)) : ENCHANT_ALTAR;
    }
}
inline u8 stationVariantOf(u16 block) {
    if (isPropBlock(block)) return (u8)(4u + (block - PROP_TABLE));
    return block == WORKBENCH ? 0 : block == ANVIL ? 1 : block == ALCHEMY_TABLE ? 2 : 3;
}

/// Сколько вариантов у каждого вида (модели разные, не только цвет).
constexpr u8 FLORA_VARIANTS[(u32)FloraKind::Count] = {
    3, 3, 3, 2, 2, 2, 3,   // деревья
    3, 2, 2,               // подлесок
    3, 2, 4, 2,            // трава, цветы (4 цвета), тростник
    2, 3, 2, 1, 2,         // камни, коряга, пень, грибы
    2,                     // факел: на полу, на стене
    4 + PROP_COUNT,        // станки: верстак, наковальня, алхимия; алтарь; вещи
    6,                     // ягодный куст: три вида ягод, с ягодами и обобранный
};

inline FloraClass floraClass(FloraKind k) {
    // Факел — классом деревьев: виден до тумана, не прореживается
    // качеством растительности и не «вырастает» у границы дальности.
    // Поставленное игроком не может исчезать с настройкой травы.
    if (k <= FloraKind::Cactus || k == FloraKind::Torch || k == FloraKind::Station)
        return FloraClass::Tree;
    if (k <= FloraKind::Fern || k == FloraKind::Rock || k == FloraKind::Log ||
        k == FloraKind::Stump || k == FloraKind::Reeds || k == FloraKind::BerryBush)
        return FloraClass::Medium;
    return FloraClass::Small;
}

// ---- Факел на полу и на стене ----

/// Вариант записи факела, висящего на стене в скобе.
constexpr u8 TORCH_ON_WALL = 1;
/// Ответ torchWall: под факелом пол, и он стоит на нём.
constexpr i32 TORCH_ON_FLOOR = -1;

/// Куда опирается поставленный факел. Блок TORCH ориентации не хранит:
/// её дают соседи. Твёрдо под ним — стоит на полу; пола нет, а рядом
/// стена — висит на ней в скобе; нет ни того, ни другого — стоит, как
/// стоял. Раньше факел, поставленный на боковую грань стены, стоял
/// посреди пустого блока, в воздухе.
///
/// Ответ — TORCH_ON_FLOOR или четверть поворота модели на стене
/// (FloraInstance::yaw): модель смотрит скобой в −Z, и четверть 0 —
/// стена с −Z, 1 — с −X, 2 — с +Z, 3 — с +X (поворот flora.vert:
/// четверть уводит −Z в −X). Из нескольких стен — первая в этом
/// порядке. solid(x, y, z) — твёрд ли блок; здесь, а не во
/// flora.h, потому что ответ нужен и рамке цели, которой генератор
/// растений ни к чему.
template <class SolidFn>
i32 torchWall(SolidFn&& solid, i32 x, i32 y, i32 z) {
    if (solid(x, y - 1, z)) return TORCH_ON_FLOOR;
    constexpr i32 SIDE[4][2] = { { 0, -1 }, { -1, 0 }, { 0, 1 }, { 1, 0 } };
    for (i32 q = 0; q < 4; ++q)
        if (solid(x + SIDE[q][0], y, z + SIDE[q][1])) return q;
    return TORCH_ON_FLOOR;
}

/// Куда повёрнута вещь интерьера. Блок поворота не хранит — его дают
/// соседи, как факелу: модель вещи стоит спиной в −Z (кровать
/// изголовьем, полка и стойка — к стене, стул — спинкой), четверть —
/// как у torchWall. Решётка — плоскостью вдоль ряда (четверть 0 —
/// вдоль X, 1 — вдоль Z). Стул и лавка — лицом к соседнему столу; прочее —
/// спиной к первой твёрдой стене (не вещи) в порядке −Z, −X, +Z, +X;
/// ни того ни другого — четверть 0.
template <class VoxelFn>
u32 propQuarter(VoxelFn&& voxel, u16 block, i32 x, i32 y, i32 z) {
    constexpr i32 SIDE[4][2] = { { 0, -1 }, { -1, 0 }, { 0, 1 }, { 1, 0 } };
    // Решётка — плоскостью вдоль ряда: держится за соседа по X (такую
    // же решётку или стену) — вдоль X, иначе за соседа по Z — вдоль Z.
    if (block == PROP_IRON_BARS) {
        auto holds = [&](i32 dx, i32 dz) {
            const u16 b = voxel(x + dx, y, z + dz);
            return b == PROP_IRON_BARS ||
                   (b != UNKNOWN && b != AIR && !isPropBlock(b) && blocks().get(b).isSolid);
        };
        if (holds(-1, 0) || holds(1, 0)) return 0;
        return (holds(0, -1) || holds(0, 1)) ? 1u : 0u;
    }
    if (block == PROP_CHAIR || block == PROP_BENCH)
        for (u32 q = 0; q < 4; ++q)
            if (voxel(x + SIDE[q][0], y, z + SIDE[q][1]) == PROP_TABLE) return (q + 2u) & 3u;
    for (u32 q = 0; q < 4; ++q) {
        const u16 b = voxel(x + SIDE[q][0], y, z + SIDE[q][1]);
        if (b != UNKNOWN && b != AIR && !isPropBlock(b) && blocks().get(b).isSolid) return q;
    }
    return 0;
}

/// Есть ли у вида ствол в сетке мира (рубится, держит столкновение).
inline bool floraIsTree(FloraKind k) { return k <= FloraKind::Cactus; }
/// Куст ли это: простой, сухой, ягодный — его срезают лезвием (ROADMAP
/// 3.4.14). Вариант не важен; он в подписи — отбор луча (PlantWant).
inline bool isBush(FloraKind kind, u8 = 0) {
    return kind == FloraKind::Bush || kind == FloraKind::DryBush || kind == FloraKind::BerryBush;
}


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

/// Шире ли модель вида своего блока — нависает ли она над соседними.
/// Такие ставятся только на ровное место: край куста над обрывом висел
/// бы в воздухе. Совпадение с шириной моделей проверяется
/// (hostcheck, «растения в сетке»).
inline bool floraSpansNeighbours(FloraKind k) {
    switch (k) {
        case FloraKind::Bush:
        case FloraKind::BerryBush:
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
