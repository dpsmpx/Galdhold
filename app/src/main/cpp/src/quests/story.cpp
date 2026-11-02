/**
 * @file story.cpp
 * @brief Квесты: сюжетная цепочка — главы, идущие одна за другой.
 */
#include "story.h"
#include "quest.h"
#include "../world/features.h"
#include "../world/slice.h"
#include "../mobs/spawner.h"
#include "../ecs/components.h"
#include "../items/item_def.h"
#include "../progression/abilities.h"
#include "../settlement/situation.h"
#include "../core/log.h"
#include "../data/toml.h"
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <string>

namespace quests {

namespace {

/// Главы и строки их текста: у главы — указатели сюда.
struct Story {
    StoryChapter chapters[STORY_CHAPTERS_MAX];
    std::string  titles[STORY_CHAPTERS_MAX];
    std::string  texts[STORY_CHAPTERS_MAX];
    std::string  replies[STORY_CHAPTERS_MAX];
    std::string  needTitles[STORY_CHAPTERS_MAX][(u32)StoryNeed::Count];
    std::string  needTexts[STORY_CHAPTERS_MAX][(u32)StoryNeed::Count];
    u8           count = 0;
};

/// Разделы исходов главы «нужда» в story.toml, в порядке StoryNeed.
constexpr const char* NEED_SECTIONS[(u32)StoryNeed::Count] = { "food", "goods", "beasts" };

Story& story() {
    static Story s;
    return s;
}

} // namespace

bool loadStory(const platform::Assets& assets, data::Errors& err) {
    const usize before = err.count();
    data::Document doc;
    if (!doc.load(assets, "content/story.toml", err)) return false;
    data::Table root = doc.root();

    Story& st = story();
    st = Story{};
    for (data::Table& t : root.tables("chapter", err)) {
        if (st.count >= STORY_CHAPTERS_MAX) {
            t.fail(err, "", "глав больше, чем держит цепочка");
            break;
        }
        const u8 i = st.count;
        StoryChapter& c = st.chapters[i];
        st.titles[i]  = t.string("title", err);
        st.texts[i]   = t.string("text", err);
        st.replies[i] = t.string("reply", err);
        c.title = st.titles[i].c_str();
        c.text  = st.texts[i].c_str();
        c.reply = st.replies[i].c_str();
        if (!t.has("goal")) t.fail(err, "goal", "обязательное поле не задано");
        c.goal = (StoryGoal)t.choice(
            "goal", { "next_village", "blight", "castle", "treasure", "lair",
                      "watchtower", "dungeon", "need" },
            (u32)StoryGoal::NextVillage, err);
        // «Нужда» — «принеси», пока не выдана: что выйдет на деле,
        // решает деревня при выдаче.
        c.type = c.goal == StoryGoal::Treasure ? QuestType::Treasure
               : c.goal == StoryGoal::Lair     ? QuestType::Kill
               : c.goal == StoryGoal::Dungeon  ? QuestType::Kill
               : c.goal == StoryGoal::Need     ? QuestType::Collect
               :                                 QuestType::Explore;
        c.freesVillage = t.boolean("frees_village", false, err);
        if (c.goal == StoryGoal::Need) {
            for (const std::string& key : t.strings("need_items", err)) {
                const u16 id = items::itemByKey(key);
                if (id == items::ITEM_NONE) t.fail(err, "need_items", "нет такого предмета: " + key);
                else c.needItems.push_back(id);
            }
            if (c.needItems.empty()) t.fail(err, "need_items", "нечего попросить принести");
            c.needBase     = (i32)t.integer("need_count_base", err);
            c.needPerLevel = (i32)t.integer("need_count_per_level", err);
            c.needBeasts   = (i32)t.integer("need_beasts", err);
            if (c.needBase < 0) t.fail(err, "need_count_base", "не меньше нуля");
            if (c.needPerLevel < 0) t.fail(err, "need_count_per_level", "не меньше нуля");
            if (c.needBase + c.needPerLevel < 1)
                t.fail(err, "need_count_per_level", "принести нужно хотя бы одно");
            if (c.needBeasts < 1) t.fail(err, "need_beasts", "хотя бы одного зверя");
            for (u32 v = 0; v < (u32)StoryNeed::Count; ++v) {
                data::Table nt = t.table(NEED_SECTIONS[v], err);
                st.needTitles[i][v] = nt.string("title", err);
                st.needTexts[i][v]  = nt.string("text", err);
                nt.finish(err);
            }
            for (u32 v = 0; v < (u32)StoryNeed::Count; ++v) {
                c.needTitle[v] = st.needTitles[i][v].c_str();
                c.needText[v]  = st.needTexts[i][v].c_str();
            }
        }
        if (!t.has("difficulty")) t.fail(err, "difficulty", "обязательное поле не задано");
        c.difficulty = (QuestDifficulty)t.choice(
            "difficulty", { "trivial", "easy", "normal", "hard", "epic" },
            (u32)QuestDifficulty::Easy, err);
        c.rewards.xp   = (u64)t.integer("xp", err);
        c.rewards.gold = (u32)t.integer("gold", err);
        c.rewards.reputationDelta   = (i32)t.integer("reputation", err);
        c.rewards.reputationFaction = factions::FactionId::Villagers;
        // Способность — не у каждой главы: поле по желанию.
        if (t.has("ability")) {
            const std::string id = t.string("ability", err);
            c.rewards.ability = progression::abilityById(id.c_str());
            if (c.rewards.ability == 0)
                t.fail(err, "ability", "нет такой способности (guard, parry, finisher, dash)");
        }
        t.finish(err);
        ++st.count;
    }
    if (st.count == 0) err.add(doc.name() + ": в цепочке нет ни одной главы");
    root.finish(err);

    const bool ok = err.count() == before;
    LOGI("Сюжет: из %s — %u глав%s", doc.name().c_str(), (unsigned)st.count,
         ok ? "" : ", с ошибками");
    return ok;
}

u8 storyChapterCount() { return story().count; }

const StoryChapter* storyNeedChapter() {
    const Story& st = story();
    for (u8 i = 0; i < st.count; ++i)
        if (st.chapters[i].goal == StoryGoal::Need) return &st.chapters[i];
    return nullptr;
}

const StoryChapter& storyChapter(u8 index) {
    const Story& st = story();
    if (st.count == 0) {
        static const StoryChapter none{};
        return none;
    }
    if (index >= st.count) index = st.count - 1;
    return st.chapters[index];
}

StoryNeed storyNeedOf(const Quest& q) {
    if (q.tmpl.type != QuestType::Collect) return StoryNeed::Beasts;
    return items::items().isFood(q.tmpl.targetItemId) ? StoryNeed::Food : StoryNeed::Goods;
}

const char* storyTitleOf(const Quest& q) {
    const StoryChapter& c = storyChapter(q.storyChapter);
    if (c.goal == StoryGoal::Need)
        if (const char* t = c.needTitle[(u32)storyNeedOf(q)]) return t;
    return c.title;
}

const char* storyTextOf(const Quest& q) {
    const StoryChapter& c = storyChapter(q.storyChapter);
    if (c.goal == StoryGoal::Need)
        if (const char* t = c.needText[(u32)storyNeedOf(q)]) return t;
    return c.text;
}

u32 releaseStoryOffer(ecs::Registry& reg, ecs::Entity player) {
    auto* sp = reg.get<StoryProgress>(player);
    if (!sp || sp->activeId == 0) return 0;
    if (const auto* log = reg.get<QuestLog>(player))
        for (const ecs::Entity qe : log->activeQuests)
            if (const auto* q = reg.get<Quest>(qe); q && q->id == sp->activeId) return 0;
    u32 dropped = 0;
    auto& pool = reg.pool<Quest>();
    for (usize i = 0; i < pool.size(); ++i) {
        const ecs::Entity qe = pool.entityAt((u32)i);
        const Quest* q = reg.get<Quest>(qe);
        if (q && q->id == sp->activeId && q->state == QuestState::Available) {
            dropped = qe.id;
            break;
        }
    }
    if (dropped != 0) reg.destroy(reg.fromId(dropped));
    LOGI("Сюжет: глава %u предложена и не взята — предложение снято",
         (unsigned)(sp->chapter + 1));
    sp->activeId = 0;
    return dropped;
}

bool storyFinished(ecs::Registry& reg, ecs::Entity player) {
    auto* sp = reg.get<StoryProgress>(player);
    return sp && sp->chapter >= storyChapterCount();
}

ecs::Entity offerFirstSteps(ecs::Registry& reg,
                            world::ChunkManager& world,
                            ecs::Entity player,
                            const glm::ivec3& around)
{
    auto* log = reg.get<QuestLog>(player);
    if (!log) return {};
    // Журнал не пуст — игроку есть чем заняться, и подсказывать
    // незачем. Это же условие бережёт от повторной выдачи.
    if (!log->activeQuests.empty()) return {};
    if (auto* sp = reg.get<StoryProgress>(player))
        if (sp->firstSteps || sp->chapter > 0 || sp->activeId != 0) return {};

    const auto& gen = world.generator();
    const u64 seed = world.seed();

    Quest q{};
    q.id          = nextQuestId();
    q.state       = QuestState::Active;   // принимать не у кого
    q.ownerId     = reg.stableId(player);
    q.tmpl.type   = QuestType::Explore;
    q.tmpl.difficulty   = QuestDifficulty::Easy;
    q.tmpl.giverFaction = factions::FactionId::Villagers;
    q.tmpl.requiredCount = 1;
    q.rewards.xp   = 40;
    q.rewards.gold = 25;

    // Ближайшая деревня — ЛЮБАЯ, включая ту, рядом с которой игрок
    // мог родиться: цель здесь «найти людей», а не «дойти до
    // соседей».
    const i32 sc0x = (i32)std::floor((f32)around.x / (f32)world::SUPER_CHUNK_BLOCKS);
    const i32 sc0z = (i32)std::floor((f32)around.z / (f32)world::SUPER_CHUNK_BLOCKS);
    i64 best = 900LL * 900LL;
    bool targeted = false;
    for (i32 dz = -3; dz <= 3; ++dz)
        for (i32 dx = -3; dx <= 3; ++dx) {
            const auto v = world::villageAt(sc0x + dx, sc0z + dz, seed, &gen);
            if (!v.exists) continue;
            const i64 ddx = v.center.x - around.x;
            const i64 ddz = v.center.z - around.z;
            const i64 d2 = ddx * ddx + ddz * ddz;
            if (d2 < best) { best = d2; q.tmpl.targetLocation = v.center;
                             targeted = true; }
        }

    if (targeted) {
        q.tmpl.targetRadius = 16;
        q.textSource = QuestTextSource::FirstStepVillage;
    } else {
        // Людей рядом нет — тогда первое дело: дерево. Голыми руками
        // его не срубить, и задание говорит, с чего начать: палки с
        // кроны, кремень из щебня, кремнёвый топорик.
        q.tmpl.type = QuestType::Collect;
        q.tmpl.targetBlockId = world::WOOD;
        q.tmpl.requiredCount = 4;
        q.textSource = QuestTextSource::FirstStepWood;
    }

    const ecs::Entity qe = reg.create();
    reg.add(qe, q);
    if (!log->addActive(qe)) { reg.destroy(qe); return {}; }
    // Выдана — один раз за мир, и после перезапуска (INTEG-008).
    auto* sp = reg.get<StoryProgress>(player);
    if (!sp) {
        reg.add(player, StoryProgress{});
        sp = reg.get<StoryProgress>(player);
    }
    if (sp) sp->firstSteps = true;
    LOGI("First steps: %s", questTitle(q).c_str());
    return qe;
}

bool firstStepsGiven(const ecs::Registry& reg, ecs::Entity player) {
    const auto* sp = reg.get<StoryProgress>(player);
    return sp && sp->firstSteps;
}

ecs::Entity offerResonanceTrial(ecs::Registry& reg, ecs::Entity player, u64 giver) {
    auto* log = reg.get<QuestLog>(player);
    if (!log) return {};
    // Одно испытание: взятое — в журнале, сданное — в истории.
    for (ecs::Entity qe : log->activeQuests)
        if (const Quest* q = reg.get<Quest>(qe); q && q->tmpl.type == QuestType::Release) return {};
    for (const Quest& h : log->history)
        if (h.tmpl.type == QuestType::Release) return {};

    Quest q{};
    q.id      = nextQuestId();
    q.state   = QuestState::Active;   // кузнец не спрашивает, а велит
    q.ownerId = reg.stableId(player);
    q.giverId = giver;
    q.tmpl.type          = QuestType::Release;
    q.tmpl.difficulty    = QuestDifficulty::Easy;
    q.tmpl.giverFaction  = factions::FactionId::Villagers;
    q.tmpl.requiredCount = 1;
    const ecs::Entity qe = reg.create();
    reg.add(qe, q);
    // Полный журнал — испытания нет, пока что-нибудь не сдано.
    if (!log->addActive(qe)) { reg.destroy(qe); return {}; }
    LOGI("Resonance trial: %s", questTitle(q).c_str());
    return qe;
}

namespace {

/// Как далеко от игрока место среза ещё годится в цель главы. Срез
/// занимает три ячейки сетки вдоль дороги, около восьмисот блоков:
/// ушедшего дальше глава ведёт к тому, что найдётся вокруг него.
constexpr i64 SLICE_REACH = 1100;

/// Место среза этой роли, если оно есть и недалеко.
const world::SliceSite* sliceSite(const world::SlicePlan& plan, world::SliceRole r,
                                  const glm::ivec3& around, i64 reach = SLICE_REACH) {
    const world::SliceSite& s = plan.at(r);
    if (!s.exists) return nullptr;
    const i64 dx = s.center.x - around.x, dz = s.center.z - around.z;
    return dx * dx + dz * dz <= reach * reach ? &s : nullptr;
}

/// Жив ли ещё босс подземелья в ячейке. Помнит это спавнер — служба
/// реестра; без него (проверки, ролик) босс считается живым.
bool bossAlive(const ecs::Registry& reg, i32 sx, i32 sz) {
    const mobs::Spawner* sp = reg.service<mobs::Spawner>();
    return !sp || !sp->bossDefeated(mobs::Spawner::siteKey(sx, sz));
}

} // namespace

ecs::Entity offerStoryChapter(ecs::Registry& reg,
                              world::ChunkManager& world,
                              ecs::Entity player,
                              const glm::ivec3& around,
                              settlement::SettlementId home)
{
    auto* sp = reg.get<StoryProgress>(player);
    if (!sp) {
        reg.add(player, StoryProgress{});
        sp = reg.get<StoryProgress>(player);
    }
    if (!sp) return {};
    if (sp->chapter >= storyChapterCount()) return {};   // всё пройдено
    if (sp->activeId != 0) return {};               // глава уже на руках

    const u8 ch = sp->chapter;
    const StoryChapter& def = storyChapter(ch);
    const auto& gen = world.generator();
    const u64 seed = world.seed();

    Quest q{};
    q.id           = nextQuestId();
    q.textSource   = QuestTextSource::Story;
    q.storyChapter = ch;
    q.state        = QuestState::Available;
    q.ownerId      = reg.stableId(player);
    q.tmpl.type    = def.type;
    q.tmpl.difficulty = def.difficulty;
    q.tmpl.giverFaction = factions::FactionId::Villagers;
    q.rewards      = def.rewards;
    // Дойти, подняться, докопаться — один шаг. Без него checkCompletion
    // глав-мест не закрывал (requiredCount 0), и цепочка стояла на
    // первой главе (аудит связности, 18 октября 2026); логово и
    // подземелье ставят своё ниже.
    q.tmpl.requiredCount = 1;

    const i32 sc0x = (i32)std::floor((f32)around.x / (f32)world::SUPER_CHUNK_BLOCKS);
    const i32 sc0z = (i32)std::floor((f32)around.z / (f32)world::SUPER_CHUNK_BLOCKS);

    // Цель ищется В МИРЕ. Не нашлась — главу не выдаём: отправлять
    // игрока туда, где ничего нет, хуже, чем не дать задания.
    const world::SlicePlan& slice = world::slicePlan(seed);
    bool targeted = false;
    switch (def.goal) {
        case StoryGoal::NextVillage: {
            // Деревня среза по ту сторону дороги — соседняя, а если
            // игрок стоит у неё, то стартовая.
            for (const world::SliceRole r : { world::SliceRole::NextVillage,
                                              world::SliceRole::StartVillage }) {
                const world::SliceSite* v = sliceSite(slice, r, around);
                if (!v) continue;
                const i64 ddx = v->center.x - around.x, ddz = v->center.z - around.z;
                if (ddx * ddx + ddz * ddz < 80LL * 80LL) continue;
                q.tmpl.targetLocation = v->center;
                targeted = true;
                break;
            }
            q.tmpl.targetRadius = 12;
            if (targeted) break;
            // Ближайшая деревня, кроме той, в которой стоим.
            i64 best = 900LL * 900LL;
            for (i32 dz = -3; dz <= 3; ++dz)
                for (i32 dx = -3; dx <= 3; ++dx) {
                    const auto v = world::villageAt(sc0x + dx, sc0z + dz,
                                                    seed, &gen);
                    if (!v.exists) continue;
                    const i64 ddx = v.center.x - around.x;
                    const i64 ddz = v.center.z - around.z;
                    const i64 d2 = ddx * ddx + ddz * ddz;
                    // Своя деревня не считается: до неё уже дошли.
                    if (d2 < 80LL * 80LL) continue;
                    if (d2 < best) { best = d2; q.tmpl.targetLocation = v.center;
                                     targeted = true; }
                }
            q.tmpl.targetRadius = 12;
            break;
        }
        case StoryGoal::Blight: {
            // Ближайший Чёрный лес. Ищем по сетке пореже: пятно
            // порчи в сотню блоков не проскочишь шагом в тридцать
            // два.
            i64 best = 1400LL * 1400LL;
            for (i32 dz = -44; dz <= 44; ++dz)
                for (i32 dx = -44; dx <= 44; ++dx) {
                    const i32 wx = around.x + dx * 32;
                    const i32 wz = around.z + dz * 32;
                    if (gen.biomeAt(wx, wz) != world::Blight) continue;
                    const i64 ddx = wx - around.x, ddz = wz - around.z;
                    const i64 d2 = ddx * ddx + ddz * ddz;
                    if (d2 < best) {
                        best = d2;
                        q.tmpl.targetLocation = { wx, gen.surfaceHeight(wx, wz), wz };
                        targeted = true;
                    }
                }
            q.tmpl.targetRadius = 16;
            break;
        }
        case StoryGoal::Castle: {
            // Круг поиска шире, чем у прочих глав, и намеренно:
            // замок стоит в одной ячейке из четырёх сотен, и в
            // тесном круге его попросту не окажется — глава тогда
            // не выдавалась бы никогда. Дорога к нему длинная, но
            // это третья глава, а не первая.
            i64 best = 3200LL * 3200LL;
            for (i32 dz = -12; dz <= 12; ++dz)
                for (i32 dx = -12; dx <= 12; ++dx) {
                    const auto c = world::castleAt(sc0x + dx, sc0z + dz,
                                                   seed, &gen);
                    if (!c.exists) continue;
                    const i64 ddx = c.center.x - around.x;
                    const i64 ddz = c.center.z - around.z;
                    const i64 d2 = ddx * ddx + ddz * ddz;
                    if (d2 < best) { best = d2; q.tmpl.targetLocation = c.center;
                                     targeted = true; }
                }
            q.tmpl.targetRadius = 20;
            break;
        }
        case StoryGoal::Treasure: {
            // Клад под руиной среза, иначе — ближайший.
            if (const world::SliceSite* r = sliceSite(slice, world::SliceRole::Ruin, around)) {
                const auto t = world::treasureAt(r->cell.x, r->cell.y, seed, &gen);
                if (t.exists) {
                    q.tmpl.targetLocation = t.center;
                    q.tmpl.targetRadius = 3;
                    targeted = true;
                    break;
                }
            }
            const auto t = world::nearestTreasure(around, seed, &gen, 1400);
            if (t.exists) {
                q.tmpl.targetLocation = t.center;
                q.tmpl.targetRadius = 3;
                targeted = true;
            }
            break;
        }
        case StoryGoal::Lair: {
            // Логово: бить надо того, кто в нём водится. Логово среза,
            // иначе — ближайшее.
            i64 best = 1200LL * 1200LL;
            world::LairKind kind = world::LairKind::None;
            if (const world::SliceSite* ls = sliceSite(slice, world::SliceRole::Lair, around)) {
                const auto l = world::lairAt(ls->cell.x, ls->cell.y, seed, &gen);
                if (l.exists) {
                    kind = l.kind;
                    q.tmpl.targetLocation = l.center;
                    best = -1;   // искать вокруг уже незачем
                }
            }
            for (i32 dz = -5; dz <= 5 && best >= 0; ++dz)
                for (i32 dx = -5; dx <= 5; ++dx) {
                    const auto l = world::lairAt(sc0x + dx, sc0z + dz,
                                                 seed, &gen);
                    if (!l.exists) continue;
                    const i64 ddx = l.center.x - around.x;
                    const i64 ddz = l.center.z - around.z;
                    const i64 d2 = ddx * ddx + ddz * ddz;
                    if (d2 < best) { best = d2; kind = l.kind;
                                     q.tmpl.targetLocation = l.center; }
                }
            if (kind != world::LairKind::None) {
                q.tmpl.targetMobId = mobs::Spawner::lairMobId(kind);
                if (q.tmpl.targetMobId == mobs::MOB_NONE)
                    q.tmpl.targetMobId = mobs::mobIdForBiome(world::Plains, true, 0);
                q.tmpl.requiredCount = 8;
                targeted = true;
            }
            break;
        }
        case StoryGoal::Need: {
            // Чего не хватает деревне раздатчика сейчас (С3, решение
            // автора 18 октября 2026). Принесённое ляжет на её склад
            // (npc::applyChoice, сдача), и нужда уйдёт на деле.
            const auto* all = reg.service<settlement::Settlements>();
            const settlement::Settlement* s =
                all && home != settlement::NO_SETTLEMENT ? all->find(home) : nullptr;
            if (!s) break;
            const settlement::Situation sit = settlement::situationOf(*s, &gen);
            // Еда — любая: жители едят то, чего на складе больше. Просят
            // посильную игроку, которой на складе меньше всего. Товар —
            // тот самый, если игрок может его добыть или сделать.
            u16 ask = items::ITEM_NONE;
            if (sit.need == settlement::Need::Food) {
                u32 least = ~0u;
                for (const u16 id : def.needItems)
                    if (items::items().isFood(id) && s->stockOf(id) < least) { least = s->stockOf(id); ask = id; }
            } else if (sit.need == settlement::Need::Goods &&
                       std::find(def.needItems.begin(), def.needItems.end(), sit.needItem) !=
                           def.needItems.end()) {
                ask = sit.needItem;
            }
            if (ask != items::ITEM_NONE) {
                q.tmpl.type = QuestType::Collect;
                q.tmpl.targetItemId = ask;
                q.tmpl.requiredCount = def.needBase + def.needPerLevel * std::max<i32>(1, sit.needLevel);
                targeted = true;
                break;
            }
            // Нужды, которую закроет игрок, нет — тогда звери из логова
            // по соседству: та же угроза, что держит стражу у околицы
            // (Threat::Beasts). У освобождённой деревни её уже нет.
            if (s->freed != 0) break;
            for (i32 dz = -1; dz <= 1 && !targeted; ++dz)
                for (i32 dx = -1; dx <= 1 && !targeted; ++dx) {
                    if (!dx && !dz) continue;
                    const auto l = world::lairAt(s->sx + dx, s->sz + dz, seed, &gen);
                    const u16 mob = l.exists ? mobs::Spawner::lairMobId(l.kind) : mobs::MOB_NONE;
                    if (mob == mobs::MOB_NONE) continue;
                    q.tmpl.type = QuestType::Kill;
                    q.tmpl.targetMobId = mob;
                    q.tmpl.targetLocation = l.center;
                    q.tmpl.requiredCount = def.needBeasts;
                    targeted = true;
                }
            break;
        }
        case StoryGoal::Watchtower: {
            // Башня стоит только в срезе — ищется на любом расстоянии.
            // Цель — площадка наверху: «дойти» считается в объёме, и
            // глава закрывается, только когда на башню поднялись.
            const world::SliceSite* t = sliceSite(slice, world::SliceRole::Watchtower, around,
                                                  1LL << 30);
            if (!t) break;
            const auto w = world::watchtowerAt(t->cell.x, t->cell.y, seed, &gen);
            if (!w.exists) break;
            q.tmpl.targetLocation = { w.center.x, w.center.y + world::WATCHTOWER_HEIGHT,
                                      w.center.z };
            q.tmpl.targetRadius = 5;
            targeted = true;
            break;
        }
        case StoryGoal::Dungeon: {
            // Подземелье среза, если его босс ещё жив; иначе ближайшее
            // подземелье со входом и живым боссом. Побеждённый босс не
            // возвращается — глава к нему не закрылась бы никогда.
            i64 best = 1400LL * 1400LL;
            glm::ivec2 cell{ 0 };
            if (const world::SliceSite* d = sliceSite(slice, world::SliceRole::Dungeon, around))
                if (bossAlive(reg, d->cell.x, d->cell.y)) {
                    cell = d->cell;
                    best = -1;
                    targeted = true;
                }
            for (i32 dz = -5; dz <= 5 && best >= 0; ++dz)
                for (i32 dx = -5; dx <= 5; ++dx) {
                    const i32 sx = sc0x + dx, sz = sc0z + dz;
                    const auto d = world::dungeonAt(sx, sz, seed, gen);
                    if (!d.exists || !bossAlive(reg, sx, sz)) continue;
                    const i64 ddx = d.center.x - around.x, ddz = d.center.z - around.z;
                    const i64 d2 = ddx * ddx + ddz * ddz;
                    if (d2 < best) { best = d2; cell = { sx, sz }; targeted = true; }
                }
            if (!targeted) break;
            const auto d = world::dungeonAt(cell.x, cell.y, seed, gen);
            q.tmpl.targetLocation = d.center;
            q.tmpl.targetMobId = mobs::bossForDungeon(d.seed, d.slice);
            q.tmpl.requiredCount = 1;
            break;
        }
    }
    if (!targeted) {
        // Деревне не о чем просить — глава «нужда» пропускается, и
        // цепочка идёт дальше: ждать, пока у деревни случится беда,
        // значило бы остановить сюжет.
        if (def.goal == StoryGoal::Need) {
            LOGI("Сюжет: глава %u — деревне не о чем просить, дальше", (unsigned)(ch + 1));
            ++sp->chapter;
            return offerStoryChapter(reg, world, player, around, home);
        }
        return {};
    }

    const ecs::Entity e = reg.create();
    reg.add(e, q);
    reg.add(e, ecs::Kind{ ecs::EntityKind::Item });
    sp->activeId = q.id;
    LOGI("Сюжет: выдана глава %u — %s", (unsigned)(ch + 1),
         questTitle(q).c_str());
    return e;
}

bool completeStoryChapter(ecs::Registry& reg, ecs::Entity player, u32 questId) {
    auto* sp = reg.get<StoryProgress>(player);
    if (!sp || sp->activeId != questId || questId == 0) return false;
    sp->activeId = 0;
    if (sp->chapter < storyChapterCount()) ++sp->chapter;
    return true;
}

} // namespace quests
