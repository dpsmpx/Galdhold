/**
 * @file quest.cpp
 * @brief Квесты: шаблоны, процедурная генерация, журнал заданий.
 */
#include "quest.h"
#include "errands.h"
#include "quest_generator.h"
#include "../items/inventory.h"
#include "../items/item_def.h"
#include "../progression/progression.h"
#include "../progression/resource_regen.h"
#include "../ecs/components.h"
#include "../ecs/stable_id.h"
#include "../content/stable_kinds.h"
#include "../core/log.h"
#include "../mobs/mob_def.h"
#include "../mobs/spawner.h"
#include "../settlement/settlement.h"
#include "../world/features.h"
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

#include <algorithm>

namespace quests {

namespace {
std::atomic<u32> gQuestIdCounter{ 1 };
}

u32 nextQuestId() {
    return gQuestIdCounter.fetch_add(1, std::memory_order_relaxed);
}

void ensureQuestIdAbove(u32 id) {
    if (id == 0xFFFFFFFFu) return;
    const u32 wanted = id + 1;
    u32 cur = gQuestIdCounter.load(std::memory_order_relaxed);
    while (cur < wanted &&
           !gQuestIdCounter.compare_exchange_weak(cur, wanted,
                                                   std::memory_order_relaxed)) {}
}

bool QuestLog::addActive(ecs::Entity quest) {
    for (auto e : activeQuests) if (e == quest) return true;
    if (full()) return false;
    activeQuests.push_back(quest);
    return true;
}

void QuestLog::removeActive(ecs::Entity quest) {
    for (auto it = activeQuests.begin(); it != activeQuests.end(); ++it) {
        if (*it == quest) { activeQuests.erase(it); return; }
    }
}

void QuestLog::addHistory(const Quest& q) {
    history.push_back(q);
    if (history.size() > 30) {
        history.erase(history.begin());
    }
}

void QuestLog::clear() {
    activeQuests.clear();
    history.clear();
}

// ============================================================
// Прогресс
// ============================================================

// Внутренний апдейт: если progress достиг requiredCount — Completed.
static void checkCompletion(Quest& q) {
    if (q.state != QuestState::Active) return;
    if (q.tmpl.requiredCount <= 0) return;
    if (q.progress >= q.tmpl.requiredCount) {
        q.state = QuestState::Completed;
    }
}

bool notifyMobKilled(ecs::Registry& reg, u32 playerEntity,
                     u16 mobId, i32 amount)
{
    auto* log = reg.get<QuestLog>(playerEntity);
    if (!log) return false;

    bool changed = false;

    for (ecs::Entity qe : log->activeQuests) {
        auto* q = reg.get<Quest>(qe);
        if (!q) continue;
        if (q->state != QuestState::Active) continue;
        if (q->tmpl.type != QuestType::Kill) continue;
        if (q->tmpl.targetMobId != mobId) continue;

        q->progress += amount;
        checkCompletion(*q);
        changed = true;
    }
    return changed;
}

bool notifyFinisherReleased(ecs::Registry& reg, u32 playerEntity) {
    auto* log = reg.get<QuestLog>(playerEntity);
    if (!log) return false;
    bool changed = false;
    for (ecs::Entity qe : log->activeQuests) {
        auto* q = reg.get<Quest>(qe);
        if (!q || q->state != QuestState::Active || q->tmpl.type != QuestType::Release) continue;
        ++q->progress;
        checkCompletion(*q);
        changed = true;
    }
    return changed;
}

u16 carriedItemOf(const Quest& q) {
    if (q.tmpl.type == QuestType::Deliver) return q.tmpl.targetItemId;
    if (q.tmpl.type != QuestType::Collect) return items::ITEM_NONE;
    if (q.tmpl.targetItemId != items::ITEM_NONE) return q.tmpl.targetItemId;
    return items::items().blockToItem(q.tmpl.targetBlockId);
}

bool turnsInWith(const Quest& q, u64 speaker, const items::Inventory* inv) {
    if (q.tmpl.type == QuestType::Deliver) {
        if (q.state != QuestState::Active || q.partnerKey == 0 || !inv) return false;
        if (speaker != ecs::keyedStableId(content::STABLE_NPC, q.partnerKey)) return false;
        const u16 item = carriedItemOf(q);
        return item != items::ITEM_NONE && (i32)inv->countOf(item) >= q.tmpl.requiredCount;
    }
    return q.state == QuestState::Completed && (q.giverId == 0 || q.giverId == speaker);
}

namespace {

/// Жив ли раздатчик по записи его поселения: −1 — не знаем (деревни нет
/// в памяти, раздатчика нет в её списке), 0 — погиб, 1 — жив.
int giverAlive(const settlement::Settlements& all, const Quest& q) {
    if (q.giverId == 0 || q.villageId == settlement::NO_SETTLEMENT) return -1;
    const settlement::Settlement* home = all.find(q.villageId);
    if (!home) return -1;
    for (const settlement::Resident& r : home->residents)
        if (ecs::keyedStableId(content::STABLE_NPC, r.key) == q.giverId) return r.alive ? 1 : 0;
    return -1;
}

/// Выполненное поручение погибшего раздатчика засчитывается само
/// (решение автора 31 октября 2026): награда — как при сдаче, золото —
/// из казны его деревни, сколько в ней есть; беда, о которой оно, — с
/// ответом. Принесённое остаётся у игрока: отдать его некому.
void rewardForTheDead(ecs::Registry& reg, settlement::Settlements& all, QuestLog& log,
                      ecs::Entity player, ecs::Entity quest, std::vector<LostQuest>* lost) {
    Quest* q = reg.get<Quest>(quest);
    if (!q) return;
    payReward(reg, (u32)player, *q, all.find(q->villageId));
    q->state = QuestState::TurnedIn;
    if (lost) lost->push_back({ questTitle(*q), LostWhy::DoneForTheDead });
    log.addHistory(*q);
    log.removeActive(quest);
    reg.destroy(quest);
}

} // namespace

GrantedRewards payReward(ecs::Registry& reg, u32 playerEntity, const Quest& q,
                         settlement::Settlement* home) {
    const GrantedRewards got = grantRewards(reg, playerEntity, q);
    if (home) {
        if (got.gold > 0)
            home->take(items::ITEM_GOLD_COIN, (u32)std::min<u64>(got.gold, 0xFFFFFFFFull));
        home->touched = true;
        // Дело для деревни сделано — она это помнит (INTEG-003; решение
        // автора 2 ноября 2026): событие в журнале и участник в
        // помогавших. Память — у поселения, а не факелы у колодца: те
        // ставит и снимает кто угодно.
        if (auto* all = reg.service<settlement::Settlements>())
            all->helped(home->id, q.ownerId, q.id);
    }
    // Поручение о беде — ответ в журнал деревни (3.2.1, шаг 9): за
    // убитого ответили, дорогу очистили, звери притихли — угрозой это
    // больше не считается (settlement::situationOf), и стража уходит с
    // околицы.
    if (q.cause == QuestCause::Beasts || q.cause == QuestCause::Violence ||
        q.cause == QuestCause::Roads)
        if (auto* all = reg.service<settlement::Settlements>())
            all->answer(q.villageId, q.ownerId, q.causeKey,
                        q.cause == QuestCause::Beasts ? 0 : q.causeKey);
    return got;
}

void failQuest(ecs::Registry& reg, QuestLog& log, ecs::Entity quest, LostWhy why,
               std::vector<LostQuest>* lost) {
    Quest* q = reg.get<Quest>(quest);
    if (!q) return;
    q->state = QuestState::Failed;
    if (lost) lost->push_back({ questTitle(*q), why });
    log.addHistory(*q);
    log.removeActive(quest);
    reg.destroy(quest);
}

bool resolveGiverFate(ecs::Registry& reg, ecs::Entity player, std::vector<LostQuest>* lost) {
    auto* log = reg.get<QuestLog>(player);
    if (!log) return false;
    settlement::Settlements* all = reg.service<settlement::Settlements>();
    const mobs::Spawner* spawner = reg.service<mobs::Spawner>();
    bool changed = false;
    for (usize i = 0; i < log->activeQuests.size();) {
        const ecs::Entity qe = log->activeQuests[i];
        Quest* q = reg.get<Quest>(qe);
        if (!q) { ++i; continue; }
        // Глава «подземелье» — по месту, а не по удару.
        if (q->isStory() && q->state == QuestState::Active && spawner &&
            q->tmpl.targetMobId != 0 && q->tmpl.requiredCount > 0 &&
            mobs::mobRegistry().get(q->tmpl.targetMobId).isBoss) {
            const i32 sx = (i32)std::floor((f32)q->tmpl.targetLocation.x / (f32)world::SUPER_CHUNK_BLOCKS);
            const i32 sz = (i32)std::floor((f32)q->tmpl.targetLocation.z / (f32)world::SUPER_CHUNK_BLOCKS);
            if (spawner->bossDefeated(mobs::Spawner::siteKey(sx, sz))) {
                q->progress = q->tmpl.requiredCount;
                checkCompletion(*q);
                changed = true;
                LOGI("Сюжет: хозяин зала пал — глава выполнена (%s)", questTitle(*q).c_str());
            }
        }
        // Поручение погибшего раздатчика — проваленным в историю.
        // «Доставь» сдают получателю, и его судьбу решает tickErrands;
        // «защити» сдают раздатчику — оно здесь: tickErrands смотрит
        // только работника, и отбитое без раздатчика висело бы вечно.
        // Испытание стали сдаётся любому кузнецу, глава — любому
        // старейшине.
        const bool ownGiver = !q->isStory() && q->tmpl.type != QuestType::Release &&
                              q->tmpl.type != QuestType::Deliver;
        if (ownGiver && all && !q->isDone() && giverAlive(*all, *q) == 0) {
            releaseErrandWorker(reg, *q);
            if (q->state == QuestState::Completed) {
                LOGI("Quest done for the dead: %s — раздатчик погиб, награда пришла сама",
                     questTitle(*q).c_str());
                rewardForTheDead(reg, *all, *log, player, qe, lost);
            } else {
                LOGI("Quest failed: %s — раздатчик погиб", questTitle(*q).c_str());
                failQuest(reg, *log, qe, LostWhy::GiverDied, lost);
            }
            changed = true;
            continue;
        }
        ++i;
    }
    return changed;
}

bool syncCarriedProgress(ecs::Registry& reg, u32 playerEntity) {
    auto* log = reg.get<QuestLog>(playerEntity);
    const auto* inv = reg.get<items::Inventory>(playerEntity);
    if (!log || !inv) return false;

    bool changed = false;

    for (ecs::Entity qe : log->activeQuests) {
        auto* q = reg.get<Quest>(qe);
        if (!q) continue;
        const bool deliver = q->tmpl.type == QuestType::Deliver;
        if (q->tmpl.type != QuestType::Collect && !deliver) continue;
        if (q->state != QuestState::Active &&
            q->state != QuestState::Completed) continue;

        const u16 itemId = carriedItemOf(*q);
        if (itemId == items::ITEM_NONE) continue;

        const i32 have = (i32)std::min<u32>((u32)q->tmpl.requiredCount,
                                            inv->countOf(itemId));
        if (q->progress == have) continue;

        q->progress = have;
        changed = true;
        // «Доставь» выполненным не становится: его сдают получателю, пока
        // оно взято (turnsInWith), — счёт только для журнала.
        if (deliver) continue;

        // Состояние ходит в ОБЕ стороны. Потратил принесённое — цель
        // снова не выполнена, и журнал обязан это сказать, а не
        // держать зелёную галочку над пустой сумкой.
        if (have >= q->tmpl.requiredCount) {
            if (q->state == QuestState::Active) q->state = QuestState::Completed;
        } else if (q->state == QuestState::Completed) {
            q->state = QuestState::Active;
        }
    }
    return changed;
}

bool consumeCarried(ecs::Registry& reg, u32 playerEntity, const Quest& q) {
    if (q.tmpl.type != QuestType::Collect && q.tmpl.type != QuestType::Deliver) return true;

    auto* inv = reg.get<items::Inventory>(playerEntity);
    if (!inv) return false;

    const u16 itemId = carriedItemOf(q);
    if (itemId == items::ITEM_NONE) return false;

    const u16 need = (u16)std::max(0, q.tmpl.requiredCount);
    if (inv->countOf(itemId) < need) return false;

    return inv->removeItem(itemId, need) == need;
}

bool notifyItemCollected(ecs::Registry& reg, u32 playerEntity,
                         u16 blockId, i32 amount)
{
    // Прогресс «принеси» считает syncCarriedProgress по содержимому
    // сумки — там единственный источник истины. Здесь осталась
    // только немедленная сверка, чтобы счётчик не ждал следующего
    // кадра; складывать события сюда больше нельзя.
    (void)blockId;
    (void)amount;
    return syncCarriedProgress(reg, playerEntity);
}

bool notifyLocationReached(ecs::Registry& reg, u32 playerEntity,
                           const glm::ivec3& position)
{
    auto* log = reg.get<QuestLog>(playerEntity);
    if (!log) return false;

    bool changed = false;

    for (ecs::Entity qe : log->activeQuests) {
        auto* q = reg.get<Quest>(qe);
        if (!q) continue;
        if (q->state != QuestState::Active) continue;
        // Место — у «дойди» и у клада: докопался до тайника — нашёл
        // (прежде клад не закрывало ничто, аудит связности).
        if (q->tmpl.type != QuestType::Explore && q->tmpl.type != QuestType::Treasure) continue;

        const glm::ivec3& t = q->tmpl.targetLocation;
        i32 dx = position.x - t.x;
        i32 dz = position.z - t.z;
        i32 dy = position.y - t.y;
        f32 distSq = (f32)(dx*dx + dy*dy + dz*dz);
        f32 radius = (f32)q->tmpl.targetRadius;

        if (distSq <= radius * radius) {
            q->progress = std::max(q->tmpl.requiredCount, 1);
            checkCompletion(*q);
            changed = true;
        }
    }
    return changed;
}

bool isReadyToTurnIn(ecs::Registry& reg, ecs::Entity questEntity) {
    auto* q = reg.get<Quest>(questEntity);
    if (!q) return false;
    return q->state == QuestState::Completed;
}

} // namespace quests
