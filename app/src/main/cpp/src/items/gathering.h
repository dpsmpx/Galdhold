/**
 * @file gathering.h
 * @brief Предметы: собирательство — что с растения берут, чем, что
 * падает и когда оно отрастает.
 *
 * Растение мира — запись в чанке (world::FloraInstance), и взять его —
 * правка записи (VoxelWorld::editFlora). Правила — здесь, в одном
 * месте, как у блоков (items/tools.h): что рвут рукой, что срезают и
 * чем, что с него выпадает и через сколько оно отрастает (ROADMAP
 * 3.4.14; решения автора 12 и 14 октября 2026).
 */
#pragma once
#include "tools.h"
#include "loot_table.h"
#include "../world/flora_types.h"
#include <array>
#include <vector>

namespace platform { class Assets; }
namespace data { class Errors; }

namespace items {

/// Числа собирательства — из content/gathering.toml (DECISIONS Р8):
/// время на куст, сроки отрастания, что падает. Как растения берут —
/// правило кода ниже. Чисел в коде нет: пока файл не прочитан, всё —
/// нули и ничего не падает; игра и проверки читают его при старте
/// (content::registerAll).
struct GatheringDef {
    /// Сколько держать кнопку на куст лезвием первой ступени; лучшее
    /// лезвие делит это на скорость своей ступени (toolSpeed).
    f32 bladeSeconds = 0.f;
    /// Разброс срока отрастания — доля в обе стороны.
    f32 regrowSpread = 0.f;
    /// Сроки отрастания, сутки мира.
    f32 regrowBerries = 0.f, regrowBush = 0.f, regrowFlower = 0.f, regrowGrass = 0.f;
    /// Ягоды по виду куста и цветок по цвету записи — предметы.
    std::array<u16, (usize)world::Berry::Count> berry{};
    std::array<u16, 4> flower{};
    /// Что даёт сорванное и что падает со срезанного — по виду растения.
    /// Вместо предмета — BERRIES (ягоды куста) и FLOWER (цветок его цвета).
    std::array<LootTable, (usize)world::FloraKind::Count> pick, cut;

    /// Жители собирают сами (ROADMAP 3.4.14, шаг 8; решение автора
    /// 25 октября 2026), раздел [villagers]: заросли у деревни — место
    /// сбора, как у промыслов (settlement::SiteKind::Thicket), и выход
    /// свободных жителей утром.
    struct Villagers {
        u32 thicket = 0;   ///< спелых растений в зарослях деревни
        f32 share = 0.f;   ///< доля свободных жителей (не стражи) за сбором
        u32 plants = 0;    ///< растений за выход одного жителя
        f32 radius = 0.f;  ///< блоков от колодца: где рвут настоящие
        /// Из чего заросли: веса ягодных кустов, цветов и травы.
        u32 bushWeight = 0, flowerWeight = 0, grassWeight = 0;
        /// Ягод с куста в записи; с цветка — цветок, с травы — волокно.
        u32 berriesPerBush = 0;
        u16 fiber = 0;
    } villagers;

    static constexpr u16 BERRIES = 0xFFF0;
    static constexpr u16 FLOWER  = 0xFFF1;
};
const GatheringDef& gathering();

/// Прочитать content/gathering.toml. Звать после предметов: файл
/// называет их ключами. Растение, которое правило велит рвать или
/// срезать, без своего раздела — ошибка файла, как и раздел у того,
/// что не рвут и не срезают.
bool loadGathering(const platform::Assets& assets, data::Errors& err);

/// Можно ли сорвать растение рукой, кнопкой взаимодействия: ягоды с
/// куста, пока они есть, цветок, трава и папоротник — на волокно.
/// Мелочь рвут, а не бьют: удар по ней мешал бы копать землю под ней.
bool plantPickable(world::FloraKind kind, u8 variant);

/// Можно ли срезать растение ударом (держа кнопку добычи) — куст: только
/// топором или коротким клинком (оружие с short_blade — кинжал).
/// Нечем — с куста, как и прежде, обламывают рукой ветку
/// (items::branchDrops), а куст стоит. Отдельного ножа под
/// собирательство нет (решение автора 12 октября 2026). Деревья рубят
/// как блок, камни и коряги не берут.
bool plantCuttable(world::FloraKind kind);

/// Чем и как долго срезать куст (GatheringDef::bladeSeconds): выбранная
/// ячейка пояса, если в ней лезвие; иначе самое быстрое лезвие из
/// сумки, пояса и руки.
/// Сломанное не в счёт. Короткий клинок режет как камень (вторая
/// ступень). possible = false — лезвия нет или это не куст.
HarvestPlan planPlantCut(const Inventory& inv, const combat::EquippedWeapon* hand,
                         world::FloraKind kind);

/// Что падает со срезанного куста: палки и листья, с ягодного с
/// ягодами — и горсть ягод. Случайное — по ключу `key` (добытчик,
/// такт, место), как у harvestDrops.
void plantCutDrops(world::FloraKind kind, u8 variant, std::vector<ItemStack>& out, u64 key);

/// Что даёт сорванное рукой: горсть ягод их вида, цветок его цвета,
/// с травы и папоротника — волокно.
void plantPickDrops(world::FloraKind kind, u8 variant, std::vector<ItemStack>& out, u64 key);

/// Каким растение становится, когда его сорвали: ягодный куст —
/// обобранным, прочее — исчезает (world::FLORA_GONE). Срезанный куст
/// исчезает всегда.
u8 plantAfterPick(world::FloraKind kind, u8 variant);

/// Через сколько секунд мира растение отрастает (решение автора 14
/// октября 2026, сроки — GatheringDef): свой срок у ягод на кусте,
/// сорванного цветка и срезанного куста; трава и папоротник — свой
/// общий. Случай — по ключу места и такта сбора (DECISIONS Р7): срок
/// в пределах разброса, и обобранная поляна отрастает не в одну минуту.
f64 plantRegrowSeconds(world::FloraKind kind, bool cut, u64 key);

/// Что главное даёт сорванное — для подсказки «Сорвать»: первая запись
/// его раздела в файле (ягоды, цветок, волокно), чтобы подсказка не
/// расходилась с добычей. ITEM_NONE — рвать нечего.
u16 plantPickItem(world::FloraKind kind, u8 variant);

/// Ягоды вида — предмет.
u16 berryItem(world::Berry b);
/// Цветок по варианту записи (цвет: красный, жёлтый, белый, лиловый) —
/// предмет.
u16 flowerItem(u8 variant);

} // namespace items
