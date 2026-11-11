/**
 * @file item_pickup.cpp
 * @brief Предметы: определения, инвентарь, лут, подбор, использование.
 */
#include "item_pickup.h"
#include "../world/voxel_world.h"
#include "currency.h"
#include "../quests/quest.h"
#include "../ecs/components.h"
#include "../physics/raycast.h"
#include "../world/block_types.h"
#include "../world/particles.h"
#include "../progression/progression.h"
#include "../core/log.h"
#include "../world/cues.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace items {

using namespace ecs;

ecs::Entity spawnPickup(ecs::Registry& reg,
                        const glm::vec3& position,
                        const ItemStack& stack,
                        const glm::vec3& initialVelocity)
{
    if (stack.empty()) return {};

    ecs::Entity e = reg.create();

    Transform tf;
    tf.position = position;
    reg.add(e, tf);

    Velocity vel;
    vel.linear = initialVelocity;
    reg.add(e, vel);

    ItemPickup p;
    p.stack = stack;
    p.currencyAmount = (stack.itemId == ITEM_GOLD_COIN) ? (u64)stack.count : 0;
    p.velocity = initialVelocity;
    reg.add(e, p);

    Collider col;
    col.halfExtents = glm::vec3(0.2f, 0.2f, 0.2f);
    reg.add(e, col);

    reg.add(e, Kind{ EntityKind::Item });
    return e;
}

void updatePickups(world::ChunkManager& world,
                   ecs::Registry& reg,
                   sim::Participants who,
                   f32 dt,
                   std::vector<PickedUp>* picked,
                   std::vector<PickedUp>* blocked)
{
    // Кто может подбирать: участники с телом и сумкой.
    //
    // Мёртвый не подбирает. Труп лежит на месте гибели две с
    // половиной секунды — а узелок с половиной золота ложится ему под
    // ноги, и через три десятых секунды труп подбирал его обратно:
    // «оно ждёт там, где вы пали» не ждало ни секунды.
    struct Taker {
        ecs::Entity e;
        glm::vec3   pos;
        Inventory*  inv;
    };
    std::vector<Taker> takers;
    takers.reserve(who.size());
    for (const sim::ParticipantView& pv : who) {
        auto* inv = reg.get<Inventory>(pv.entity);
        if (!inv) continue;
        if (const auto* ph = reg.get<Health>(pv.entity); ph && ph->current <= 0.f) continue;
        takers.push_back({ pv.entity, pv.position, inv });
    }

    auto& pool = reg.pool<ItemPickup>();
    std::vector<ecs::Entity> toRemove;

    for (usize i = 0; i < pool.size(); ++i) {
        ecs::Entity e = pool.entityAt((u32)i);
        auto* p  = pool.get(e);
        auto* tf = reg.get<Transform>(e);
        auto* v  = reg.get<Velocity>(e);
        if (!p || !tf || !v) continue;

        if (!p->waits) p->lifeRemaining -= dt;
        if (p->lifeRemaining <= 0.f) {
            toRemove.push_back(e);
            continue;
        }

        if (p->lifeRemaining < 5.f) {
            p->blinkTimer += dt * 8.f;
        }

        // Упавшее в лаву сгорает (ROADMAP 3.2.10): в ней и под ней
        // предмет не лежит. Узелок павшего героя ждёт там, где тот
        // стоял в последний раз, — не в лаве, — и его это не касается.
        if (!p->waits) {
            const i32 x = (i32)std::floor(tf->position.x), z = (i32)std::floor(tf->position.z);
            if (world.getVoxel(x, (i32)std::floor(tf->position.y), z) == world::LAVA ||
                world.getVoxel(x, (i32)std::floor(tf->position.y - 0.05f), z) == world::LAVA) {
                world::Burst b;
                b.origin  = tf->position + glm::vec3(0.f, 0.2f, 0.f);
                b.count   = 6;
                b.speed   = 1.6f;
                b.spread  = 0.6f;
                b.size    = 0.07f;
                b.life    = 0.5f;
                b.gravity = -2.f;
                b.color   = 0xF0782AFFu;
                b.color2  = 0x4A4642B4u;
                world::burst(reg, b);
                toRemove.push_back(e);
                continue;
            }
        }

        // ---- Притяжение ----
        //
        // Лежащее рядом подлетает к игроку — если ему есть куда лечь.
        // Полная сумка не тянет: иначе предмет висел бы у ног,
        // упираясь в игрока и не попадая в сумку. Пока летит, падать
        // ему незачем: притяжение и есть его движение.
        //
        // Тянет к ближайшему из тех, у кого есть место.
        bool pulled = false;
        const Taker* magnetTo = nullptr;
        f32 magnetDist = MAGNET_RADIUS;
        const Taker* fullBag = nullptr;
        f32 fullDist = MAGNET_RADIUS;
        if (p->magnet && p->pickDelay <= 0.f) {
            for (const Taker& t : takers) {
                const f32 d = glm::length(t.pos + glm::vec3(0.f, 0.9f, 0.f) - tf->position);
                const bool room = p->stack.itemId == ITEM_GOLD_COIN ||
                                  t.inv->hasSpaceFor(p->stack.itemId, 1);
                if (room && d < magnetDist) { magnetTo = &t; magnetDist = d; }
                if (!room && d < fullDist) { fullBag = &t; fullDist = d; }
            }
        }
        // Рядом с тем, у кого сумка полна, а взять некому, — сказать ему.
        if (blocked && !magnetTo && fullBag)
            blocked->push_back({ p->stack.itemId, p->stack.count, fullBag->e });
        if (magnetTo) {
            const glm::vec3 chest = magnetTo->pos + glm::vec3(0.f, 0.9f, 0.f);
            const glm::vec3 to = chest - tf->position;
            const f32 dist = glm::length(to);
            if (dist > 1e-3f) {
                // Чем ближе, тем быстрее: подлёт кончается рывком, а не
                // замедлением у самых ног.
                const f32 speed = 3.f + 10.f * (1.f - dist / MAGNET_RADIUS);
                tf->position += to / dist * std::min(dist, speed * dt);
                p->velocity = glm::vec3(0.f);
                p->onGround = false;
                v->linear   = glm::vec3(0.f);
                pulled = true;
            }
        }

        // Чанк под предметом не построен — мир о нём знает одно «камень
        // до потолка», и падение шло бы против него вверх: узелок, клад и
        // добыча босса, восстановленные вдали от игрока, всплывали к
        // потолку мира (аудит AA-готовности, WRT-004). Ждёт, как ждёт
        // тело игрока.
        const bool groundReady = world.isReadyAt((i32)std::floor(tf->position.x),
                                                 (i32)std::floor(tf->position.z));
        if (!pulled && !groundReady) v->linear = glm::vec3(0.f);

        // Лежащий пересматривает опору — по очереди, не каждый такт: блок
        // под ним выкопали — падает, а не висит в воздухе (WRT-004).
        if (!pulled && groundReady && p->onGround && ((reg.sim().tick + e.id) % 15u) == 0u) {
            world::VoxelReader rd(world);
            const u16 below = rd.at((i32)std::floor(tf->position.x),
                                    (i32)std::floor(tf->position.y - 0.05f),
                                    (i32)std::floor(tf->position.z));
            if (!world::blocks().isSolid(below)) p->onGround = false;
        }

        // ============================================================
        // Phase 15: физика с raycast-коллизией против вокселей
        // ============================================================
        if (!pulled && groundReady && !p->onGround) {
            // Гравитация
            p->velocity.y -= 20.f * dt;

            // Определяем шаг как velocity * dt
            glm::vec3 step = p->velocity * dt;
            f32 stepLen = glm::length(step);

            if (stepLen > 1e-5f) {
                glm::vec3 dir = step / stepLen;
                auto vhit = physics::raycastVoxels(world, tf->position, dir, stepLen);
                // Луч начат внутри твёрдого (на предмет поставили блок) —
                // стоит, а не ползёт на сотую блока против движения каждый
                // такт (WRT-004).
                if (vhit.hit && vhit.distance <= 0.f && vhit.normal == glm::ivec3(0)) {
                    p->velocity = glm::vec3(0.f);
                    p->onGround = true;
                    v->linear = p->velocity;
                    continue;
                }
                if (vhit.hit) {
                    // Подошли к блоку. Определяем, это пол или стена.
                    // Верхняя грань, на которую предмет опускается, — пол,
                    // хоть круто, хоть полого: прежде пол засчитывался
                    // только при крутом падении, и брошенное на стол
                    // полого отскакивало от столешницы, как от стены, и
                    // скатывалось на землю.
                    if (dir.y < 0.f && vhit.normal.y > 0.5f) {
                        // Пол
                        tf->position = glm::vec3(tf->position.x,
                                                 (f32)(vhit.block.y + 1) + 0.001f,
                                                 tf->position.z);
                        p->velocity = glm::vec3(0.f);
                        p->onGround = true;
                        v->linear = p->velocity;
                        continue;
                    }
                    // Стена — гасим горизонтальную скорость
                    tf->position += dir * (vhit.distance - 0.01f);
                    if (vhit.normal.x != 0) p->velocity.x = -p->velocity.x * 0.3f;
                    if (vhit.normal.z != 0) p->velocity.z = -p->velocity.z * 0.3f;
                    p->velocity.y = 0.f;
                    v->linear = p->velocity;
                    continue;
                }
            }

            tf->position += step;

            // Трение
            p->velocity.x *= std::exp(-4.f * dt);
            p->velocity.z *= std::exp(-4.f * dt);
            v->linear = p->velocity;
        }

        // Автоподбор
        if (takers.empty()) continue;
        if (p->pickDelay > 0.f) {
            p->pickDelay -= dt;
            continue;
        }

        // Берёт ближайший, до кого предмет дотягивается.
        const Taker* taker = nullptr;
        f32 bestD2 = p->pickupRadius * p->pickupRadius;
        for (const Taker& t : takers) {
            glm::vec3 d = tf->position - t.pos;
            d.y *= 0.5f;
            const f32 d2 = glm::dot(d, d);
            if (d2 <= bestD2) { taker = &t; bestD2 = d2; }
        }
        if (!taker) continue;
        const ecs::Entity playerEntity = taker->e;
        Inventory* inv = taker->inv;

        // ---- Монеты идут в КОШЕЛЁК ----
        //
        // Иначе они ложились в сумку предметом, которым нельзя ни
        // заплатить, ни воспользоваться: категория Currency в
        // item_use объявлена неиспользуемой. А золото в мире уже
        // лежало — тайник под руинами выдаёт от шестидесяти до
        // двухсот монет, и это была обещанная награда, на которую
        // нельзя купить ничего.
        if (p->stack.itemId == ITEM_GOLD_COIN) {
            if (auto* wal = reg.get<Wallet>(playerEntity)) {
                const u64 amount = p->currencyAmount > 0 ? p->currencyAmount
                                                         : (u64)p->stack.count;
                if (amount == 0) { toRemove.push_back(e); continue; }
                wal->receive(amount);
                // Монеты — в кошелёк: звенят монетой, а не предметом.
                world::soundFor(reg, reg.stableId(playerEntity), world::Sound::PickupCoin);
                if (picked) picked->push_back({ ITEM_GOLD_COIN, (u32)std::min<u64>(amount, 0xFFFFFFFFu),
                                                playerEntity });
                toRemove.push_back(e);
            }
            continue;
        }

        // Вид предмета запоминаем до того, как стек опустеет.
        const u16 pickedId = p->stack.itemId;
        auto res = inv->addStack(p->stack);
        if (res.added > 0) {
            p->stack.count -= res.added;
            if (p->stack.empty() || p->stack.count == 0) {
                toRemove.push_back(e);
            }
            // Цели вида «принести N таких-то». Функция
            // quests::notifyItemCollected существовала, но её никто не
            // вызывал: такие квесты можно было взять, набить полный
            // рюкзак нужного — и счётчик оставался в нуле.
            quests::notifyItemCollected(reg, (u32)playerEntity,
                                        pickedId, (i32)res.added);
            // Звук подбора: событие было написано, но не проигрывалось
            // нигде — предметы подбирались беззвучно.
            world::soundFor(reg, reg.stableId(playerEntity), world::Sound::PickupItem);
            if (picked) picked->push_back({ pickedId, (u32)res.added, playerEntity });
        }
    }

    for (ecs::Entity e : toRemove) reg.destroy(e);
}

} // namespace items
