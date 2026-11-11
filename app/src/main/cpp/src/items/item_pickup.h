/**
 * @file item_pickup.h
 * @brief Предметы: определения, инвентарь, лут, подбор, использование.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/registry.h"
#include "../world/chunk_manager.h"
#include "item_stack.h"
#include "inventory.h"
#include "../sim/participants.h"
#include <glm/glm.hpp>
#include <vector>

namespace items {

struct ItemPickup {
    ItemStack stack{};
    f32       lifeTime      = 300.f;
    f32       lifeRemaining = 300.f;
    f32       pickupRadius  = 1.2f;

    glm::vec3 velocity{0};
    f32       groundedTime  = 0.f;
    f32       blinkTimer    = 0.f;
    f32       pickDelay     = 0.3f;

    /// Phase 15: физика
    bool      onGround = false;

    /// Полная сумма валютного pickup. ItemStack::count ограничен maxStack.
    u64       currencyAmount = 0;

    /// Не истлевает.
    ///
    /// Обычный выпавший предмет живёт пять минут: иначе поле боя
    /// заросло бы мусором. Узелок, оставшийся на месте гибели, —
    /// другое дело: погибший в дальнем логове за пять минут не
    /// успеет и полпути. Он ждёт столько, сколько нужно. Ждут и
    /// добыча хозяина подземелья, высыпанный клад, нож охотника.
    bool      waits = false;

    /// Узелок смерти этого участника — его устойчивый номер; 0 — не
    /// узелок. Прежде узелок отличался одним `waits`, и смерть сжигала
    /// всё ждущее: добычу босса, клад и нож охотника (аудит
    /// AA-готовности, INTEG-005), а у двух участников — чужой узелок.
    u64       deathOf = 0;

    /// Подтягивается к игроку, когда тот рядом (MAGNET_RADIUS).
    ///
    /// Выброшенное самим игроком — нет: иначе выброшенный под ноги
    /// предмет тут же прилетал бы обратно в сумку.
    bool      magnet = true;
};

/// С какого расстояния лежащее подтягивается к игроку, блоков.
///
/// Добытый блок падает там, где стоял, — а до него бывает пять
/// блоков. Идти за каждым камешком незачем: добыча подлетает сама,
/// и видно, что она взята.
constexpr f32 MAGNET_RADIUS = 2.6f;

/// Что подобрано за кадр: предмет и сколько. Для строки «+3 Камень»
/// на экране — подбор был беззвучным для глаз.
struct PickedUp {
    u16 itemId = 0;
    u32 count  = 0;
    /// Кто подобрал: строку на экране показывают только своему.
    ecs::Entity by{};
};

ecs::Entity spawnPickup(ecs::Registry& reg,
                        const glm::vec3& position,
                        const ItemStack& stack,
                        const glm::vec3& initialVelocity = glm::vec3(0));

/// Phase 15: обновление с raycast-коллизией против вокселей.
///
/// Предмет падает и истлевает один раз, а подбирает его ближайший из
/// участников `who`, у кого есть тело, сумка и место в ней.
/// `picked` — куда дописать подобранное (может быть nullptr).
/// `blocked` — что лежит в радиусе притяжения участника, но к нему не
/// летит: в сумке нет места (аудит AA-готовности, UXF-009). По предмету
/// — ближайшему к нему из таких участников, только если никто с местом
/// его не тянет. Иначе полная сумка молчала: добытое лежало у ног и
/// истлевало.
void updatePickups(world::ChunkManager& world,
                   ecs::Registry& reg,
                   sim::Participants who,
                   f32 dt,
                   std::vector<PickedUp>* picked = nullptr,
                   std::vector<PickedUp>* blocked = nullptr);

} // namespace items
