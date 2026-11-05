/**
 * @file spawner.h
 * @brief Мобы: определения, конечный автомат ИИ, спавн, боссы.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/registry.h"
#include "../world/chunk_manager.h"
#include "../world/terrain.h"
#include "../world/day_cycle.h"
#include "../world/features.h"
#include "../sim/participants.h"
#include "../content/living_range.h"
#include <functional>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include <glm/glm.hpp>

namespace mobs {

/// Кто водится в биоме.
///
/// Свободная функция, а не метод спавнера: таблица «биом → зверь» —
/// это факт о мире, и спросить её должно быть можно, не заводя
/// спавнера с его таймерами и счётчиками.
u16 mobIdForBiome(world::BiomeId biome, bool night, u32 rng);

/// Создать тварь в точке.
///
/// Свободная функция, а не метод спавнера: «как устроена тварь» — это
/// факт о мире, и поставить одну на проверочную площадку должно быть
/// можно, не заводя спавнера с его таймерами, счётчиками по чанкам и
/// списком сработавших засад.
///
/// Возвращает пустую сущность, если тело в это место не помещается:
/// место ищется по ВСЕМУ телу, а не по двум блокам воздуха.
///
/// `identity` — ключ идентичности особи (content::creatureIdentity из
/// ключа решения о её появлении): по нему особь берёт архетип из
/// разрешённых виду (pickArchetype). 0 — «обычная» особь: так ставит
/// тварей проверочная площадка.
ecs::Entity spawnMob(world::ChunkManager& world,
                     ecs::Registry& reg,
                     u16 mobId,
                     const glm::vec3& pos,
                     u64 identity = 0);

/// Поставить группу тварей вида вокруг точки (шаг 5 «Уникальности»):
/// первая особь — в `pos`, остальные — на кольце рядом, всего не больше
/// `count`, GROUP_MAX и `room` (сколько ещё тварей можно поставить —
/// пределы спавнера). У всех — ключ группы `groupIdentity`, номер и
/// роль (groupRoleFor); особь — по ключу из ключа группы и номера.
/// Одна особь (count 1 или вид-одиночка) — без группы. Член группы не
/// встаёт ближе `minDist` к участнику из `who`: у другого на глазах
/// тварь из воздуха не появляется. Поставленные — в `placed`, если он
/// задан (спавнер считает их по чанкам). `admit`, если задан, решает,
/// встанет ли член группы в точке: член у края стоит уже в соседнем
/// чанке, и предел того чанка — его, а не чанка первой особи. Возвращает,
/// сколько поставлено.
u32 spawnGroup(world::ChunkManager& world,
               ecs::Registry& reg,
               u16 mobId,
               const glm::vec3& pos,
               u64 groupIdentity,
               u32 count,
               u32 room,
               sim::Participants who = {},
               f32 minDist = 0.f,
               std::vector<ecs::Entity>* placed = nullptr,
               const std::function<bool(const glm::vec3&)>& admit = {});

/// Павший хозяин подземелья: его зал и кто добил.
struct SlainBoss {
    glm::ivec2 hall{ 0 };
    u64        by = 0;
    u64        siteKey = 0;
};

class Spawner {
public:
    /// day — игровые сутки: от них зависит, какие мобы появятся.
    /// who — участники: твари появляются вокруг каждого по очереди, а
    /// уходят, когда далеко от всех.
    void update(world::ChunkManager& world,
                ecs::Registry& reg,
                sim::Participants who,
                const world::DayCycle& day,
                u64 worldSeed,
                f32 dt);

    u32 mobCount() const { return mobCount_; }

    /// Хозяин подземелья пал (ROADMAP 3.2.10, след в мире): где его зал
    /// и кто добил — устойчивый номер (ecs::StableId), 0 — неизвестно.
    /// Лава зала к этому мгновению уже остыла (Spawner::update); весть
    /// в деревни несёт игра — поселения ведёт она.
    std::vector<SlainBoss> takeSlainHalls() { return std::exchange(slain_, {}); }

    /// Беда деревни рядом с залом босса — сила 0..3 (ROADMAP 3.2.10,
    /// профиль встречи): недавно убили жителя или пропал караван —
    /// хозяин зала злее (mobs::BossWrath). Поселения ведёт игра, а не
    /// спавнер, — она и даёт ответ; не задано — беды нет.
    void setBossWrath(std::function<u8(glm::ivec2 hall)> fn) { wrathAt_ = std::move(fn); }
    /// Злость босса зала `hall` (блоки, x и z) — по службе setBossWrath;
    /// без неё — 0.
    u8 wrathAt(glm::ivec2 hall) const { return wrathAt_ ? wrathAt_(hall) : 0; }

    /// ---- «Шире живой мир» (тяжёлая нагрузка, ROADMAP 3.5.3) ----
    ///
    /// Круг, в котором твари появляются и живут, — в WIDE_SCALE раз
    /// шире; общий предел — под во столько же раз большую в квадрате
    /// площадь. Густота на чанк — та же: баланс от настроек не зависит
    /// (DECISIONS.md, Р23), и тварей рядом с игроком столько же, сколько
    /// без тумблера. Решения те же и по тем же ключам (раздел 4).
    /// Выключил — лишние уходят обычным деспавном.
    static constexpr u32 WIDE_SCALE = content::WIDE_WORLD_SCALE;
    void setWide(bool on) { wide_ = on; }
    bool wide() const     { return wide_; }
    f32 spawnRadius() const   { return SPAWN_RADIUS * (wide_ ? (f32)WIDE_SCALE : 1.f); }
    f32 despawnRadius() const { return DESPAWN_RADIUS * (wide_ ? (f32)WIDE_SCALE : 1.f); }
    u32 maxMobsTotal() const  { return MAX_MOBS_TOTAL * (wide_ ? WIDE_SCALE * WIDE_SCALE : 1u); }
    /// Предел тварей на чанк (в логове и Чёрном лесу — свой), у мирных
    /// и враждебных — у каждых свой такой: от настроек не зависит
    /// (DECISIONS.md, Р23).
    static constexpr u32 perChunkCap(bool lair) {
        return lair ? MAX_MOBS_PER_LAIR_CHUNK : MAX_MOBS_PER_CHUNK;
    }
    /// Больше всего мест одного рода (мирные или враждебные), занятых в
    /// одном чанке вокруг участников: живые и отдыхающие. Густоту
    /// проверяют им.
    u32 maxSpawnedInChunk() const {
        u32 m = 0;
        for (const auto& kv : places_)
            for (u32 c = 0; c < PLACE_KINDS; ++c) m = std::max<u32>(m, kv.second.taken(c));
        return m;
    }
    /// Живых тварей обычного появления, у которых дом — чанк `c`, рода
    /// `hostile` (для проверок).
    u32 aliveInChunk(world::ChunkCoord c, bool hostile) const {
        const auto it = places_.find(c);
        return it == places_.end() ? 0u : it->second.alive[hostile ? 1 : 0];
    }

    /// ---- Боссы ----
    ///
    /// Босс стоит в подземелье, пока его не убьют: уход игрока его не
    /// снимает (иначе бой сбрасывался бы отходом на полсотни шагов), а
    /// убитый не возвращается ни после загрузки, ни после сворачивания
    /// игры. Помнить для этого нужно одно — где босс уже побеждён;
    /// ключ — супер-чанк подземелья (siteKey), список живёт в сейве.
    static u64 siteKey(i32 superX, i32 superZ) {
        return ((u64)(u32)superX << 32) | (u32)superZ;
    }
    bool bossDefeated(u64 key) const;
    /// Ключи побеждённых, в возрастающем порядке.
    const std::vector<u64>& defeatedBosses() const { return bossDefeated_; }
    /// Восстановление из сохранения.
    void setDefeatedBosses(std::vector<u64> keys);

    /// Сколько засад уже сработало. Спрашивают проверки: «сработала
    /// ли» — это и есть всё поведение засады.
    u32 sprungAmbushCount() const { return (u32)sprung_.size(); }

    /// Что в мире уже случилось у спавнера: сработавшие засады и
    /// отбитое нападение на стартовую деревню. Ключи, в возрастающем
    /// порядке, — для сохранения: второй раз в том же месте ни засады,
    /// ни отбитого нападения не бывает, в том числе после загрузки.
    /// Идущее нападение ключа ещё не дало: твари в сохранение не
    /// пишутся, и после загрузки деревня снова в беде.
    std::vector<u64> sprungKeys() const;
    void setSprungKeys(std::vector<u64> keys);
    /// Места гарнизонов (комнаты подземелья, дерево-данж, замок),
    /// вычищенные до последнего: ни одного живого из поставленных.
    /// В сохранении — иначе после загрузки они заполнялись снова (аудит
    /// связности). Место, где кто-то жив, сюда не входит: живые твари в
    /// сохранение не идут, и после загрузки оно ставит гарнизон заново.
    /// Павший, чьё тело ещё лежит, — уже не живой: вычистил комнату и
    /// сохранился сразу — место в списке. По возрастанию.
    std::vector<u64> clearedGarrisons(const ecs::Registry& reg) const;
    /// Павшие гарнизона по местам: место → маска его мест-«сидений»
    /// (комната подземелья — до двух, дерево и замок — по номеру пробы
    /// места). Место помнит убитых: ушёл участник после частичного боя —
    /// на возвращении встают только недобитые (решение автора 22 октября
    /// 2026). Павший, чьё тело ещё лежит, — уже павший. По возрастанию
    /// места, без пустых масок.
    std::vector<std::pair<u64, u64>> slainGarrisonSeats(const ecs::Registry& reg) const;
    /// Восстановление из сохранения: вычищенные места и павшие по
    /// местам. Спавнер — свежий: загрузка любого сохранения, и того же
    /// зерна, — новый сеанс мира (SAVE-001, ARCH-004), живого гарнизона
    /// у него нет, и сверять сохранение не с чем. Гарнизон, живой в
    /// сохранении, встаёт, когда участник подойдёт, — как в свежем
    /// процессе.
    void setGarrisons(std::vector<u64> cleared, const std::vector<std::pair<u64, u64>>& slain);

    /// ---- «Деревня в беде» ----
    ///
    /// Первое знакомство со стартовой деревней (world/slice.h): она под
    /// нападением — у околицы твари, стража выходит им навстречу
    /// (решение автора 8 октября 2026, ROADMAP «Первые пять минут»).
    /// Начинается, когда участник впервые подходит ближе RAID_TRIGGER;
    /// твари — группой на RAID_EDGE от середины деревни в его сторону,
    /// в пределах, которые держит стража. Одно отбитое нападение на мир:
    /// ключ сгорает, когда пали все твари стаи (watchRaid; решение автора
    /// 12 октября 2026). Ушла хоть одна, не павши, — участник прошёл
    /// мимо, деспавн убрал её вдали от всех, упала за мир, — не отбито:
    /// страж не зовёт, и при следующем подходе деревня снова в беде.
    static constexpr f32 RAID_TRIGGER = 56.f;
    static constexpr f32 RAID_EDGE    = 18.f;
    static constexpr u32 RAID_SIZE    = 3;
    /// Ключ нападения на деревню с серединой `center`.
    static u64 raidKey(const glm::ivec3& center);
    /// Нападение идёт или уже отбито: пока так, нового не будет.
    bool raidHappened(u64 worldSeed) const;
    /// Живых тварей нападения.
    u32 raidAlive(ecs::Registry& reg) const;
    /// Твари идущего нападения; пусто — не идёт.
    const std::vector<ecs::Entity>& raidMobs() const { return raid_; }
    /// Нападение только что отбито — твари перебиты, а не ушли.
    /// Забирает представление: страж зовёт к себе.
    bool takeRaidEnded() { const bool e = raidEnded_; raidEnded_ = false; return e; }

    /// Кто водится в логове такого рода; MOB_NONE — род без твари.
    ///
    /// Соответствие живёт здесь, а не в world: генератор мира про
    /// список мобов не знает и знать не должен — он отдаёт род
    /// логова, а кто им соответствует, решает спавнер. Открыто: главы
    /// сюжета (quests/story.cpp) берут его же — копия разошлась бы
    /// молча с новым родом логова.
    static u16 lairMobId(world::LairKind kind);

private:
    /// Лимиты
    static constexpr u32 MAX_MOBS_TOTAL    = 60;
    static constexpr u32 MAX_MOBS_PER_CHUNK = 3;
    /// Предел в логове. Область, по которой изредка пробегает волк,
    /// волчьим логовом не выглядит.
    static constexpr u32 MAX_MOBS_PER_LAIR_CHUNK = 6;
    static constexpr f32 SPAWN_RADIUS       = 40.f;
    static constexpr f32 SPAWN_RADIUS_MIN   = 16.f;
    static constexpr f32 DESPAWN_RADIUS     = 64.f;
    /// Чанк для твари выбирается не дальше стольких чанков от участника.
    static constexpr i32 SPAWN_PICK_CHUNKS  = 3;
    /// Счёт тварей по чанкам забывается дальше стольких чанков от всех.
    static constexpr i32 COUNT_FORGET_CHUNKS = 10;
    /// Ширь не выводит круг за выбор чанка и за забывание счёта.
    static_assert(SPAWN_RADIUS * WIDE_SCALE <= (f32)(SPAWN_PICK_CHUNKS * world::CHUNK_SIZE) &&
                  DESPAWN_RADIUS * WIDE_SCALE < (f32)(COUNT_FORGET_CHUNKS * world::CHUNK_SIZE),
                  "шире живой мир — в пределах выбора чанка и счёта по чанкам");
    bool wide_ = false;

    /// ---- Засады ----
    ///
    /// Обычный спавн высыпает мобов по одному и подальше от игрока —
    /// встретить их можно, нарваться нельзя. Засада — противоположное:
    /// четверо разом и вплотную, в заранее известном месте, один раз.
    ///
    /// Места берутся на дорогах между деревнями: засада имеет смысл
    /// там, где ходят.
    void updateAmbushes(world::ChunkManager& world, ecs::Registry& reg,
                        const glm::vec3& playerPos, u64 worldSeed);
    void updateRaid(world::ChunkManager& world, ecs::Registry& reg,
                    sim::Participants who, u64 worldSeed);
    /// Досмотр идущего нападения — каждый такт, как watchBosses:
    /// павшего видно, только пока лежит тело (полторы секунды), и
    /// отличить его от ушедшего можно только так. Павший и пропавший
    /// из реестра уходят из raid_; опустело и пали все — отбито, ключ
    /// сгорает.
    void watchRaid(ecs::Registry& reg);
    std::vector<ecs::Entity> raid_;
    /// Ключ идущего нападения: в sprung_ он ложится, когда отбито.
    u64  raidSite_   = 0;
    /// Тварей идущего нападения, ушедших не павшими.
    u32  raidLeft_   = 0;
    bool raidEnded_  = false;

    /// Вокруг кого ставить следующую тварь: участники по очереди.
    u32 spawnTurn_ = 0;

    f32 ambushTimer_ = 0.f;
    /// Сработавшие: второй раз в том же месте засады не бывает.
    std::vector<u64> sprung_;

    f32 spawnTimer_ = 0.f;
    f32 despawnTimer_ = 0.f;
    f32 bossTimer_ = 0.f;
    u32 mobCount_ = 0;

    /// Подземелья, в которых босс уже поставлен: второй раз не спавним.
    /// Сколько тварей стоит в одной постройке.
    ///
    /// Шесть: меньше — и подземелье проходится насквозь без
    /// единой встречи, больше — и в колодце дерева не
    /// развернуться.
    static constexpr u32 GARRISON_PER_SITE = 6;

    /// Живые боссы по ключу подземелья. Сущность нужна, чтобы увидеть
    /// смерть: тогда ключ уходит в bossDefeated_. Пропавший без смерти
    /// (упал за мир, реестр очищен) будет поставлен снова.
    std::unordered_map<u64, ecs::Entity> bossAlive_;
    std::vector<u64> bossDefeated_;
    void watchBosses(world::ChunkManager& world, ecs::Registry& reg);
    /// Залы, чей хозяин пал с прошлого вопроса (takeSlainHalls).
    std::vector<SlainBoss> slain_;
    /// Ячейки, чей гарнизон уже поставлен: второй раз он
    /// набивал бы дерево тварями до отказа.
    std::unordered_set<u64> garrisonPlaced_;
    /// Комната подземелья, дерево-данж и замок ставят гарнизон, только
    /// когда участник ближе этого — внутри круга, где твари живут и без
    /// тумблера «Шире живой мир» (DESPAWN_RADIUS): поставленный дальше уходил бы обычным
    /// деспавном раньше встречи, а с тумблером доживал бы до неё — и
    /// настройка меняла бы бой (DECISIONS.md, Р23).
    static constexpr f32 GARRISON_ROOM_RADIUS = DESPAWN_RADIUS - 8.f;
    /// Гарнизон комнат подземелья, дерева-данжа и замка: тварь — её
    /// место и сиденье в нём. Ушёл деспавном последний живой (участник
    /// далеко) — место снова ждёт гарнизон и поставит его, когда участник
    /// вернётся, без павших (slainSeats_); убитая отметку не снимает.
    struct GarrisonSeat {
        u64 place = 0;
        u8  seat  = 0;
    };
    std::unordered_map<u64, GarrisonSeat> roomOf_;
    /// Павшие по местам: место → маска сидений (бит — сиденье).
    std::unordered_map<u64, u64> slainSeats_;
    bool seatSlain(u64 place, u32 seat) const {
        const auto it = slainSeats_.find(place);
        return it != slainSeats_.end() && (it->second >> seat) & 1u;
    }
    /// Павших из roomOf_ — в slainSeats_, и забыть их там.
    void recordFallen(const ecs::Registry& reg);
    static u64 entityKey(ecs::Entity e) { return ((u64)e.gen << 32) | e.id; }
    std::function<u8(glm::ivec2)> wrathAt_;
    /// Помощники босса со второй фазы (BossFight::helpersDue): ставятся
    /// здесь, а не в ходе ИИ — посреди обхода тварей сущности не
    /// заводят.
    void raiseBossHelpers(world::ChunkManager& world, ecs::Registry& reg, u64 worldSeed);
    f32 garrisonTimer_ = 0.f;

    /// Места тварей обычного появления по чанкам (COMBAT-001; решение
    /// автора 31 октября 2026): предел — по живым, у мирных [0] и
    /// враждебных [1] раздельно, чтобы дневной скот не занимал ночных
    /// мест. Место павшей твари отдыхает (resting) до ближайшей смены
    /// дня и ночи: перебитое стоит пустым, но не навсегда, и фермы
    /// опыта нет. Место ушедшей (деспавн) свободно сразу — уточнение
    /// автора того же дня: иначе без «Шире живой мир» ушедший и
    /// вернувшийся находил бы пустоту, а с ним — тех же тварей (Р23).
    /// В сохранение не идёт: новый мир и загрузка — новый спавнер.
    static constexpr u32 PLACE_KINDS = 2;
    struct Places {
        u8 alive[PLACE_KINDS]   = { 0, 0 };
        u8 resting[PLACE_KINDS] = { 0, 0 };
        u32 taken(u32 c) const { return (u32)alive[c] + resting[c]; }
    };
    std::unordered_map<world::ChunkCoord, Places, world::ChunkCoordHash> places_;
    /// Дом каждой твари обычного появления: чанк и род места.
    struct Home { world::ChunkCoord chunk; u8 kind; };
    std::unordered_map<u64, Home> homeOf_;
    /// Ночь ли была на прошлом вопросе: −1 — ещё не спрашивали.
    i8 nightWas_ = -1;
    /// Тварь больше не в мире: пала (`rest` — место отдыхает) или ушла
    /// деспавном (место свободно сразу).
    void vacate(u64 key, bool rest);
    /// Павших и пропавших из реестра — в отдых; смена дня и ночи —
    /// все отдыхающие места свободны.
    void watchPlaces(ecs::Registry& reg, const world::DayCycle& day);


    /// Ставит боссов в подземельях рядом с игроком. Босс появляется
    /// один раз на подземелье и не участвует в обычном спавне —
    /// требование ТЗ 4.5.
    /// Гарнизон подземелья: обычные твари внутри построек.
    ///
    /// Обычный спавн до них не добирается и не доберётся: он выбирает
    /// колонку наугад по чанку, а внутренность исполинского дерева —
    /// это сотня колонок на полсотни тысяч. Подземелье из-за этого
    /// стояло пустым колодцем с одним боссом наверху.
    void updateGarrison(world::ChunkManager& world, ecs::Registry& reg,
                        sim::Participants who, u64 worldSeed, f32 dt);

    void updateBosses(world::ChunkManager& world, ecs::Registry& reg,
                      sim::Participants who, u64 worldSeed, f32 dt);

    /// Освещённость точки, [0, 1]: небесный свет, если над точкой
    /// открытое небо, иначе темнота пещеры. Враждебные мобы
    /// появляются только в темноте — требование ТЗ 4.5.
    static f32 lightAt(world::ChunkManager& world, const world::DayCycle& day,
                       i32 x, i32 y, i32 z);
};

} // namespace mobs
