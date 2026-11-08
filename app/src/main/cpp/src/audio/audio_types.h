/**
 * @file audio_types.h
 * @brief Звук Galdhold: какие звуки есть в игре и музыка мест.
 *
 * Движок звука (audio_engine.h) знает только номер звука и банк
 * (sound.h); перечень звуков игры — здесь.
 */
#pragma once
#include "../core/types.h"
#include "sound.h"
#include "voice.h"

namespace audio {

/// Идентификатор звука. Все звуки процедурно генерируются
/// в SoundRegistry при старте. SOUND_NONE совпадает с движковым
/// NO_SOUND: номер ноль — «без звука».
enum SoundId : u16 {
    SOUND_NONE = 0,

    // Шаги по разным поверхностям
    SOUND_FOOTSTEP_DIRT,
    SOUND_FOOTSTEP_GRASS,
    SOUND_FOOTSTEP_STONE,
    SOUND_FOOTSTEP_WOOD,
    SOUND_FOOTSTEP_SAND,
    SOUND_FOOTSTEP_WATER,

    // Движение
    SOUND_JUMP,
    SOUND_LAND,

    // Ближний бой
    SOUND_SWING_LIGHT,
    SOUND_SWING_HEAVY,
    SOUND_HIT_FLESH,
    SOUND_HIT_STONE,
    SOUND_HIT_METAL,
    SOUND_HIT_WOOD,

    // Дальний бой и магия
    SOUND_ARROW_SHOOT,
    SOUND_ARROW_HIT,
    SOUND_SPELL_CAST,
    SOUND_SPELL_HIT,

    // Инвентарь
    SOUND_PICKUP_ITEM,
    SOUND_PICKUP_COIN,
    SOUND_DROP_ITEM,

    // UI
    SOUND_UI_CLICK,
    SOUND_UI_BACK,
    SOUND_UI_ERROR,

    // Игрок
    SOUND_PLAYER_HURT,
    SOUND_PLAYER_DEATH,
    SOUND_HEARTBEAT,       ///< сердце при малом здоровье (UXF-003)
    SOUND_LEVEL_UP,

    // Мобы
    SOUND_MOB_HURT,
    SOUND_MOB_DEATH,
    SOUND_MOB_ATTACK,

    // ---- Защита ----
    // Три исхода удара по защите обязаны звучать по-разному: по
    // звуку игрок и узнаёт, что именно у него получилось.
    SOUND_GUARD_HIT,     ///< принял на оружие: глухой металл
    SOUND_GUARD_BREAK,   ///< пробили: низкий надтреснутый удар
    SOUND_PARRY,         ///< отбил: высокий чистый звон

    // Мир
    SOUND_BLOCK_BREAK,
    SOUND_BLOCK_PLACE,
    SOUND_ENCHANT,

    // ---- Взаимодействия (ROADMAP 3.3.8) ----
    // У каждой работы свой звук — из того, что в ней происходит:
    // чем по чему бьют, из чего вещь, в каком ритме идёт дело.
    SOUND_CRAFT_HAND,       ///< руками: оббить кремень или камень, обвязать
    SOUND_CRAFT_HEW,        ///< руками: тесать дерево — срезы ножом и щепа
    SOUND_CRAFT_ROAST,      ///< руками: жарить — шипение и треск жира
    SOUND_CRAFT_BIND,       ///< руками: вязать — шорох волокна и затянутый узел
    SOUND_CRAFT_WORKBENCH,  ///< верстак: пила по дереву, киянка
    SOUND_CRAFT_ANVIL,      ///< наковальня с горном: мех, молот по стали
    SOUND_CRAFT_ALCHEMY,    ///< алхимический стол: варево и склянки
    SOUND_REPAIR,           ///< починка стали: брусок по лезвию, проверка стуком
    SOUND_REPAIR_STITCH,    ///< починка кожи: проколы шилом и протянутая нить
    SOUND_REPAIR_PLANE,     ///< починка дерева: два хода рубанка и стук
    SOUND_EAT,              ///< еда: укус и жевание
    SOUND_DRINK,            ///< зелье: глотки и воздух в склянке
    SOUND_GATHER,           ///< сорвать растение: шорох и надлом стебля
    SOUND_PAGE,             ///< страница книги
    SOUND_TRADE,            ///< сделка: отсчитанные монеты
    SOUND_SPILL,            ///< тайник высыпал добычу

    // ---- Резонанс (ROADMAP 3.4.1, разделы 10, 21) ----
    // Отклик мира на удар: у всех — общий звенящий хвост (ECHO), у
    // каждой формы финишера — своё действие поверх. Формы — в порядке
    // combat::FinisherForm (static_assert на стороне игрока).
    SOUND_FINISHER_BURST,   ///< всплеск вокруг: нарастающий шум и звон стекла
    SOUND_FINISHER_SWEEP,   ///< разрез меча: свист дуги и звон лезвия
    SOUND_FINISHER_SMASH,   ///< топор в землю: треск камня и ком земли
    SOUND_FINISHER_LANCE,   ///< выпад копья: взлёт тона и резкий удар
    SOUND_FINISHER_FLURRY,  ///< тычки кинжала: три быстрых удара вверх
    SOUND_RESONANCE_AWAKEN, ///< первое проявление: восходящий тон и аккорд
    SOUND_RESONANCE_STEP,   ///< шкала поднялась на ступень: тихий звон
    SOUND_RESONANCE_READY,  ///< шкала полна, финишер готов: два звона вверх
    SOUND_RESONANCE_FIRST,  ///< самый первый финишер: аккорд мира поверх звука формы

    // --- Музыка (ТЗ 7: 3-4 трека с плавными переходами) ---
    /// Шум дождя: зацикленный, громкость идёт за силой осадков.
    SOUND_RAIN,

    SOUND_MUSIC_EXPLORE,   ///< мирное исследование, запасной трек
    SOUND_MUSIC_COMBAT,    ///< бой
    SOUND_MUSIC_DUNGEON,   ///< подземелье
    /// Бой с хозяином подземелья в его зале (ROADMAP 3.2.10, С2): свой
    /// трек вместо боевого слоя — встреча, а не ещё одна драка.
    SOUND_MUSIC_BOSS,

    // --- Музыка мест: по треку на биом и на уклад деревни ---
    //
    // Порядок внутри блоков обязан совпадать с world::BiomeId и
    // world::VillageStyle. Звук не должен знать о мире, поэтому
    // связь проверяется static_assert'ом на стороне мира, а здесь
    // блоки просто идут подряд, чтобы номер считался сложением.
    SOUND_MUSIC_BIOME_FIRST,
    SOUND_MUSIC_BIOME_OCEAN = SOUND_MUSIC_BIOME_FIRST,
    SOUND_MUSIC_BIOME_BEACH,
    SOUND_MUSIC_BIOME_PLAINS,
    SOUND_MUSIC_BIOME_FOREST,
    SOUND_MUSIC_BIOME_TAIGA,
    SOUND_MUSIC_BIOME_DESERT,
    SOUND_MUSIC_BIOME_SAVANNA,
    SOUND_MUSIC_BIOME_TUNDRA,
    SOUND_MUSIC_BIOME_MOUNTAINS,
    SOUND_MUSIC_BIOME_SWAMP,
    SOUND_MUSIC_BIOME_VOLCANIC,
    SOUND_MUSIC_BIOME_BLIGHT,
    SOUND_MUSIC_BIOME_END,

    SOUND_MUSIC_VILLAGE_FIRST = SOUND_MUSIC_BIOME_END,
    SOUND_MUSIC_VILLAGE_FARMSTEAD = SOUND_MUSIC_VILLAGE_FIRST,
    SOUND_MUSIC_VILLAGE_STONEMASON,
    SOUND_MUSIC_VILLAGE_GARRISON,
    SOUND_MUSIC_VILLAGE_WOODLAND,
    SOUND_MUSIC_VILLAGE_END,

    SOUND_COUNT = SOUND_MUSIC_VILLAGE_END
};

/// Сколько треков в каждом блоке. Считается из самого enum, а не
/// повторяется числом: разойтись им тогда негде.
constexpr u32 MUSIC_BIOME_COUNT =
    (u32)SOUND_MUSIC_BIOME_END - (u32)SOUND_MUSIC_BIOME_FIRST;
constexpr u32 MUSIC_VILLAGE_COUNT =
    (u32)SOUND_MUSIC_VILLAGE_END - (u32)SOUND_MUSIC_VILLAGE_FIRST;

/// Звуки взаимодействий идут подряд: первый и последний.
constexpr SoundId INTERACTION_SOUND_FIRST = SOUND_CRAFT_HAND;
constexpr SoundId INTERACTION_SOUND_LAST  = SOUND_SPILL;
/// Звуки Резонанса (ROADMAP 3.4.1) — подряд, synthResonance.
constexpr SoundId RESONANCE_SOUND_FIRST = SOUND_FINISHER_BURST;
constexpr SoundId RESONANCE_SOUND_LAST  = SOUND_RESONANCE_FIRST;

/// Частота синтеза музыки.
///
/// Вчетверо ниже потока: у синусного пэда выше шести килогерц нет
/// ничего, а шестнадцать шестнадцатисекундных дорожек на 48 кГц —
/// это пятьдесят мегабайт, которые слышно ровно так же. Микшер
/// доигрывает разницу интерполяцией.
constexpr u32 MUSIC_RATE = 12000;

/// Трек биома по его номеру. Вне диапазона — общий «исследование».
inline SoundId musicForBiome(u32 biome) {
    return biome < MUSIC_BIOME_COUNT
         ? (SoundId)((u32)SOUND_MUSIC_BIOME_FIRST + biome)
         : SOUND_MUSIC_EXPLORE;
}
/// Трек деревни по укладу. Вне диапазона — хлебная деревня.
inline SoundId musicForVillage(u32 style) {
    return style < MUSIC_VILLAGE_COUNT
         ? (SoundId)((u32)SOUND_MUSIC_VILLAGE_FIRST + style)
         : SOUND_MUSIC_VILLAGE_FARMSTEAD;
}

} // namespace audio
