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
#include "../progression/abilities.h"
#include "../core/log.h"
#include "../data/toml.h"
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
    u8           count = 0;
};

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
        st.titles[i] = t.string("title", err);
        st.texts[i]  = t.string("text", err);
        c.title = st.titles[i].c_str();
        c.text  = st.texts[i].c_str();
        if (!t.has("goal")) t.fail(err, "goal", "обязательное поле не задано");
        c.goal = (StoryGoal)t.choice(
            "goal", { "next_village", "blight", "castle", "treasure", "lair",
                      "watchtower", "dungeon" },
            (u32)StoryGoal::NextVillage, err);
        c.type = c.goal == StoryGoal::Treasure ? QuestType::Treasure
               : c.goal == StoryGoal::Lair     ? QuestType::Kill
               : c.goal == StoryGoal::Dungeon  ? QuestType::Kill
               :                                 QuestType::Explore;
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

const StoryChapter& storyChapter(u8 index) {
    const Story& st = story();
    if (st.count == 0) {
        static const StoryChapter none{};
        return none;
    }
    if (index >= st.count) index = st.count - 1;
    return st.chapters[index];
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
        if (sp->chapter > 0 || sp->activeId != 0) return {};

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
    log->addActive(qe);
    LOGI("First steps: %s", questTitle(q).c_str());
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
                              const glm::ivec3& around)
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
                q.tmpl.targetMobId = mobs::mobIdForBiome(world::Plains, true, 0);
                switch (kind) {
                    case world::LairKind::Wolves:    q.tmpl.targetMobId = mobs::MOB_WOLF; break;
                    case world::LairKind::Skeletons: q.tmpl.targetMobId = mobs::MOB_SKELETON; break;
                    case world::LairKind::Goblins:   q.tmpl.targetMobId = mobs::MOB_GOBLIN; break;
                    case world::LairKind::Slimes:    q.tmpl.targetMobId = mobs::MOB_SLIME; break;
                    default: break;
                }
                q.tmpl.requiredCount = 8;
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
                    const auto d = world::dungeonAt(sx, sz, seed);
                    if (!d.exists || !bossAlive(reg, sx, sz)) continue;
                    const glm::ivec2 door = world::dungeonEntrance(d.center, d.seed);
                    if (!world::dungeonEntranceFits(gen, door.x, door.y)) continue;
                    const i64 ddx = d.center.x - around.x, ddz = d.center.z - around.z;
                    const i64 d2 = ddx * ddx + ddz * ddz;
                    if (d2 < best) { best = d2; cell = { sx, sz }; targeted = true; }
                }
            if (!targeted) break;
            const auto d = world::dungeonAt(cell.x, cell.y, seed);
            q.tmpl.targetLocation = d.center;
            q.tmpl.targetMobId = mobs::bossForDungeon(d.seed, d.slice);
            q.tmpl.requiredCount = 1;
            break;
        }
    }
    if (!targeted) return {};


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
