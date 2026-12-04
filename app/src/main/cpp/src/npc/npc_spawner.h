/**
 * @file npc_spawner.h
 * @brief NPC: роли, диалоги с ветвлением, поведение жителей.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/registry.h"
#include "../world/chunk_manager.h"
#include "../sim/participants.h"
#include "../settlement/settlement.h"
#include "../content/living_range.h"
#include "gather_world.h"
#include <unordered_set>
#include <vector>

namespace npc {

/// Постоянный ключ жителя: super-chunk X, super-chunk Z и номер в
/// деревне. Одна функция на всех, кто про этот ключ спрашивает.
///
/// Ключей было два: один здесь, `u64`, второй в сохранении, `u32`, из
/// других полей. Ни один не доходил до другого, и список убитых
/// записывался одним ключом, а спрашивался — никогда.
///
/// Нуля не возвращает никогда: ноль — признак «ключа нет» (посыльный),
/// и житель с таким ключом не попадал в список уже живущих, а потому
/// рождался заново каждый такт спавна.
u64 npcPersistentKey(i32 sx, i32 sz, u32 idx);

/// Один житель на своём месте.
struct NpcSpec {
    u16       typeId;
    glm::vec3 pos;
};

/// Кто живёт в деревне супер-чанка (sx, sz) и где стоит — жители базы
/// поселения (settlement::baseline), все, живые и нет.
///
/// Вынесено наружу, потому что состав деревни — это факт о мире, а
/// не внутреннее дело спавнера: «в сторожевой стражи вдвое» иначе
/// проверить нечем, кроме как заселив полмира и пересчитав тела.
///
/// @return false, если деревни там нет
bool generateVillageNpcs(world::ChunkManager& world,
                         i32 sx, i32 sz, u64 worldSeed,
                         std::vector<NpcSpec>& out,
                         std::vector<u64>& keysOut);

/// Поселить NPC в точке.
///
/// Свободная функция, а не внутренность спавнера: «как устроен
/// житель» — это факт о мире, и поставить одного на проверочную
/// площадку должно быть можно, не заселяя полдеревни. Отсюда же её
/// зовут и сам спавнер, и посыльный: раньше состав компонентов был
/// выписан дважды и уже разошёлся — у посыльного не было ни оружия,
/// ни параметров хода.
///
/// `persistKey` — постоянный ключ особи (0 у тех, кто деревне не
/// принадлежит). От него же берётся облик.
///
/// Возвращает пустую сущность, если тело в это место не помещается.
ecs::Entity spawnNpc(world::ChunkManager& world,
                     ecs::Registry& reg,
                     u16 typeId,
                     const glm::vec3& at,
                     u64 persistKey);

/// Детерминированный спавнер NPC.
///
/// Идея: деревни генерируются в world::features::applyStructures по
/// super-chunk grid (8×8 чанков = 256×256 блоков). Раскладку каждой
/// спавнер СПРАШИВАЕТ у генератора (world::villageAt) — раньше он
/// повторял её правила у себя, с комментарием «совпадает с
/// features::structs::layoutFor». Две копии одного правила расходятся
/// молча: сдвинутый порог — и жители стоят в поле, где деревни нет.
///
/// NPC не хранятся в мире — они создаются/удаляются по мере
/// приближения/удаления игрока.
class NpcSpawner {
public:
    /// who — участники: деревни заселяются вокруг каждого, жители
    /// уходят из памяти, когда далеко от всех.
    void update(world::ChunkManager& world,
                ecs::Registry& reg,
                sim::Participants who,
                u64 worldSeed,
                f32 dt = 1.f / 60.f);

    u32 activeNpcCount() const { return activeCount_; }

    /// Заготовить в рабочих потоках поселения вокруг участников — на
    /// кольцо дальше того, где их спрашивают (Settlements::prefetch,
    /// SIM-001). update() зовёт это сам; мир зовёт при постройке, под
    /// экраном загрузки, — первый вопрос у точки появления не строит
    /// регион на главном потоке.
    void prefetchAround(const world::ChunkManager& world, sim::Participants who, u64 worldSeed);

    /// «Шире живой мир» (тяжёлая нагрузка, ROADMAP 3.5.3): жители
    /// вселяются и живут в WIDE_SCALE раз дальше от участников. Кто и
    /// что делает — те же записи поселения и те же ключи (DECISIONS.md,
    /// раздел 4).
    static constexpr f32 WIDE_SCALE = (f32)content::WIDE_WORLD_SCALE;
    void setWide(bool on) { wide_ = on; }
    bool wide() const     { return wide_; }
    f32 spawnDist() const   { return SPAWN_DIST * (wide_ ? WIDE_SCALE : 1.f); }
    f32 despawnDist() const { return DESPAWN_DIST * (wide_ ? WIDE_SCALE : 1.f); }

    /// ---- Поселения ----
    ///
    /// Жители вселяются из записей поселения (settlement::Settlements),
    /// а не из своих правил: состав деревни, кто жив и что на складе —
    /// там, спавнер только материализует записи рядом с участниками.
    settlement::Settlements&       settlements()       { return settlements_; }
    const settlement::Settlements& settlements() const { return settlements_; }

    /// Мир и хранилище его правок, в которое жители рвут растения у
    /// колодца (ROADMAP 3.4.14, шаг 8; WorldGather). Без хранилища сбора
    /// нет. Звать каждый такт ДО WorldDeltaStore::regrow: мост мира
    /// говорит хранилищу, какие правки держать после срока, и первый
    /// regrow после загрузки иначе стёр бы их.
    void attachWorld(world::ChunkManager& world, save::WorldDeltaStore* store) {
        worldDelta_ = store;
        gather_.attach(&world, store);
    }

    /// Умер ли житель поселения home. Убитый житель удалялся через три
    /// секунды, а деревня считалась заселённой, пока жив хотя бы один
    /// её NPC: отойдя и вернувшись, игрок заставал её в полном составе.
    /// Смерть теперь — запись поселения, и она переживает и уход, и
    /// сохранение; умереть житель может и сам — от голода.
    bool isDead(settlement::SettlementId home, u64 key) const {
        return settlements_.isDead(home, key);
    }

private:
    static constexpr i32 SUPER_CHUNKS = 8;
    static constexpr i32 SUPER_BLOCKS = SUPER_CHUNKS * 32;   // 256

    /// Поселения спрашиваются в ячейках на ASK_RING вокруг участников,
    /// забываются — когда ни одна ячейка их региона не ближе
    /// FORGET_RING. Забытый регион тогда дальше FORGET_RING ячеек
    /// (768 блоков) от каждого, а житель уходит из мира дальше
    /// DESPAWN_DIST: жителей забытого поселения в мире нет.
    static constexpr i32 ASK_RING    = 2;
    static constexpr i32 FORGET_RING = ASK_RING + 1;
    /// Предел догона поселений на такт — суток поселений
    /// (Settlements::catchUp, аудит AA-готовности SIM-001). Сутки деревни
    /// со сбором у колодца стоят на хосте около 0,02–0,03 мс; регион мира
    /// возрастом 300 суток, где плоды едят каждый день, догоняется за
    /// 33–150 тактов (до 2,5 с; замер 7 ноября 2026), а деревня
    /// спрошенного кольца — не ближе 256 блоков. Число — не время:
    /// нарезка догона одна на любой машине.
    static constexpr u64 CATCH_UP_DAYS = 8;

    static constexpr f32 SPAWN_DIST   = 200.f;
    static constexpr f32 DESPAWN_DIST = 260.f;
    /// И шире жители — внутри спрошенных поселений: вселяются ближе
    /// ASK_RING ячеек, уходят раньше, чем поселение забыто.
    static_assert(SPAWN_DIST * WIDE_SCALE <= (f32)(ASK_RING * SUPER_BLOCKS) &&
                  DESPAWN_DIST * WIDE_SCALE < (f32)(FORGET_RING * SUPER_BLOCKS),
                  "шире живой мир — в пределах спрошенных поселений");
    bool wide_ = false;

    f32 caravanTimer_ = 0.f;
    /// Как часто караванщик и переселенец сверяют темп с записью
    /// (settlement::travelPace, SIM-005), секунд.
    static constexpr f32 PACE_EVERY = 1.f;
    f32 paceTimer_ = 0.f;
    /// Караванщики и путники, убитые на глазах тварью или миром
    /// (SIM-004): до конца их пути в записи в мир не ставятся. Память
    /// сеанса: после загрузки путь виден снова.
    std::unordered_set<u64> fallenOnRoad_;
    f32 spawnTimer_ = 0.f;
    f32 despawnTimer_ = 0.f;
    u32 activeCount_ = 0;

    save::WorldDeltaStore* worldDelta_ = nullptr;
    WorldGather gather_;
    settlement::Settlements settlements_;
};

} // namespace npc
