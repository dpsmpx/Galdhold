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
 */
#pragma once
#include "../core/types.h"
#include "../settlement/gather.h"
#include "../settlement/settlement.h"
#include <array>
#include <map>
#include <unordered_map>
#include <vector>

namespace world { class ChunkManager; }
namespace save  { class WorldDeltaStore; }

namespace npc {

class WorldGather final : public settlement::GatherWorld {
public:
    /// Мир и хранилище его правок. Без любого из них сбора нет:
    /// plantsOf отвечает nullptr. Растения у колодцев помнятся, пока мир
    /// тот же: новый мир — новый спавнер (main.cpp, makeWorld).
    void attach(world::ChunkManager* world, save::WorldDeltaStore* store);

    const std::vector<settlement::GatherPlant>* plantsOf(const settlement::Settlement& s) override;
    bool ripeAt(const settlement::GatherPlant& p, f64 t) override;
    bool pick(const settlement::GatherPlant& p, f64 until) override;

    /// Растения у колодца по генерации — без кэша; для проверок.
    static void collect(const world::ChunkManager& world, const settlement::Settlement& s,
                        std::vector<settlement::GatherPlant>& out);

private:
    using Cell = std::array<i32, 3>;
    /// Отбросить сорванное в прошлый догон, если часы хранилища ушли.
    void syncGone();

    world::ChunkManager*    world_ = nullptr;
    save::WorldDeltaStore*  store_ = nullptr;
    std::unordered_map<settlement::SettlementId, std::vector<settlement::GatherPlant>> plants_;
    /// Сорванное в догон, отросшее раньше часов хранилища: правке в
    /// хранилище нечего держать (оно уже отросло к «сейчас»), но
    /// следующие прожитые сутки того же догона его ещё не видят спелым.
    /// Живёт, пока часы хранилища те же: догон идёт в одном такте, а
    /// загрузка или новый такт часы двигают.
    std::map<Cell, f64> gone_;
    f64 goneClock_ = 0.0;
};

} // namespace npc
