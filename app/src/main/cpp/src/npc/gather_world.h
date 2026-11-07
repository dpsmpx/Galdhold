/**
 * @file gather_world.h
 * @brief Мир, в котором жители рвут (ROADMAP 3.4.14, шаг 8): настоящие
 *        растения у колодца деревни и правки хранилища мира.
 *
 * Решение автора 25 октября 2026: каждые сутки поселения жители рвут
 * настоящие растения у колодца; правка ложится в хранилище мира и там,
 * где чанки не построены. Растения у колодца — по генератору мира, тем
 * же путём, что строит чанк (TerrainSource::generate), поэтому правка
 * непостроенного чанка находит своё растение, когда чанк встанет.
 *
 * Поселение живёт позже часов мира: регион, к которому давно не
 * подходили, проживает пропущенные сутки, когда к нему вернутся. Чтобы
 * догон одним вызовом сошёлся с проживанием по суткам
 * (docs/WORLD_SIMULATION.md, инвариант 3), хранилище держит правки
 * растений у колодцев и после срока (WorldDeltaStore::setFloraKeep), пока
 * поселение не проживёт сутки, до которых они стояли сорванными (settle).
 */
#pragma once
#include "../core/types.h"
#include "../settlement/gather.h"
#include "../settlement/settlement.h"
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace world { class ChunkManager; class TerrainGenerator; }
namespace save  { class WorldDeltaStore; }

namespace npc {

class WorldGather final : public settlement::GatherWorld {
public:
    WorldGather();
    ~WorldGather() override;
    WorldGather(const WorldGather&) = delete;
    WorldGather& operator=(const WorldGather&) = delete;

    /// Мир и хранилище его правок. Без любого из них сбора нет:
    /// plantsOf отвечает nullptr. Растения у колодцев помнятся, пока мир
    /// тот же: новый мир — новый спавнер (game::WorldSession::build). Ставит
    /// хранилищу правило удержания (keeps) — звать до его regrow. С
    /// прежнего хранилища правило не снимается: оно может быть уже
    /// разрушено, а в игре хранилище одно.
    void attach(world::ChunkManager* world, save::WorldDeltaStore* store);

    /// Каждый такт, после attach: сорванное в чанке, который как раз
    /// строился, доходит до его записи растений.
    void update();

    const std::vector<settlement::GatherPlant>* plantsOf(const settlement::Settlement& s) override;
    bool ripeAt(const settlement::GatherPlant& p, f64 t) override;
    bool pick(const settlement::GatherPlant& p, f64 until) override;
    void settle(const settlement::Settlement& s, f64 t) override;
    void adopt(const world::TerrainGenerator& terrain, u64 worldSeed, const settlement::Settlement& s,
               std::vector<settlement::GatherPlant>&& plants) override;

    /// Растения у колодца по генерации — без кэша; для проверок.
    static void collect(const world::ChunkManager& world, const settlement::Settlement& s,
                        std::vector<settlement::GatherPlant>& out);

private:
    /// Держать ли правку растения после срока (WorldDeltaStore::setFloraKeep):
    /// вид, который рвут, у колодца деревни — той, чьи растения уже
    /// считались, или той, что ставит генератор.
    bool keeps(i32 wx, i32 wz, u8 kind) const;

    /// Хранилище зовёт keeps под своим замком и может пережить этот
    /// объект — или он его: зовут через якорь, который деструктор
    /// обнуляет.
    struct Anchor {
        std::mutex         m;
        const WorldGather* self = nullptr;
    };
    std::shared_ptr<Anchor> anchor_;

    world::ChunkManager*    world_ = nullptr;
    save::WorldDeltaStore*  store_ = nullptr;
    std::unordered_map<settlement::SettlementId, std::vector<settlement::GatherPlant>> plants_;
    /// Колодцы деревень, чьи растения считались, — для keeps.
    std::unordered_map<settlement::SettlementId, glm::ivec3> wells_;
    /// Сорванное в чанке, который ещё строился: правка в хранилище есть,
    /// а запись растения в чанке могла её не застать.
    std::vector<settlement::GatherPlant> pending_;
};

} // namespace npc
