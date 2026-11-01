/**
 * @file quest_generator.h
 * @brief Квесты: шаблоны, процедурная генерация, журнал заданий.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/registry.h"
#include "../world/chunk_manager.h"
#include "../mobs/mob_def.h"
#include "../factions/faction.h"
#include "quest_def.h"

namespace map { struct KnownMap; }
namespace settlement { struct Settlement; }

namespace quests {

/// Опции генерации. Передаются от NPC-квестодателя.
struct QuestGenOptions {
    u64                 giverId       = 0;   ///< устойчивый номер квестодателя
    u64                 ownerId       = 0;   ///< устойчивый номер игрока
    factions::FactionId faction       = factions::FactionId::Villagers;
    factions::ReputationTier repTier  = factions::ReputationTier::Neutral;

    /// Позиция NPC (для генерации Explore / Defend / Collect)
    glm::ivec3          giverPos{ 0 };

    /// Уровень игрока — определяет сложность
    u32                 playerLevel   = 1;

    /// Допустимые типы квестов (у разных NPC разные)
    bool                allowKill     = true;
    bool                allowCollect  = true;
    bool                allowExplore  = true;
    /// «Защити» и «доставь» — дело к жителю деревни раздатчика: нужны
    /// `village` и `giverKey`, без них — не выдаются.
    bool                allowDefend   = false;
    bool                allowDeliver  = false;
    /// Подсказка к тайнику. Её даёт не всякий: клад помнят старики,
    /// а не первый встречный торговец.
    bool                allowTreasure = false;
    /// Принести собранное — ягоды, цветы, волокно с округи (ROADMAP
    /// 3.4.14). Просит староста: деревне это к столу и знахарю.
    bool                allowGather   = false;

    /// seed для детерминированной генерации
    u64                 seed          = 0;

    /// Что знает тот, кому задание: разведка зовёт к месту, которого он
    /// не знает (3.3.4, шаг 6.2). nullptr — не знает ничего.
    const map::KnownMap* known        = nullptr;

    /// Деревня раздатчика и он сам — ключом особи: «доставь» берёт
    /// отсюда вещь со склада и получателя, «защити» — работника.
    const settlement::Settlement* village = nullptr;
    u64                 giverKey      = 0;

    /// Задание-искупление: раздатчик при «Враждебны» (SETL-001) —
    /// репутация за него не меньше factions::REP_REDEMPTION.
    bool                redemption    = false;
};

/// Сгенерировать квест. Создаёт ECS-сущность с компонентом Quest
/// в состоянии Available (ещё не принят игроком).
///
/// Не привязывается к журналу игрока — это делает NPC при диалоге.
ecs::Entity generateQuest(ecs::Registry& reg,
                          world::ChunkManager& world,
                          const QuestGenOptions& options);

/// Поручение о беде деревни раздатчика (ROADMAP 3.2.1, шаг 9): по
/// settlement::situationOf — нужда в еде или товаре (принести то, что
/// участник может добыть сам, — список главы «нужда»), звери логова по
/// соседству (перебить), убитый житель («защити» работника), пропавший
/// караван (перебить тварей у середины дороги к соседу). Сильнейшая
/// беда — первой, при равной — угроза. Одна причина — одно поручение:
/// о той, что уже предложена, взята или отвечена, второго нет. Чем
/// сильнее беда, тем вернее раздатчик о ней заговорит (бросок по ключу
/// раздатчика и суткам). Вид — из разрешённых раздатчику (allowKill,
/// allowCollect, allowDefend). Заполняет в `q` вид, цель, счёт, причину и
/// деревню; false — без беды или не о чем просить: поручение обычное.
bool causeErrand(ecs::Registry& reg, world::ChunkManager& world, const QuestGenOptions& options,
                 Quest& q);

/// Отдельные шаги — публичные на случай ручной сборки квестов.
QuestDifficulty pickDifficulty(u32 playerLevel, u64 seed);
/// Выбирает тип квеста детерминированно по seed.
/// @param options какие типы разрешены квестодателем
/// @param seed    зерно: один и тот же seed даёт один и тот же тип
QuestType       pickType(const QuestGenOptions& options, u64 seed);
u16             pickMobId(world::ChunkManager& world,
                          const glm::ivec3& giverPos,
                          const QuestGenOptions& options, u64 seed);
u16             pickBlockId(world::ChunkManager& world,
                            const glm::ivec3& giverPos, u64 seed);
/// Что из собранного растёт у места: ягоды края, цветы, если их тут
/// много, волокно — везде, где трава (items/gathering.h).
/// ITEM_NONE — собирать нечего.
u16             pickGatherItem(world::ChunkManager& world,
                               const glm::ivec3& giverPos, u64 seed);
glm::ivec3      pickExploreLocation(world::ChunkManager& world,
                                    const glm::ivec3& giverPos,
                                    QuestDifficulty diff, u64 seed);

/// Дело к жителю своей деревни — «доставь» и «защити» (решение автора
/// 22 октября 2026).
struct Errand {
    u64        partnerKey = 0;   ///< settlement::Resident::key
    u8         partnerJob = 0;   ///< settlement::Profession
    u16        itemId     = 0;   ///< «доставь»: что нести
    u32        count      = 0;   ///< «доставь»: сколько
    glm::ivec3 at{ 0 };          ///< дом получателя или место работы
};
/// «Доставь»: вещь со склада деревни — живому жителю той же деревни, не
/// раздатчику. Мастеру — то, что его ремесло берёт со склада за рабочий
/// день; кому такого нет — еду, которой на складе больше всего. Склад
/// должен держать всё: вещь берут с него при взятии задания. false —
/// некому или нечего.
bool pickDelivery(const settlement::Settlement& v, u64 giverKey, u64 seed, Errand& out);
/// «Защити»: живой работник с местом добычи (поле, лес, рудник,
/// угодья), не раздатчик; место — его место работы. false — нет такого.
bool pickGuardedWorker(const settlement::Settlement& v, u64 giverKey, u64 seed, Errand& out);
/// Кто выйдет на работника: вид ближайшего логова (их твари и бродят
/// у деревни), без логова поблизости — ночная тварь биома места.
u16 pickDefendMob(world::ChunkManager& world, const glm::ivec3& at, u64 seed);

/// Заполнить награды и имя/описание у свежего Quest.
void finalizeQuest(Quest& q,
                   const QuestGenOptions& options,
                   world::ChunkManager& world);

/// Что именно досталось игроку за квест.
///
/// Возвращается наружу, а не пишется в журнал: сдачу квеста ведёт
/// диалог, и показать игроку «+120 золота» должен он же. Молча
/// начислить и промолчать — ровно то, из-за чего золота и не было:
/// никто не замечал, что его нет.
struct GrantedRewards {
    u64 xp          = 0;
    u32 gold        = 0;
    u16 itemId      = 0;   ///< номер ПРЕДМЕТА (не блока)
    u16 itemsToBag  = 0;   ///< сколько влезло в сумку
    u16 itemsToGround = 0; ///< сколько пришлось положить под ноги
    i32 reputation  = 0;
    u8  ability     = 0;   ///< способность, полученная только что

    bool any() const {
        return xp || gold || itemsToBag || itemsToGround || reputation || ability;
    }
};

/// Выдать награду игроку за квест.
///
/// Выдаёт ВСЁ, что обещано в журнале: опыт, репутацию, золото и
/// предмет. Не влезшее в сумку кладётся под ноги отдельной кучкой —
/// награда не имеет права пропасть оттого, что сумка полна.
GrantedRewards grantRewards(ecs::Registry& reg, u32 playerEntity,
                            const Quest& q);

} // namespace quests
