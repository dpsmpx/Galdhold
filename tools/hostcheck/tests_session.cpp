/**
 * @file tests_session.cpp
 * @brief Сеанс мира без окна: настоящий конвейер такта игры в проверке.
 *
 * Аудит AA-готовности (RC-01, TEST-001): проверки звали системы
 * поодиночке и своим порядком, а такт игры жил в main.cpp рядом с
 * Vulkan — межсистемные дефекты не краснели ни разу. Теперь мир игры —
 * game::WorldSession, и проверка гоняет тот же `tick`, что игра.
 */
#include "tests_common.h"
#include "game/world_session.h"
#include "world/day_cycle.h"
#include "npc/npc_spawner.h"
#include "npc/npc_ai.h"
#include "mobs/spawner.h"
#include "items/item_pickup.h"
#include "combat/components.h"
#include "combat/status_effects.h"
#include "factions/faction.h"
#include "npc/npc_def.h"
#include "npc/dialogue.h"
#include "player/player.h"
#include "player/player_command.h"
#include "books/book.h"
#include "save/save_manager.h"
#include "quests/quest.h"
#include "quests/quest_generator.h"
#include "quests/story.h"
#include "settlement/settlement.h"
#include "world/features.h"
#include "world/slice.h"
#include "world/particles.h"
#include "trade/trade.h"
#include "audio/audio_events.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr f32 TICK = 1.f / 60.f;

/// Сеанс мира на ровной арене (Arena, tests_common.h): пол на y = 40,
/// стоять на y = 41. Спавнеров нет — мир без тварей и жителей, чтобы
/// исход такта зависел от проверяемого, а не от случая.
struct SessionRig {
    Arena arena;
    game::WorldSession ws;
    bool ok = false;

    bool build() {
        world::blocks();
        items::items();
        if (!arena.build(0, 0)) return false;
        ws.worldSeed = 777;
        ws.world = std::move(arena.mgr);
        ok = true;
        return true;
    }

    /// Такты сеанса — тем же вызовом, что Engine::simTick.
    void run(std::vector<game::TickParticipant>& who, u32 ticks, game::TickReport& rep) {
        for (u32 i = 0; i < ticks; ++i) ws.tick(tick_++, TICK, who, rep);
    }

    u64 tick_ = 1;
};

} // namespace

void testWorldSessionTick() {
    group("сеанс мира: такт игры в проверке, без окна и Vulkan");
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    char m[192];

    SessionRig rig;
    check(rig.build(), "арена построена, мир собран без окна и рисования");
    if (!rig.ok) { jobs::gJobs.stop(); return; }
    game::WorldSession& ws = rig.ws;

    // ---- 1. Мир идёт тактами: часы, ключи случайности ----
    player::Player host;
    host.init(ws.registry, glm::vec3(0.5f, (f32)Arena::FLOOR + 1.05f, 0.5f));
    std::vector<game::TickParticipant> who(1);
    who[0].body = &host;
    game::TickReport rep;
    game::TickReport& rep_ = rep;
    const f64 t0 = ws.dayCycle.worldSeconds();
    rig.run(who, 60, rep);
    check(ws.dayCycle.worldSeconds() > t0, "сутки идут тактами сеанса");
    check(ws.registry.sim().tick == rig.tick_ - 1 && ws.registry.sim().seed == ws.worldSeed,
          "ключи случайности такта — зерно мира и номер такта");
    check(rep.participants.size() == 1 && rep.participants[0].who == host.entity(),
          "отчёт такта — по участнику");
    check(ws.participants_.size() == 1 && ws.participants_[0].entity == host.entity(),
          "системы мира видят участника из тел");

    // ---- 2. Тело живёт без команды (ARCH-001) ----
    //
    // Решение автора 30 октября 2026 «мир не стоит никогда»: у
    // участника открыт экран — команда пустая, а тело падает, тонет и
    // умирает в тот же такт. Два участника, один с явной командой
    // «стоять», другой с пустой — физика одна.
    {
        player::Player a, b;
        a.init(ws.registry, glm::vec3(4.5f, (f32)Arena::FLOOR + 12.f, 4.5f), 1);
        b.init(ws.registry, glm::vec3(-4.5f, (f32)Arena::FLOOR + 12.f, -4.5f), 2);
        std::vector<game::TickParticipant> two(2);
        two[0].body = &a;
        two[0].command.yaw = 0.3f;     // явная команда: смотреть, не двигаться
        two[1].body = &b;              // пустая: экран открыт
        rig.run(two, 120, rep);
        const f32 ya = a.controller.state().position.y;
        const f32 yb = b.controller.state().position.y;
        std::snprintf(m, sizeof(m), "без команды тело падает, как с командой: %.3f и %.3f "
                      "(пол — %d)", (double)ya, (double)yb, Arena::FLOOR + 1);
        check(std::fabs(ya - yb) < 1e-3f && yb < (f32)Arena::FLOOR + 2.f, m);
        check(rep.participants.size() == 2 && rep.participants[1].bodyUpdated,
              "тело без команды обновилось в такте");

        // Здоровье ноль под открытым экраном — смерть в тот же такт,
        // а не после закрытия экрана.
        if (auto* hp = ws.registry.get<ecs::Health>(b.entity())) {
            hp->current = 0.f;
            rig.run(two, 1, rep);
            check(b.dead && b.justDied, "без команды здоровье ноль — смерть в этом же такте");
        } else {
            check(false, "у участника есть здоровье");
        }
        // Второй участник жив и стоит: смерть одного не трогает другого.
        check(!a.dead, "смерть одного участника другого не трогает");
    }

    // ---- 3. Пустая команда — без действий ----
    {
        player::Player c;
        c.init(ws.registry, glm::vec3(0.5f, (f32)Arena::FLOOR + 1.05f, 8.5f), 3);
        std::vector<game::TickParticipant> one(1);
        one[0].body = &c;
        rig.run(one, 30, rep);
        const glm::vec3 p0 = c.controller.state().position;
        rig.run(one, 60, rep);
        const glm::vec3 p1 = c.controller.state().position;
        check(glm::length(glm::vec2(p1.x - p0.x, p1.z - p0.z)) < 1e-4f,
              "пустая команда не двигает участника");
    }

    // ---- 4. Смерть жителя — один раз (INTEG-004, S1) ----
    //
    // Житель, подожжённый игроком, горит дольше, чем живёт: прежде он
    // «умирал» каждый такт горения, и каждый такт снова падала
    // репутация его фракции — до −27 300 за одно убийство. Сценарий
    // идёт настоящим тактом сеанса (статусы, огонь, развитие), а не
    // вызовом одной функции.
    {
        const factions::FactionId fac = npc::npcRegistry().get(npc::NPC_TRADER).faction;
        const ecs::Entity villager = ws.registry.create();
        ws.registry.add(villager, ecs::Transform{ glm::vec3(2.5f, (f32)Arena::FLOOR + 1.f, 2.5f) });
        npc::NpcTag tag{};
        tag.id = npc::NPC_TRADER;
        ws.registry.add(villager, tag);
        ecs::Health hp{};
        hp.max = hp.current = 5.f;
        ws.registry.add(villager, hp);
        combat::StatusEffects se{};
        se.burnTime = 6.f;        // горит шесть секунд, а живёт меньше одной
        se.burnDps  = 8.f;
        se.lastAttacker = (u32)host.entity();
        ws.registry.add(villager, se);

        const factions::Reputation* rep = host.reputation();
        const i32 before = rep ? rep->get(fac) : 0;
        rig.run(who, 60 * 4, rep_);
        const i32 after = rep ? rep->get(fac) : 0;
        std::snprintf(m, sizeof(m), "житель сгорел: репутация фракции %d → %d (штраф — %d один раз)",
                      before, after, factions::REP_MURDER_PENALTY);
        check(rep && fac != factions::FactionId::None &&
                  after == before - factions::REP_MURDER_PENALTY, m);
        check(ws.registry.has<combat::Slain>(villager), "павший житель отмечен павшим");

        // По телу не проходит удар: ни урона, ни второй награды.
        combat::DamageInstance hit{};
        hit.amount = 50.f;
        hit.sourceEntity = (u32)host.entity();
        check(combat::applyDamage(ws.registry, villager, hit) == 0.f &&
                  rep->get(fac) == after,
              "удар по телу павшего ничего не даёт и ничего не стоит");
    }

    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Тело над непостроенным миром ждёт (аудит AA-готовности, RC-04:
// WRT-004, COMBAT-007, NPC-007).
//
// Незагруженный чанк читается «камнем до потолка», и шаг по нему
// выталкивал тело вверх: узелок павшего, клад и добыча босса после
// перезапуска всплывали к потолку мира, хозяин зала — из подземелья на
// поверхность, деревня — на крыши. Правило «не шагать, пока мир под
// тобой не построен» было только у игрока.
// ------------------------------------------------------------
void testBodiesWaitForGround() {
    group("тело над непостроенным миром: предмет, тварь и житель ждут");
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    char m[192];
    Arena arena;
    world::blocks();
    items::items();
    mobs::mobRegistry();
    npc::npcRegistry();
    check(arena.build(0, 0), "арена построена");
    if (!arena.mgr) { jobs::gJobs.stop(); return; }
    world::ChunkManager& wd = *arena.mgr;
    const f32 floorY = (f32)Arena::FLOOR + 1.f;
    const glm::vec3 far{ 5000.5f, 65.f, 5000.5f };   // чанка здесь нет
    check(!wd.isReadyAt((i32)far.x, (i32)far.z), "вдали чанк не построен");
    ecs::Registry reg;
    const f32 dt = 1.f / 60.f;
    const sim::ParticipantView nobody{ ecs::Entity{}, glm::vec3(0.f, floorY, 0.f) };

    // ---- Предмет ----
    items::ItemStack st{};
    st.itemId = items::ITEM_GOLD_COIN;
    st.count  = 5;
    const ecs::Entity bag = items::spawnPickup(reg, far, st);
    if (auto* pk = reg.get<items::ItemPickup>(bag)) { pk->waits = true; pk->currencyAmount = 5; }
    for (int i = 0; i < 3000; ++i) {
        reg.sim().tick = (u64)i;
        items::updatePickups(wd, reg, sim::one(nobody), dt);
    }
    const auto* btf = reg.get<ecs::Transform>(bag);
    std::snprintf(m, sizeof(m), "узелок над непостроенным чанком за 3000 тактов: y %.3f (был %.1f)",
                  btf ? (double)btf->position.y : -1.0, (double)far.y);
    check(btf && std::fabs(btf->position.y - far.y) < 0.02f, m);

    // ---- Лежащий предмет падает, когда блок под ним выкопали ----
    {
        const ecs::Entity stick = items::spawnPickup(reg, glm::vec3(3.5f, floorY + 0.5f, 3.5f),
                                                     items::ItemStack{ items::ITEM_STICK, 1 });
        for (int i = 0; i < 120; ++i) {
            reg.sim().tick = (u64)(4000 + i);
            items::updatePickups(wd, reg, sim::one(nobody), dt);
        }
        const auto* tf = reg.get<ecs::Transform>(stick);
        const f32 lay = tf ? tf->position.y : -1.f;
        wd.setVoxel(3, Arena::FLOOR, 3, world::AIR);
        for (int i = 0; i < 120; ++i) {
            reg.sim().tick = (u64)(5000 + i);
            items::updatePickups(wd, reg, sim::one(nobody), dt);
        }
        tf = reg.get<ecs::Transform>(stick);
        std::snprintf(m, sizeof(m), "лежал на %.2f, блок под ним выкопан — теперь %.2f",
                      (double)lay, tf ? (double)tf->position.y : -1.0);
        check(tf && lay > (f32)Arena::FLOOR && tf->position.y < lay - 0.5f, m);
    }

    // ---- Тварь и житель ----
    const ecs::Entity wolf = mobs::spawnMob(wd, reg, mobs::MOB_WOLF, glm::vec3(6.5f, floorY, 6.5f));
    const ecs::Entity guard = npc::spawnNpc(wd, reg, npc::NPC_GUARD, glm::vec3(-6.5f, floorY, -6.5f), 77);
    check(wolf.valid() && guard.valid(), "тварь и житель на арене");
    if (wolf.valid() && guard.valid()) {
        // Ушли за круг выгрузки: чанка под ними больше нет.
        reg.get<ecs::Transform>(wolf)->position  = far + glm::vec3(4.f, 0.f, 0.f);
        reg.get<ecs::Transform>(guard)->position = far + glm::vec3(-4.f, 0.f, 0.f);
        world::DayCycle day;
        for (int i = 0; i < 1200; ++i) {
            mobs::updateMobs(wd, reg, sim::one(nobody), dt);
            npc::updateNpcs(wd, reg, sim::one(nobody), day, dt);
        }
        const f32 yw = reg.get<ecs::Transform>(wolf)->position.y;
        const f32 yg = reg.get<ecs::Transform>(guard)->position.y;
        std::snprintf(m, sizeof(m), "20 с над непостроенным чанком: тварь y %.2f, житель y %.2f (были %.1f)",
                      (double)yw, (double)yg, (double)far.y);
        check(std::fabs(yw - far.y) < 0.05f && std::fabs(yg - far.y) < 0.05f, m);
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Два сеанса в одном процессе не видят друг друга (аудит AA-готовности,
// ARCH-004).
//
// Игра держит мир одним сеансом (Engine::session_), ролик и проверки —
// своими. Общий огонь процесса гасил мир игрока при запуске ролика, а
// поштучный сброс мира при смене забывал то, что появлялось позже
// списка. Теперь у каждого сеанса — свои реестр, огонь и правки, новый
// сеанс — чистый мир.
// ------------------------------------------------------------
void testTwoSessionsApart() {
    group("сеанс мира: два сеанса в одном процессе не видят друг друга");
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);

    SessionRig a;
    check(a.build(), "сеанс A — на арене");
    if (!a.ok) { jobs::gJobs.stop(); return; }
    game::WorldSession b;

    // Огонь — у сеанса и его реестра.
    const glm::ivec3 floor{ 2, Arena::FLOOR, 2 };
    check(a.ws.fire.ignite(*a.ws.world, floor, floor + glm::ivec3(0, 1, 0), 0, 0),
          "в A загорелось");
    check(a.ws.fire.liveCount() > 0 && b.fire.liveCount() == 0, "у B огня нет");
    check(a.ws.registry.service<world::FireField>() == &a.ws.fire &&
              b.registry.service<world::FireField>() == &b.fire,
          "огонь сервисом — свой у каждого реестра");

    // Сущности и правки — тоже свои.
    const ecs::Entity e = a.ws.registry.create();
    a.ws.registry.add(e, ecs::Transform{});
    a.ws.worldDelta.recordBlock(5, 41, 5, world::STONE, world::AIR);
    u16 got = 0;
    check(a.ws.registry.alive(e) && b.registry.pool<ecs::Transform>().size() == 0,
          "сущность A в реестре B не видна");
    check(a.ws.worldDelta.blockModAt(5, 41, 5, got) && !b.worldDelta.blockModAt(5, 41, 5, got),
          "правка мира A в B не видна");

    // Новый сеанс — чистый мир: то, что игра раньше сбрасывала поштучно.
    check(b.fresh && !b.firstStepsDone_ && b.playtime.seconds() == 0 && b.registry.pool<ecs::Transform>().size() == 0,
          "новый сеанс свежий: без такта, первой цели, времени и сущностей");
    std::vector<game::TickParticipant> nobody;
    game::TickReport rep;
    a.run(nobody, 1, rep);
    check(!a.ws.fresh, "такт снимает «свежий»");
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Загрузка того же слота — как в свежем процессе (аудит AA-готовности,
// RC-01: сценарная проверка; SAVE-001, WRT-001).
//
// Загрузка в игре — новый сеанс (Engine::makeWorld → WorldSession::
// build) и наложение на него (WorldSession::applyLoaded); проверка
// идёт той же дорогой. Мир A живёт и сохраняется; его сохранение
// кладётся в сеанс B, потом A играет дальше — горит, ранит героя,
// ломает и ставит блоки, — и то же сохранение кладётся в сеанс C. Всё,
// что сеанс уносил бы из прошлого мира процесса (общие таблицы,
// счётчики, сервисы), развело бы B и C. Перезапись из B и C — байт в
// байт, и сразу, и после одних и тех же тактов; перезапись из B —
// то же, что записал A.
// ------------------------------------------------------------
namespace {

/// Части сохранения слота и его метаданные — то, что сравнивается.
struct SavedWorld {
    bool ok = false;
    save::SlotMeta meta{};
    std::vector<save::CatalogPart> parts;
};

SavedWorld readBack(const save::SaveManager& mgr, const save::SaveSlot& sl) {
    SavedWorld out;
    save::LoadedSave loaded;
    if (mgr.read(sl, loaded) != save::SaveStatus::Ok) return out;
    out.ok = true;
    out.meta = loaded.meta;
    out.parts = std::move(loaded.parts);
    return out;
}

/// Чем расходятся два сохранения: пусто — ничем.
std::string differ(const SavedWorld& a, const SavedWorld& b) {
    char m[160];
    if (!a.ok || !b.ok) return "не прочитано";
    if (a.meta.seed != b.meta.seed || a.meta.playtimeSec != b.meta.playtimeSec ||
        a.meta.playerLevel != b.meta.playerLevel ||
        std::string(a.meta.worldName) != std::string(b.meta.worldName))
        return "метаданные слота";
    if (a.parts.size() != b.parts.size()) {
        std::snprintf(m, sizeof(m), "частей %zu и %zu", a.parts.size(), b.parts.size());
        return m;
    }
    for (usize i = 0; i < a.parts.size(); ++i) {
        const save::CatalogPart& x = a.parts[i];
        const save::CatalogPart& y = b.parts[i];
        if (x.name != y.name) return "часть " + x.name + " против " + y.name;
        if (x.body == y.body) continue;
        usize at = 0;
        while (at < x.body.size() && at < y.body.size() && x.body[at] == y.body[at]) ++at;
        std::snprintf(m, sizeof(m), "часть %s: %zu и %zu байт, первое расхождение — байт %zu",
                      x.name.c_str(), x.body.size(), y.body.size(), at);
        return m;
    }
    return {};
}

/// Мир вокруг точки достроен: игра достраивает его кадр за кадром
/// (ChunkManager::update), проверка — ждёт общим помощником подгрузки
/// (loadUntilReady), пока квадрат вокруг готов и задач больше нет.
bool settleAround(world::ChunkManager& w, const glm::vec3& at) {
    return loadUntilReady(w, at, (i32)std::floor(at.x), (i32)std::floor(at.z), 24.f);
}

/// Открыть сохранение слота в новом сеансе — как Engine::doLoad: прочитать,
/// построить мир с зерном сохранения, наложить.
bool openInto(const save::SaveManager& mgr, const save::SaveSlot& sl, game::WorldSession& ws,
              player::Player& who) {
    save::LoadedSave loaded;
    if (mgr.read(sl, loaded) != save::SaveStatus::Ok) return false;
    ws.build(loaded.meta.seed, 2);
    ws.enter(who);
    if (ws.applyLoaded(mgr, loaded, who) != save::SaveStatus::Ok) return false;
    return settleAround(*ws.world, who.controller.state().position);
}

void runTicks(game::WorldSession& ws, player::Player& who, u64& tick, u32 n,
              const player::PlayerCommand& c = {}, u32* edits = nullptr) {
    std::vector<game::TickParticipant> one(1);
    one[0].body = &who;
    one[0].command = c;
    game::TickReport rep;
    for (u32 i = 0; i < n; ++i) {
        ws.tick(tick++, TICK, one, rep);
        // Правки мира — по отчёту такта: разлом и установка блока.
        if (edits)
            for (const game::Cue& q : rep.cues)
                *edits += (q.kind == game::Cue::Kind::BlockBreak || q.kind == game::Cue::Kind::BlockPlace) ? 1u : 0u;
    }
}

/// Живое, что в сохранение не идёт, — огонь и тела по видам: утечка в
/// несохраняемое (SAVE-001) развела бы и их.
std::string liveCensus(game::WorldSession& ws) {
    char m[160];
    std::snprintf(m, sizeof(m), "огонь %u, тварей %zu, жителей %zu, предметов %zu",
                  (unsigned)ws.fire.liveCount(), ws.registry.pool<mobs::MobTag>().size(),
                  ws.registry.pool<npc::NpcAI>().size(), ws.registry.pool<items::ItemPickup>().size());
    return m;
}

} // namespace

void testSameSlotReloadIsFresh() {
    group("сеанс мира: загрузка того же слота — как в свежем процессе");
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    world::blocks();
    items::items();
    mobs::mobRegistry();
    npc::npcRegistry();
    char m[224];

    ::mkdir("build", 0777);
    ::mkdir("build/hostcheck", 0777);
    ::mkdir("build/hostcheck/slots_session", 0777);
    save::SaveManager mgr;
    mgr.init("build/hostcheck/slots_session");
    for (u32 p = 0; p < save::SaveSlotManager::NUM_PROFILES; ++p)
        for (u32 q = 0; q < save::SaveSlotManager::NUM_SLOTS; ++q)
            mgr.slots().slot(p, q).removeFiles();
    const save::SaveSlot slotA  = mgr.slots().slot(0, 0);
    const save::SaveSlot slotB  = mgr.slots().slot(0, 1);
    const save::SaveSlot slotC  = mgr.slots().slot(0, 2);
    const save::SaveSlot slotB2 = mgr.slots().slot(1, 0);
    const save::SaveSlot slotC2 = mgr.slots().slot(1, 1);

    constexpr u64 SEED = 0x5E55105EEDull;

    // ---- Мир A: живёт и сохраняется ----
    // Участник держит реестр своего сеанса и уходит раньше него.
    auto a = std::make_unique<game::WorldSession>();
    auto heroAOwn = std::make_unique<player::Player>();
    player::Player& heroA = *heroAOwn;
    a->build(SEED, 2);
    a->enter(heroA);
    check(settleAround(*a->world, a->playerSpawn), "мир A достроен вокруг точки появления");
    u64 tickA = 1;
    runTicks(*a, heroA, tickA, 240);
    // След героя в мире: правка рядом и находка в сумке.
    const glm::ivec3 at = glm::ivec3(glm::floor(heroA.controller.state().position)) + glm::ivec3(2, 0, 2);
    const u16 was = a->world->getVoxel(at.x, at.y, at.z);
    a->world->setVoxel(at.x, at.y, at.z, world::PLANK);
    a->worldDelta.recordBlock(at.x, at.y, at.z, world::PLANK, was);
    if (auto* inv = a->registry.get<items::Inventory>(heroA.entity()))
        inv->addItem(items::ITEM_STICK, 7);
    runTicks(*a, heroA, tickA, 60);
    check(a->saveTo(mgr, slotA, heroA) == save::SaveStatus::Ok, "мир A сохранён");
    const SavedWorld savedA = readBack(mgr, slotA);

    // ---- Сеанс B: то же сохранение, пока A свеж в памяти ----
    auto b = std::make_unique<game::WorldSession>();
    auto heroBOwn = std::make_unique<player::Player>();
    player::Player& heroB = *heroBOwn;
    check(openInto(mgr, slotA, *b, heroB), "сохранение A легло в новый сеанс B");
    check(!b->fresh, "наложенный сеанс — уже не свежий");
    check(b->saveTo(mgr, slotB, heroB) == save::SaveStatus::Ok, "B перезаписан");
    const SavedWorld savedB = readBack(mgr, slotB);
    std::string d = differ(savedA, savedB);
    std::snprintf(m, sizeof(m), "перезапись из B — то же, что записал A%s%s",
                  d.empty() ? "" : ": ", d.c_str());
    check(d.empty(), m);

    // ---- A играет дальше: огонь, рана, правки ----
    {
        const glm::ivec3 floor = at + glm::ivec3(0, -1, 0);
        a->fire.ignite(*a->world, floor, floor + glm::ivec3(0, 1, 0), 0, 0);
        if (auto* hp = a->registry.get<ecs::Health>(heroA.entity())) hp->current *= 0.5f;
        a->world->setVoxel(at.x, at.y, at.z, world::AIR);
        a->worldDelta.recordBlock(at.x, at.y, at.z, world::AIR, world::PLANK);
        runTicks(*a, heroA, tickA, 600);
    }

    // ---- Сеанс C: то же сохранение после игры в A ----
    auto c = std::make_unique<game::WorldSession>();
    auto heroCOwn = std::make_unique<player::Player>();
    player::Player& heroC = *heroCOwn;
    check(openInto(mgr, slotA, *c, heroC), "сохранение A легло в новый сеанс C");
    check(c->saveTo(mgr, slotC, heroC) == save::SaveStatus::Ok, "C перезаписан");
    const SavedWorld savedC = readBack(mgr, slotC);
    d = differ(savedB, savedC);
    std::snprintf(m, sizeof(m), "B и C из одного слота — байт в байт%s%s", d.empty() ? "" : ": ",
                  d.c_str());
    check(d.empty(), m);

    // Мир A уходит, как уходит прежний мир игры: участник, затем сеанс.
    heroAOwn.reset();
    a.reset();

    // ---- Одни и те же такты в B и C — один и тот же мир ----
    // Герой копает под собой, идёт и ставит блок: добыча, установка,
    // ходьба и задания тоже в счёт, и одинаково в обоих.
    u64 tickB = 1, tickC = 1;
    player::PlayerCommand dig{};
    dig.pitch = -1.3f;                 // в землю у ног
    dig.held = player::HOLD_BREAK;
    player::PlayerCommand walk{};
    walk.move = glm::vec2(0.f, 1.f);
    walk.yaw = 0.7f;
    walk.pitch = -0.9f;
    walk.held = player::HOLD_BREAK;
    player::PlayerCommand place{};
    place.pitch = -1.3f;
    place.pressed = player::PRESS_PLACE;
    u32 editsB = 0, editsC = 0;
    for (game::WorldSession* ws : { b.get(), c.get() }) {
        player::Player& h = ws == b.get() ? heroB : heroC;
        u64& t = ws == b.get() ? tickB : tickC;
        u32* e = ws == b.get() ? &editsB : &editsC;
        runTicks(*ws, h, t, 150, dig, e);
        runTicks(*ws, h, t, 140, walk, e);
        runTicks(*ws, h, t, 1, place, e);
        runTicks(*ws, h, t, 9, {}, e);
    }
    {
        const std::string lb = liveCensus(*b), lc = liveCensus(*c);
        std::snprintf(m, sizeof(m), "несохраняемое в B и C — одно: %s | %s", lb.c_str(), lc.c_str());
        check(lb == lc, m);
    }
    check(b->saveTo(mgr, slotB2, heroB) == save::SaveStatus::Ok &&
              c->saveTo(mgr, slotC2, heroC) == save::SaveStatus::Ok,
          "B и C после тактов перезаписаны");
    const SavedWorld savedB2 = readBack(mgr, slotB2);
    // Такты B что-то сделали — и это легло в сохранение: время игры
    // (метаданные) и часы мира (часть world) меняет любой такт, а
    // участника и регионы — только поступки героя (шаги, сорванное,
    // правки блоков). Голыми руками у ног он обламывает ветки с куста:
    // разлом в отчёте такта, ветки — в сумке.
    {
        auto acted = [](const SavedWorld& w) {
            std::vector<save::CatalogPart> out;
            for (const save::CatalogPart& p : w.parts)
                if (p.name.rfind("region_", 0) == 0 || p.name.rfind("participant_", 0) == 0) out.push_back(p);
            return out;
        };
        const std::vector<save::CatalogPart> r0 = acted(savedB), r1 = acted(savedB2);
        bool same = r0.size() == r1.size();
        for (usize i = 0; same && i < r0.size(); ++i)
            same = r0[i].name == r1[i].name && r0[i].body == r1[i].body;
        std::snprintf(m, sizeof(m), "такты B сделали дело: разломов и установок в B %u, в C %u, "
                      "участник и регионы в сохранении — другие", editsB, editsC);
        check(editsB > 0 && editsB == editsC && !same, m);
    }
    d = differ(savedB2, readBack(mgr, slotC2));
    std::snprintf(m, sizeof(m), "после 300 одинаковых тактов B и C — одно и то же%s%s",
                  d.empty() ? "" : ": ", d.c_str());
    check(d.empty(), m);

    for (u32 p = 0; p < save::SaveSlotManager::NUM_PROFILES; ++p)
        for (u32 q = 0; q < save::SaveSlotManager::NUM_SLOTS; ++q)
            mgr.slots().slot(p, q).removeFiles();
    // Участники, затем сеансы — до остановки планировщика: мир уходит,
    // пока задачи его чанков ещё есть кому доиграть.
    heroCOwn.reset();
    heroBOwn.reset();
    c.reset();
    b.reset();
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Швы систем держатся в живом мире, такт за тактом (аудит
// AA-готовности, RC-01: «инварианты швов после каждого такта»,
// 04-SYSTEM-DEPENDENCIES.md §3).
//
// Мир — настоящий, тем же сеансом, что у игры: деревня, её жители,
// твари, герой. Герой бродит, убивает жителя, дважды гибнет и
// возвращается; после каждого такта спрашивается то, что швы обещают:
// житель — не больше одной сущности, мёртвый в записи — ни одной;
// узелок смерти у участника — один; тела — в конечных координатах;
// журнал заданий — в пределе записи и без ссылок на исчезнувшие
// задания; память деревни о помощи растёт только сдачей (шов 11). В
// сценарии — ещё сделка у прилавка (шов 5: монеты и вещи не возникают и
// не пропадают), скачок времени при участнике у колодца (шов 12: угрозы
// суток — те же, что у деревни без участника) и дефекты реестра,
// сделанные красным прогоном: житель после разговора не застывает
// (NPC-001), поручение погибшего старосты уходит из журнала с причиной
// (INTEG-001), гибель героя не сжигает добычу босса и чужой узелок
// (INTEG-005).
// ------------------------------------------------------------
namespace {

struct SeamWatch {
    /// Житель мёртв в записи, а его сущность ещё стоит — тактов подряд.
    /// Такт-другой допустим: запись и мир расходятся до конца такта.
    std::map<u64, u32> deadButHere;
    std::string broken;
    u64 brokenAt = 0;
    u32 ticks = 0;
    /// Больше всего узелков смерти у одного участника за сценарий: шов 9
    /// виден, только если узелки были.
    int maxBundles = 0;
    /// Участники сценария: признак «узелки были» — только по их узелкам
    /// (подложенный чужой узелок его не даёт).
    std::vector<u64> heroes;
    /// Деревня сценария и кто помогал ей — на прошлом такте (шов 11).
    settlement::SettlementId village = settlement::NO_SETTLEMENT;
    std::vector<u64> helpers;

    void fail(u64 tick, const char* what) {
        if (!broken.empty()) return;
        broken = what;
        brokenAt = tick;
    }

    void after(game::WorldSession& ws, u64 tick) {
        ++ticks;
        if (!broken.empty()) return;
        ecs::Registry& reg = ws.registry;
        char m[200];

        // ---- Шов 1: житель — одна сущность, мёртвый — ни одной ----
        std::map<u64, int> living;
        std::map<u64, u32> dead;
        const settlement::Settlements* all = ws.npcSpawner ? &ws.npcSpawner->settlements() : nullptr;
        auto& npcs = reg.pool<npc::NpcTag>();
        for (usize i = 0; i < npcs.size(); ++i) {
            const ecs::Entity e = npcs.entityAt((u32)i);
            const npc::NpcTag* t = reg.get<npc::NpcTag>(e);
            if (!t || !t->persistKey || !npc::hasHome(*t) || reg.has<combat::Slain>(e)) continue;
            if (++living[t->persistKey] > 1) {
                std::snprintf(m, sizeof(m), "житель %llx — две живые сущности",
                              (unsigned long long)t->persistKey);
                fail(tick, m);
                return;
            }
            const settlement::Settlement* st = all ? all->find(t->home) : nullptr;
            const settlement::Resident* r = st ? st->resident(t->persistKey) : nullptr;
            if (r && !r->alive) {
                const auto was = deadButHere.find(t->persistKey);
                dead[t->persistKey] = was == deadButHere.end() ? 1u : was->second + 1u;
            }
        }
        deadButHere = std::move(dead);
        for (const auto& [key, n] : deadButHere)
            if (n > 2) {
                std::snprintf(m, sizeof(m), "житель %llx мёртв в записи, а сущность стоит %u тактов",
                              (unsigned long long)key, n);
                fail(tick, m);
                return;
            }

        // ---- Шов 9: узелок смерти — один на участника ----
        std::map<u64, int> bundles;
        auto& pickups = reg.pool<items::ItemPickup>();
        for (usize i = 0; i < pickups.size(); ++i) {
            const items::ItemPickup* pk = reg.get<items::ItemPickup>(pickups.entityAt((u32)i));
            if (!pk || pk->deathOf == 0) continue;
            const int n = ++bundles[pk->deathOf];
            if (std::find(heroes.begin(), heroes.end(), pk->deathOf) != heroes.end())
                maxBundles = std::max(maxBundles, n);
            if (n > 1) {
                fail(tick, "у участника два узелка смерти");
                return;
            }
        }

        // ---- Тела — в конечных координатах: NaN уходил в сохранение ----
        auto& bodies = reg.pool<ecs::Transform>();
        for (usize i = 0; i < bodies.size(); ++i) {
            const glm::vec3 p = bodies.get(bodies.entityAt((u32)i))->position;
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
                fail(tick, "сущность в бесконечных или NaN координатах");
                return;
            }
        }

        // ---- Шов 11: помощь помнят только по сдаче ----
        // Новый в списке помогавших — с событием «деревне помогли» от
        // него в журнале: память — от поступка, а не от обстановки.
        if (const settlement::Settlement* v = all ? all->find(village) : nullptr) {
            for (const u64 h : v->helpers) {
                if (std::binary_search(helpers.begin(), helpers.end(), h)) continue;
                bool helped = false;
                for (const settlement::Event& e : v->journal)
                    helped = helped || (e.type == settlement::EventType::Helped && e.source == h);
                if (!helped) {
                    fail(tick, "деревня «помнит помощь» без сдачи поручения");
                    return;
                }
            }
            helpers = v->helpers;
        }

        // ---- Шов 16 и 7: журнал в пределе записи, без сирот ----
        auto& logs = reg.pool<quests::QuestLog>();
        for (usize i = 0; i < logs.size(); ++i) {
            const quests::QuestLog* log = reg.get<quests::QuestLog>(logs.entityAt((u32)i));
            if (!log) continue;
            if (log->activeQuests.size() > quests::ACTIVE_QUESTS_MAX) {
                fail(tick, "журнал заданий больше предела записи");
                return;
            }
            for (const ecs::Entity q : log->activeQuests)
                if (!reg.alive(q)) {
                    fail(tick, "в журнале — задание, которого нет");
                    return;
                }
        }
    }
};

} // namespace

void testSeamsHoldInLiveWorld() {
    group("сеанс мира: швы систем держатся в живом мире, такт за тактом");
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    world::blocks();
    items::items();
    mobs::mobRegistry();
    npc::npcRegistry();
    char m[256];

    constexpr u64 SEED = 0x5EA1115EEDull;
    // Сеанс и участник — в своей области: уходят до остановки
    // планировщика, участник — раньше сеанса.
    {
        game::WorldSession ws;
        ws.build(SEED, 3);
        player::Player hero;

        // Деревня ближе всего к точке появления: швы жителей видны в ней.
        world::VillageSite site;
        glm::ivec2 cell{ 0 };
        {
            const i32 sx0 = (i32)std::floor(ws.playerSpawn.x / (f32)world::SUPER_CHUNK_BLOCKS);
            const i32 sz0 = (i32)std::floor(ws.playerSpawn.z / (f32)world::SUPER_CHUNK_BLOCKS);
            for (i32 r = 0; r < 10 && !site.exists; ++r)
                for (i32 a = -r; a <= r && !site.exists; ++a)
                    for (i32 b = -r; b <= r && !site.exists; ++b)
                        if (std::max(std::abs(a), std::abs(b)) == r) {
                            site = world::villageAt(sx0 + a, sz0 + b, SEED, &ws.world->generator());
                            cell = { sx0 + a, sz0 + b };
                        }
        }
        check(site.exists, "деревня у начала пути нашлась");
        const settlement::SettlementId villageId = settlement::settlementId(cell.x, cell.y);

        SeamWatch watch;
        watch.village = villageId;
        std::vector<game::TickParticipant> who(1);
        who[0].body = &hero;
        game::TickReport rep;
        u64 tick = 1;
        std::vector<quests::LostQuest> lostQuests;   // ушедшие из журнала за сценарий
        auto run = [&](u32 n, const player::PlayerCommand& c) {
            for (u32 i = 0; i < n; ++i) {
                who[0].command = c;
                ws.tick(tick, TICK, who, rep);
                watch.after(ws, tick);
                for (const quests::LostQuest& l : rep.participants[0].questsLost) lostQuests.push_back(l);
                ++tick;
                // Мир достраивается вокруг героя, как кадром в игре.
                if (tick % 6 == 0) {
                    ws.world->update(hero.controller.state().position);
                    (void)ws.world->pollMeshesReady();
                }
            }
        };
        // Живая сущность жителя с этим ключом (павшие — не в счёт).
        auto standing = [&](u64 key) {
            auto& pool = ws.registry.pool<npc::NpcTag>();
            for (usize i = 0; i < pool.size(); ++i) {
                const ecs::Entity e = pool.entityAt((u32)i);
                const npc::NpcTag* t = ws.registry.get<npc::NpcTag>(e);
                if (t && t->persistKey == key && !ws.registry.has<combat::Slain>(e)) return e;
            }
            return ecs::Entity{};
        };
        // Первый живой житель деревни, кроме `except`.
        auto anyResident = [&](u64 except) {
            auto& pool = ws.registry.pool<npc::NpcTag>();
            for (usize i = 0; i < pool.size(); ++i) {
                const ecs::Entity e = pool.entityAt((u32)i);
                const npc::NpcTag* t = ws.registry.get<npc::NpcTag>(e);
                if (t && npc::hasHome(*t) && t->persistKey && t->persistKey != except &&
                    !ws.registry.has<combat::Slain>(e))
                    return e;
            }
            return ecs::Entity{};
        };
        auto bundlesOf = [&](ecs::Entity e, u64& gold) {
            u32 n = 0;
            gold = 0;
            const u64 me = ws.registry.stableId(e);
            auto& pickups = ws.registry.pool<items::ItemPickup>();
            for (usize i = 0; i < pickups.size(); ++i) {
                const items::ItemPickup* pk = ws.registry.get<items::ItemPickup>(pickups.entityAt((u32)i));
                if (pk && pk->deathOf == me) {
                    ++n;
                    gold += pk->currencyAmount;
                }
            }
            return n;
        };

        // Сценарий — только в мире с деревней: иначе швам жителей не на
        // чем держаться (провал уже сказан выше).
        auto scenario = [&]() {
            const glm::vec3 well{ (f32)site.center.x + 2.5f,
                                  (f32)ws.world->generator().surfaceHeight(site.center.x + 2, site.center.z + 2) + 1.2f,
                                  (f32)site.center.z + 2.5f };
            // Участник — дорогой сеанса (WorldSession::enter), потом — к колодцу.
            ws.enter(hero);
            hero.controller.setPosition(well);
            if (auto* tf = ws.registry.get<ecs::Transform>(hero.entity())) tf->position = well;
            if (auto* inv = ws.registry.get<items::Inventory>(hero.entity())) inv->addItem(items::ITEM_STICK, 5);
            // Золото — чтобы у гибели был узелок (шов 9), а точка
            // возвращения — в стороне: иначе вернувшийся подобрал бы его.
            if (auto* w = hero.wallet()) w->receive(200);
            {
                const i32 hx = site.center.x + 12, hz = site.center.z + 12;
                const glm::vec3 home{ (f32)hx + 0.5f, (f32)ws.world->generator().surfaceHeight(hx, hz) + 1.05f,
                                      (f32)hz + 0.5f };
                if (!ws.registry.get<ecs::Respawn>(hero.entity())) ws.registry.add(hero.entity(), ecs::Respawn{});
                ws.registry.get<ecs::Respawn>(hero.entity())->point = home;
                ws.registry.get<ecs::Respawn>(hero.entity())->set = true;
            }
            check(settleAround(*ws.world, well), "мир вокруг деревни достроен");

            // ---- Деревня вселяется, герой стоит у колодца ----
            run(600, player::PlayerCommand{});
            const bool settled = anyResident(0).valid();
            check(settled, "жители вселились");

            // ---- Герой бродит по деревне ----
            for (u32 k = 0; k < 6; ++k) {
                player::PlayerCommand walk{};
                walk.move = glm::vec2(0.f, 1.f);
                walk.yaw = (f32)k * 1.05f;
                run(100, walk);
            }

            settlement::Settlements* towns = ws.npcSpawner ? &ws.npcSpawner->settlements() : nullptr;
            const u64 heroId = ws.registry.stableId(hero.entity());
            watch.heroes = { heroId };
            auto placeHero = [&](const glm::vec3& at) {
                hero.controller.setPosition(at);
                if (auto* tf = ws.registry.get<ecs::Transform>(hero.entity())) tf->position = at;
            };

            // ---- Шов 12: угрозы суток — не от близости участника ----
            // Четыреста суток проходят, пока герой стоит у колодца:
            // поселение догоняет их при нём. Те же сутки у той же деревни,
            // прожитые без участника, — те же унесённые угрозами. Шов — «при
            // невмешательстве»: скачок — до разговора, факела и сделки.
            if (towns) {
                const u32 day0 = ws.dayCycle.day();
                ws.dayCycle.reset(ws.dayCycle.timeOfDay(), day0 + 400);
                run(60, player::PlayerCommand{});
                settlement::Settlements alone;
                alone.setTime(ws.dayCycle.worldSeconds());
                const settlement::Settlement* a = alone.at(ws.world->generator(), cell.x, cell.y, SEED);
                const settlement::Settlement* l = towns->find(villageId);
                auto taken = [&](const settlement::Settlement* x) {
                    std::vector<std::pair<u64, u64>> out;
                    if (x)
                        for (const settlement::Event& e : x->journal)
                            if (e.type == settlement::EventType::TakenByBeasts ||
                                (e.type == settlement::EventType::ResidentKilled && e.source == 0))
                                out.push_back({ e.day, e.target });
                    return out;
                };
                const auto ta = taken(a), tl = taken(l);
                std::snprintf(m, sizeof(m), "400 суток при участнике у колодца: угрозы унесли %zu, без участника — %zu, "
                              "живых %u и %u", tl.size(), ta.size(), l ? l->alive() : 0u, a ? a->alive() : 0u);
                check(a && l && ta == tl && !tl.empty() && a->alive() == l->alive(), m);
            }

            // ---- NPC-001: житель, с которым поговорили, не застывает ----
            // «В разговоре» держал флаг жителя, который не снимался нигде:
            // житель стоял до ухода из мира. Разговор — у участника.
            {
                const ecs::Entity talker = anyResident(0);
                const npc::NpcTag* t = talker.valid() ? ws.registry.get<npc::NpcTag>(talker) : nullptr;
                check(t != nullptr, "есть с кем поговорить");
                if (t) {
                    if (const auto* tf = ws.registry.get<ecs::Transform>(talker))
                        placeHero(tf->position + glm::vec3(1.5f, 0.f, 0.f));
                    const u32 me = (u32)hero.entity();
                    const char* root = npc::npcRegistry().get(t->id).dialogueRoot;
                    const bool opened = npc::startDialogue(ws.registry, *ws.world, me, (u32)talker, root);
                    // Как у участника, начавшего разговор (Player::tryInteract).
                    if (auto* ai0 = ws.registry.get<npc::NpcAI>(talker); opened && ai0) {
                        ai0->state = npc::NpcAI::Talk;
                        ai0->stateTime = 0.f;
                    }
                    run(30, player::PlayerCommand{});
                    const auto* ai = ws.registry.get<npc::NpcAI>(talker);
                    const bool stood = ai && ai->state == npc::NpcAI::Talk;
                    npc::endDialogue(ws.registry, me);
                    placeHero(well);
                    run(240, player::PlayerCommand{});
                    ai = ws.registry.alive(talker) ? ws.registry.get<npc::NpcAI>(talker) : nullptr;
                    check(opened && stood && (!ai || ai->state != npc::NpcAI::Talk),
                          "житель стоит в разговоре, пока он открыт, а закрыт — живёт дальше (NPC-001)");
                }
            }

            // ---- Шов 11: факел у колодца памяти не даёт ----
            // Прежде деревня «помнила помощь» по факелам у колодца —
            // поставить их мог кто угодно (INTEG-003).
            {
                const i32 tx = site.center.x + 3, tz = site.center.z;
                const i32 ty = ws.world->generator().surfaceHeight(tx, tz) + 1;
                const u16 was = ws.world->getVoxel(tx, ty, tz);
                ws.world->setVoxel(tx, ty, tz, world::TORCH);
                ws.worldDelta.recordBlock(tx, ty, tz, world::TORCH, was);
                run(30, player::PlayerCommand{});
                check(towns && !towns->remembersHelp(villageId, heroId),
                      "факел героя у колодца — не помощь: деревня её не помнит");
            }

            // ---- Шов 5: сделка у прилавка — монеты и вещи не возникают и не пропадают ----
            {
                settlement::Settlement* market = towns ? towns->find(villageId) : nullptr;
                auto* inv = ws.registry.get<items::Inventory>(hero.entity());
                // Прилавки деревни — у торговца, кузнеца, знахаря и
                // старосты (у старосты — только книга, не со склада). К
                // каждому — подойти: цена — у прилавка (TooFar дальше).
                ecs::Entity shop{};
                u16 item = 0;
                u32 price = ~0u;
                usize counters = 0;
                {
                    std::vector<ecs::Entity> shops;
                    auto& pool = ws.registry.pool<trade::TradeInventory>();
                    for (usize i = 0; i < pool.size(); ++i) {
                        const ecs::Entity e = pool.entityAt((u32)i);
                        const npc::NpcTag* t = ws.registry.get<npc::NpcTag>(e);
                        if (t && t->home == villageId && !ws.registry.has<combat::Slain>(e)) shops.push_back(e);
                    }
                    counters = shops.size();
                    for (const ecs::Entity e : shops) {
                        if (const auto* tf = ws.registry.get<ecs::Transform>(e))
                            placeHero(tf->position + glm::vec3(1.f, 0.f, 0.f));
                        for (const trade::TradeEntry& en : ws.registry.get<trade::TradeInventory>(e)->entries) {
                            if (!en.isBuyable || !en.fromStock || !en.isSellable) continue;
                            const trade::Quote q = trade::quoteBuy(ws.registry, hero.entity(), e, en.itemId, 1);
                            if (q.result == trade::TradeResult::Ok && q.total < price) {
                                price = q.total;
                                item = en.itemId;
                                shop = e;
                            }
                        }
                    }
                }
                std::snprintf(m, sizeof(m), "у деревни есть прилавок с товаром со склада (прилавков %zu)", counters);
                check(shop.valid() && market && inv && hero.wallet(), m);
                if (shop.valid() && market && inv && hero.wallet()) {
                    if (const auto* tf = ws.registry.get<ecs::Transform>(shop))
                        placeHero(tf->position + glm::vec3(1.f, 0.f, 0.f));
                    auto coins = [&]() { return hero.wallet()->gold + market->stockOf(items::ITEM_GOLD_COIN); };
                    auto things = [&]() { return (u64)inv->countOf(item) + market->stockOf(item); };
                    const u64 coins0 = coins(), things0 = things(), bag0 = item ? inv->countOf(item) : 0;
                    const bool bought = item != 0 &&
                        trade::buy(ws.registry, hero.entity(), shop, item, 1) == trade::TradeResult::Ok;
                    const bool kept1 = coins() == coins0 && things() == things0 && inv->countOf(item) == bag0 + 1;
                    const bool sold = bought &&
                        trade::sell(ws.registry, hero.entity(), shop, item, 1) == trade::TradeResult::Ok;
                    const bool kept2 = coins() == coins0 && things() == things0 && inv->countOf(item) == bag0;
                    std::snprintf(m, sizeof(m), "сделка у прилавка (%s за %u): купил и продал — монеты %llu → %llu, "
                                  "вещи %llu → %llu", item ? items::itemKey(item) : "-", price,
                                  (unsigned long long)coins0, (unsigned long long)coins(),
                                  (unsigned long long)things0, (unsigned long long)things());
                    check(bought && kept1 && sold && kept2, m);
                    placeHero(well);
                    run(30, player::PlayerCommand{});
                }
            }

            // ---- INTEG-001: поручение погибшего раздатчика уходит из журнала ----
            // Прежде задание мёртвого старосты висело в журнале навсегда:
            // сдать его было некому.
            if (towns) {
                ecs::Entity elder{};
                auto& pool = ws.registry.pool<npc::NpcTag>();
                for (usize i = 0; i < pool.size() && !elder.valid(); ++i) {
                    const ecs::Entity e = pool.entityAt((u32)i);
                    const npc::NpcTag* t = ws.registry.get<npc::NpcTag>(e);
                    const settlement::Settlement* v = t ? towns->find(t->home) : nullptr;
                    const settlement::Resident* r = v ? v->resident(t->persistKey) : nullptr;
                    if (r && r->alive && r->job == settlement::Profession::Elder &&
                        !ws.registry.has<combat::Slain>(e))
                        elder = e;
                }
                check(elder.valid(), "староста в деревне есть");
                auto* log = ws.registry.get<quests::QuestLog>(hero.entity());
                if (elder.valid() && log) {
                    const npc::NpcTag tag = *ws.registry.get<npc::NpcTag>(elder);
                    if (const auto* tf = ws.registry.get<ecs::Transform>(elder))
                        placeHero(tf->position + glm::vec3(1.5f, 0.f, 0.f));
                    // Поручение (не глава сюжета: главу сдают любому
                    // старейшине) — тем, что выдаёт разговор: генератор,
                    // деревня раздатчика, в журнал взятым.
                    quests::QuestGenOptions o{};
                    o.giverId  = ws.registry.stableId(elder);
                    o.ownerId  = heroId;
                    o.giverPos = glm::ivec3(glm::floor(ws.registry.get<ecs::Transform>(elder)->position));
                    o.village  = towns->find(tag.home);
                    o.giverKey = tag.persistKey;
                    o.seed     = 0x1A7E6001u;
                    const ecs::Entity qe = quests::generateQuest(ws.registry, *ws.world, o);
                    quests::Quest* q = qe.valid() ? ws.registry.get<quests::Quest>(qe) : nullptr;
                    bool took = false;
                    if (q && !q->isStory()) {
                        q->villageId = tag.home;
                        q->state = quests::QuestState::Active;
                        took = log->addActive(qe);
                    }
                    const u32 qid = took ? q->id : 0;
                    lostQuests.clear();
                    towns->markDead(tag.home, tag.persistKey, 0);
                    placeHero(well);
                    run(120, player::PlayerCommand{});
                    bool gone = true;
                    for (const ecs::Entity q : log->activeQuests)
                        if (const auto* qq = ws.registry.get<quests::Quest>(q); qq && qq->id == qid) gone = false;
                    bool told = false;
                    for (const quests::LostQuest& l : lostQuests)
                        told = told || (l.why == quests::LostWhy::GiverDied || l.why == quests::LostWhy::DoneForTheDead);
                    std::snprintf(m, sizeof(m), "поручение старосты взято (%u), староста погиб — оно ушло из журнала "
                                  "и игроку сказано почему (INTEG-001)", qid);
                    check(took && gone && told, m);
                }
            }

            // ---- INTEG-005: смерть сжигает только свой узелок ----
            // Флаг «ждёт» держал четыре смысла: гибель героя сжигала и
            // добычу босса, и клад, и чужой узелок.
            ecs::Entity bossLoot{}, othersBundle{};
            {
                const i32 lx = site.center.x - 14, lz = site.center.z - 14;
                const glm::vec3 at{ (f32)lx + 0.5f, (f32)ws.world->generator().surfaceHeight(lx, lz) + 1.2f,
                                    (f32)lz + 0.5f };
                items::ItemStack loot{};
                loot.itemId = items::ITEM_IRON_INGOT;
                loot.count = 1;
                bossLoot = items::spawnPickup(ws.registry, at, loot);
                if (auto* pk = ws.registry.get<items::ItemPickup>(bossLoot)) pk->waits = true;
                items::ItemStack coin{};
                coin.itemId = items::ITEM_GOLD_COIN;
                coin.count = 10;
                othersBundle = items::spawnPickup(ws.registry, at + glm::vec3(2.f, 0.f, 0.f), coin);
                if (auto* pk = ws.registry.get<items::ItemPickup>(othersBundle)) {
                    pk->waits = true;
                    pk->deathOf = 0x5EA1u;   // узелок другого участника
                    pk->currencyAmount = 10;
                }
            }

            // ---- Герой гибнет дважды: узелок — только последний ----
            // До убийства жителя: стража потом бьёт героя (NPC-008), и
            // гибели было бы не сосчитать.
            for (u32 death = 0; death < 2; ++death) {
                const u64 before = hero.wallet() ? hero.wallet()->gold : 0;
                if (auto* hp = ws.registry.get<ecs::Health>(hero.entity())) hp->current = 0.f;
                run(1, player::PlayerCommand{});
                u64 inBundle = 0;
                const u32 n = bundlesOf(hero.entity(), inBundle);
                const u64 after = hero.wallet() ? hero.wallet()->gold : 0;
                std::snprintf(m, sizeof(m), "гибель %u: узелков героя %u, в нём %llu (было %llu, осталось %llu)",
                              death + 1, n, (unsigned long long)inBundle, (unsigned long long)before,
                              (unsigned long long)after);
                check(hero.dead && n == 1 && inBundle > 0 && inBundle == before - after, m);
                run(60 * 4 - 1, player::PlayerCommand{});   // пауза смерти — 2,5 с
                check(!hero.dead, "и вернулся");
            }

            check(ws.registry.alive(bossLoot) && ws.registry.alive(othersBundle),
                  "гибель героя не сожгла ни добычу босса, ни чужой узелок (INTEG-005)");

            // ---- Герой убивает жителя ----
            const ecs::Entity victim = anyResident(0);
            const npc::NpcTag* vt = victim.valid() ? ws.registry.get<npc::NpcTag>(victim) : nullptr;
            const u64 victimKey = vt ? vt->persistKey : 0;
            check(victim.valid(), "есть кого убить");
            if (victim.valid()) {
                combat::DamageInstance hit{};
                hit.amount = 1e4f;
                hit.sourceEntity = (u32)hero.entity();
                combat::applyDamage(ws.registry, victim, hit);
                run(300, player::PlayerCommand{});
                check(!standing(victimKey).valid(), "убитый житель больше не стоит в мире");
            }

            // ---- Житель мёртв в записи, а сущность ещё стоит ----
            // Смерть, записанная поселением мимо боя (голод, убийство вдали):
            // сущность обязана уйти из мира за такт-другой (шов 1).
            const ecs::Entity other = anyResident(victimKey);
            const npc::NpcTag* ot = other.valid() ? ws.registry.get<npc::NpcTag>(other) : nullptr;
            check(ot && ws.npcSpawner, "есть второй житель");
            if (ot && ws.npcSpawner) {
                const u64 key = ot->persistKey;
                check(ws.npcSpawner->settlements().markDead(ot->home, key, 0), "смерть записана в поселение");
                run(5, player::PlayerCommand{});
                check(!standing(key).valid(), "мёртвый в записи ушёл из мира за пять тактов");
            }
        };
        if (site.exists) scenario();

        std::snprintf(m, sizeof(m), "швы за %u тактов (узелков у участника — до %d): %s%s", watch.ticks,
                      watch.maxBundles, watch.broken.empty() ? "держатся" : watch.broken.c_str(),
                      watch.broken.empty() ? "" : " (такт ");
        if (!watch.broken.empty()) {
            const usize n = std::strlen(m);
            std::snprintf(m + n, sizeof(m) - n, "%llu)", (unsigned long long)watch.brokenAt);
        }
        check(site.exists && watch.broken.empty() && watch.ticks == (u32)(tick - 1) && watch.maxBundles >= 1, m);
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Сохранение в паузе смерти — дорогой сеанса (аудит AA-готовности, RC-01:
// сценарная проверка SAVE-006). testSaveDuringDeathPause держит записи
// игрока; здесь — то, что делает игра: гибель тактом мира, запись
// WorldSession::saveTo в паузе смерти, загрузка в новый сеанс
// (applyLoaded) и такты после неё. Второй цены нет: золото, счёт смертей
// и узелок — те же, герой — вернувшийся.
// ------------------------------------------------------------
void testDeathPauseReloadOnSession() {
    group("сеанс мира: запись в паузе смерти и загрузка — без второй цены (SAVE-006)");
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    world::blocks();
    items::items();
    mobs::mobRegistry();
    npc::npcRegistry();
    char m[256];

    ::mkdir("build", 0777);
    ::mkdir("build/hostcheck", 0777);
    ::mkdir("build/hostcheck/slots_death", 0777);
    save::SaveManager mgr;
    mgr.init("build/hostcheck/slots_death");
    const save::SaveSlot slot = mgr.slots().slot(0, 0);
    slot.removeFiles();

    auto bundles = [](ecs::Registry& r) {
        u32 n = 0;
        u64 gold = 0;
        auto& pool = r.pool<items::ItemPickup>();
        for (usize i = 0; i < pool.size(); ++i)
            if (const auto* pk = pool.get(pool.entityAt((u32)i)); pk && pk->deathOf != 0) {
                ++n;
                gold += pk->currencyAmount;
            }
        return std::pair<u32, u64>{ n, gold };
    };

    constexpr u64 SEED = 0xDEA7D5EEDull;
    u64 gold0 = 0;
    u32 deaths0 = 0;
    std::pair<u32, u64> bundle0{};
    {
        game::WorldSession a;
        player::Player hero;
        a.build(SEED, 2);
        a.enter(hero);
        if (auto* w = hero.wallet()) w->receive(200);
        check(settleAround(*a.world, a.playerSpawn), "мир A достроен");
        // Точка возвращения — в стороне от места гибели: иначе
        // вернувшийся стоял бы на своём узелке и подобрал бы его.
        {
            const i32 hx = (i32)std::floor(a.playerSpawn.x) + 12, hz = (i32)std::floor(a.playerSpawn.z) + 12;
            const glm::vec3 home{ (f32)hx + 0.5f, (f32)a.world->generator().surfaceHeight(hx, hz) + 1.05f,
                                  (f32)hz + 0.5f };
            if (!a.registry.get<ecs::Respawn>(hero.entity())) a.registry.add(hero.entity(), ecs::Respawn{});
            a.registry.get<ecs::Respawn>(hero.entity())->point = home;
            a.registry.get<ecs::Respawn>(hero.entity())->set = true;
        }
        u64 tick = 1;
        runTicks(a, hero, tick, 60);
        // Гибель — тактом мира: цена взята, возвращение ждёт.
        if (auto* hp = a.registry.get<ecs::Health>(hero.entity())) hp->current = 0.f;
        runTicks(a, hero, tick, 1);
        const auto* dc = a.registry.get<player::DeathCount>(hero.entity());
        check(hero.dead && dc && dc->fallen, "герой пал в такте, возвращение ждёт");
        gold0 = hero.wallet() ? hero.wallet()->gold : 0;
        deaths0 = dc ? dc->value : 0;
        bundle0 = bundles(a.registry);
        check(bundle0.first == 1 && bundle0.second > 0 && deaths0 == 1,
              "узелок с половиной золота лежит, смерть сочтена");
        check(a.saveTo(mgr, slot, hero) == save::SaveStatus::Ok, "запись в паузе смерти");
    }

    {
        game::WorldSession b;
        player::Player back;
        check(openInto(mgr, slot, b, back), "запись из паузы смерти легла в новый сеанс");
        const auto* dc = b.registry.get<player::DeathCount>(back.entity());
        check(dc && !dc->fallen && !back.dead, "загруженный — вернувшийся: метка «пал» снята");
        bool diedAgain = false;
        {
            std::vector<game::TickParticipant> one(1);
            one[0].body = &back;
            game::TickReport rep;
            for (u64 t = 1; t <= 60 * 4; ++t) {
                b.tick(t, TICK, one, rep);
                diedAgain = diedAgain || back.justDied;
            }
        }
        const auto* hp = b.registry.get<ecs::Health>(back.entity());
        const auto bundle1 = bundles(b.registry);
        std::snprintf(m, sizeof(m), "после загрузки: золото %llu → %llu, смертей %u → %u, узелков %u → %u "
                      "(в них %llu → %llu)",
                      (unsigned long long)gold0, (unsigned long long)(back.wallet() ? back.wallet()->gold : 0),
                      deaths0, dc ? dc->value : 0u, bundle0.first, bundle1.first,
                      (unsigned long long)bundle0.second, (unsigned long long)bundle1.second);
        check(!diedAgain && back.wallet() && back.wallet()->gold == gold0 && dc && dc->value == deaths0 &&
                  bundle1 == bundle0, m);
        check(hp && hp->current > 0.f && !back.dead, "вернувшийся жив и не гибнет второй раз");
    }
    slot.removeFiles();
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Первая цель — один раз за мир, и после перезапуска (аудит
// AA-готовности, INTEG-008; шов 10 из 04-SYSTEM-DEPENDENCIES.md §3).
//
// Признак «выдана» жил в процессе: сданная первая цель после каждого
// запуска игры выдавалась снова — «найди людей» тому, кто давно среди
// них, и награда из казны деревни раз за разом. Теперь признак — у
// участника (quests::StoryProgress::firstSteps) и едет в сохранении.
// Сценарий — дорогой сеанса: выдана тактом, сдана, мир записан и открыт
// в новом сеансе; такты нового сеанса её не выдают.
// ------------------------------------------------------------
void testFirstStepsOncePerWorld() {
    group("сеанс мира: первая цель — один раз за мир, и после перезапуска (INTEG-008)");
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    world::blocks();
    items::items();
    mobs::mobRegistry();
    npc::npcRegistry();
    char m[200];

    ::mkdir("build", 0777);
    ::mkdir("build/hostcheck", 0777);
    ::mkdir("build/hostcheck/slots_first", 0777);
    save::SaveManager mgr;
    mgr.init("build/hostcheck/slots_first");
    const save::SaveSlot slot = mgr.slots().slot(0, 0);
    slot.removeFiles();

    auto journal = [](game::WorldSession& ws, player::Player& who) {
        const auto* log = ws.registry.get<quests::QuestLog>(who.entity());
        return log ? log->activeQuests.size() : (usize)0;
    };

    constexpr u64 SEED = 0xF1257577E95ull;
    {
        game::WorldSession a;
        player::Player hero;
        a.build(SEED, 2);
        a.enter(hero);
        check(settleAround(*a.world, a.playerSpawn), "мир A достроен");
        // Первая цель выдаётся тактом, когда мир вокруг построен.
        u64 tick = 1;
        for (int i = 0; i < 600 && journal(a, hero) == 0; ++i) runTicks(a, hero, tick, 1);
        check(journal(a, hero) == 1 && quests::firstStepsGiven(a.registry, hero.entity()),
              "первая цель выдана тактом и отмечена у участника");
        // Сдана: из журнала — в историю.
        if (auto* log = a.registry.get<quests::QuestLog>(hero.entity()); log && !log->activeQuests.empty()) {
            const ecs::Entity qe = log->activeQuests.front();
            if (const auto* q = a.registry.get<quests::Quest>(qe)) log->addHistory(*q);
            log->removeActive(qe);
            a.registry.destroy(qe);
        }
        runTicks(a, hero, tick, 120);
        check(journal(a, hero) == 0, "сданная в этом процессе не выдаётся снова");
        check(a.saveTo(mgr, slot, hero) == save::SaveStatus::Ok, "мир со сданной первой целью записан");
    }

    {
        game::WorldSession b;
        player::Player back;
        check(openInto(mgr, slot, b, back), "мир открыт в новом сеансе — как после перезапуска");
        check(!b.firstStepsDone_ && quests::firstStepsGiven(b.registry, back.entity()),
              "признак «выдана» приехал с сохранением, а не из процесса");
        u64 tick = 1;
        runTicks(b, back, tick, 120);
        std::snprintf(m, sizeof(m), "после перезапуска за 2 с тактов в журнале %zu заданий", journal(b, back));
        check(journal(b, back) == 0, m);
    }
    slot.removeFiles();
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Клады открывают тела (2b98089e): место без тела — ролик, место кадра
// (TickParticipant::place) — рук не имеет. Правило живёт в такте сеанса:
// кладам даются только участники с телом (WorldSession::bodies_), а сам
// TreasureKeeper открывает клад дошедшему до места, кто бы он ни был.
// ------------------------------------------------------------
void testPlacesDoNotOpenTreasures() {
    group("сеанс мира: место без тела клада не открывает, тело — открывает");
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    world::blocks();
    items::items();
    mobs::mobRegistry();
    npc::npcRegistry();

    // Мир с руиной среза: под ней клад (как testStoryItemPlaces).
    u64 seed = 0;
    for (i32 k = 0; k < 16 && !seed; ++k) {
        const u64 s = (u64)(k + 3) * 0xD1342543DE82EF95ull + 0x2545F4914F6CDD1Dull;
        if (world::slicePlan(s).at(world::SliceRole::Ruin).exists) seed = s;
    }
    check(seed != 0, "мир с руиной среза нашёлся");
    if (!seed) return;
    {
        game::WorldSession ws;
        ws.build(seed, 1);
        const glm::ivec2 c = world::slicePlan(seed).at(world::SliceRole::Ruin).cell;
        const world::TreasureSite t = world::treasureAt(c.x, c.y, seed, &ws.world->generator());
        check(t.exists, "под руиной среза есть клад");
        if (t.exists) {
            const glm::vec3 inside{ (f32)t.center.x + 0.5f, (f32)t.center.y, (f32)t.center.z + 0.5f };
            auto lying = [&]() { return ws.registry.pool<items::ItemPickup>().size(); };
            game::TickReport rep;
            // Место без тела — в самом кладе.
            std::vector<game::TickParticipant> spot(1);
            spot[0].place = true;
            spot[0].at = inside;
            for (u64 k = 1; k <= 30; ++k) ws.tick(k, TICK, spot, rep);
            check(lying() == 0, "место без тела в кладе — клад закрыт");
            // Участник с телом — там же (мир вокруг не построен: тело ждёт
            // землю на месте, а клад видит его там). Открытие — по отчёту
            // такта: высыпанное герой тут же подбирает, на земле его нет.
            player::Player hero;
            hero.init(ws.registry, inside);
            std::vector<game::TickParticipant> body(1);
            body[0].body = &hero;
            bool opened = false;
            for (u64 k = 31; k <= 60; ++k) {
                ws.tick(k, TICK, body, rep);
                opened = opened || (!rep.participants.empty() && rep.participants[0].treasure);
            }
            check(opened, "тело в кладе — клад открыт, добыча высыпалась ему");
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Первая цель — и участнику, вошедшему в мир позже (Р3; проверяющий перед
// вливанием PR #220). Признак сеанса «всем выдана» ставился, как только
// цель получили бывшие в такте тела, и второй участник, пришедший потом,
// её уже не получал. Теперь такт спрашивает признак у каждого тела.
// ------------------------------------------------------------
void testFirstStepsForLateParticipant() {
    group("сеанс мира: первая цель — и участнику, вошедшему позже (Р3)");
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    world::blocks();
    items::items();
    mobs::mobRegistry();
    npc::npcRegistry();
    char m[200];
    {
        game::WorldSession ws;
        ws.build(0x1A7E5EEDull, 2);
        player::Player host, guest;
        ws.enter(host, 0);
        check(settleAround(*ws.world, ws.playerSpawn), "мир достроен");
        auto journal = [&](player::Player& who) {
            const auto* log = ws.registry.get<quests::QuestLog>(who.entity());
            return log ? log->activeQuests.size() : (usize)0;
        };
        std::vector<game::TickParticipant> one(1);
        one[0].body = &host;
        game::TickReport rep;
        u64 tick = 1;
        for (int i = 0; i < 600 && journal(host) == 0; ++i) ws.tick(tick++, TICK, one, rep);
        check(journal(host) == 1 && quests::firstStepsGiven(ws.registry, host.entity()),
              "хозяин получил первую цель");

        // Второй участник входит в мир, когда хозяин уже при цели.
        ws.enter(guest, 1);
        std::vector<game::TickParticipant> two(2);
        two[0].body = &host;
        two[1].body = &guest;
        for (int i = 0; i < 600 && journal(guest) == 0; ++i) ws.tick(tick++, TICK, two, rep);
        for (int i = 0; i < 120; ++i) ws.tick(tick++, TICK, two, rep);
        std::snprintf(m, sizeof(m), "вошедший позже получил первую цель: у хозяина %zu, у гостя %zu",
                      journal(host), journal(guest));
        check(journal(host) == 1 && journal(guest) == 1 &&
                  quests::firstStepsGiven(ws.registry, guest.entity()), m);
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Звук и осколки такта — событиями отчёта (аудит AA-готовности, RC-01).
//
// Такт сеанса сам пускал звук и осколки, и мир без окна (проверки, soak)
// их пускал тоже. Теперь удар, разлом и установка блока, сбор рукой и
// рвущаяся паутина — события отчёта (game::Cue), а проигрывает их тот, у
// кого есть окно (game::playCues: игра и ролик).
// ------------------------------------------------------------
void testTickCuesAreReported() {
    group("сеанс мира: звук и осколки такта — событиями отчёта");
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    {
        SessionRig rig;
        check(rig.build(), "арена построена");
        if (rig.ok) {
            game::WorldSession& ws = rig.ws;
            // Под ногами — земля: голыми руками её берут.
            ws.world->setVoxel(0, Arena::FLOOR, 0, world::DIRT);
            player::Player hero;
            hero.init(ws.registry, glm::vec3(0.5f, (f32)Arena::FLOOR + 1.05f, 0.5f));
            std::vector<game::TickParticipant> who(1);
            who[0].body = &hero;
            game::TickReport rep;
            rig.run(who, 30, rep);   // встал на землю

            who[0].command.pitch = -1.5f;   // в землю у ног
            who[0].command.held = player::HOLD_BREAK;
            game::TickReport all;
            u32 hits = 0, breaks = 0;
            for (int i = 0; i < 240 && breaks == 0; ++i) {
                rig.run(who, 1, rep);
                for (const game::Cue& c : rep.cues) {
                    all.cues.push_back(c);
                    hits += c.kind == game::Cue::Kind::BlockHit;
                    breaks += c.kind == game::Cue::Kind::BlockBreak && c.block == world::DIRT;
                }
            }
            char m[160];
            std::snprintf(m, sizeof(m), "удары и разлом — в отчёте такта: ударов %u, разломов %u", hits, breaks);
            check(hits > 0 && breaks == 1, m);
            // Осколки разлома высыпает тот, у кого окно, — по отчёту. Пул
            // — с чистого листа: без кадров осколки прежних проверок не
            // гаснут, и полный пул затирал бы живых, не прибавляя счёта.
            // Сам такт осколков не пускает: за такты их не прибавилось.
            world::particles().reset();
            rig.run(who, 1, rep);
            const usize before = world::particles().liveCount();
            check(before == 0, "сам такт осколков не высыпает");
            game::playCues(all);
            check(world::particles().liveCount() > before, "проигранный отчёт высыпает осколки");

            // Звук систем такта глубже удара — тоже событием (RC-01):
            // прыжок героя в такте сеанса не звучит, а ложится в отчёт;
            // звучит он у того, кто проиграл отчёт.
            audio::AudioEngine snd;              // без init(): поток не нужен
            audio::events().setEngine(&snd);
            audio::events().uiBack();            // метка: последнее, что прозвучало
            player::PlayerCommand jump{};
            jump.pressed = player::PRESS_JUMP;
            game::TickReport hop;
            bool jumped = false;
            // Жмёт прыжок каждый такт, пока не прыгнет: после разлома он
            // мог ещё падать в яму.
            for (int i = 0; i < 120 && !jumped; ++i) {
                who[0].command = jump;
                rig.run(who, 1, hop);
                for (const game::Cue& c : hop.cues)
                    jumped = jumped || (c.kind == game::Cue::Kind::Sound && c.sound == world::Sound::Jump);
            }
            who[0].command = player::PlayerCommand{};
            const bool quiet = audio::events().lastSound() == audio::SOUND_UI_BACK;
            // Проигрывается прыжок из отчёта (за ним в том же такте мог
            // быть и другой звук — последний услышанный был бы им).
            game::TickReport all2;
            for (const game::Cue& c : hop.cues)
                if (c.kind == game::Cue::Kind::Sound && c.sound == world::Sound::Jump) all2.cues.push_back(c);
            game::playCues(all2);
            const bool heard = audio::events().lastSound() == audio::SOUND_JUMP;
            audio::events().setEngine(nullptr);
            check(jumped && quiet && heard,
                  "прыжок — событием отчёта: в такте не звучит, звучит проигранный отчёт");
        }
    }
    world::particles().reset();
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Тело вне мира — на поверхность, и запись видит его там же
// ------------------------------------------------------------
//
// Покрытие 2 ноября 2026 (TEST-004): спасение из-под мира и из-над
// него в такте сеанса не исполняла ни одна проверка. А оно ставило на
// место только контроллер — сущность, чьё место читает запись, до
// следующего такта оставалась внизу (или в NaN), и сохранение между
// тактами несло бы именно это. NaN в месте до такта (из записи) тело
// не спасал вовсе: оно ждало землю без конца.
void testBodyRescuedIntoWorld() {
    group("сеанс мира: тело вне мира — на поверхность, и в записи тоже");
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    {
        SessionRig rig;
        check(rig.build(), "арена построена");
        if (rig.ok) {
            game::WorldSession& ws = rig.ws;
            player::Player hero;
            hero.init(ws.registry, glm::vec3(0.5f, (f32)Arena::FLOOR + 1.05f, 0.5f));
            std::vector<game::TickParticipant> who(1);
            who[0].body = &hero;
            game::TickReport rep;
            rig.run(who, 30, rep);   // встал на пол арены

            // Куда спасение ставит: на поверхность по генератору в той же
            // клетке, где тело оказалось после физики такта.
            auto rescuedAs = [&](const char* where, const glm::vec3& from) {
                hero.controller.setPosition(from);
                rig.run(who, 1, rep);
                const glm::vec3 at = hero.controller.state().position;
                const auto* tf = ws.registry.get<ecs::Transform>(hero.entity());
                const f32 surf = (f32)ws.world->generator().surfaceHeight((i32)std::floor(at.x),
                                                                          (i32)std::floor(at.z));
                const bool onTop = std::isfinite(at.y) && std::fabs(at.y - (surf + 1.5f)) < 1e-3f &&
                                   std::fabs(at.x - from.x) < 1.f && std::fabs(at.z - from.z) < 1.f;
                const bool same = tf && glm::length(tf->position - at) < 1e-3f;
                char m[200];
                std::snprintf(m, sizeof(m), "%s: тело на поверхности (y %.1f при %.1f) — %s, сущность там же — %s",
                              where, (double)at.y, (double)(surf + 1.5f), onTop ? "да" : "нет",
                              same ? "да" : "нет");
                check(onTop && same, m);
            };
            rescuedAs("ниже мира", glm::vec3(3.5f, -30.f, 2.5f));
            rig.run(who, 30, rep);
            rescuedAs("выше мира", glm::vec3(-4.5f, (f32)world::CHUNK_SIZE_Y + 100.f, 5.5f));

            // NaN в месте ещё до такта — как его оставило бы наложение
            // такой записи (applyLoaded: контроллер — из сущности). По NaN
            // не узнать, построен ли чанк, и тело ждало бы землю без конца;
            // теперь оно сразу встаёт на поверхность у последнего
            // конечного места, и физика того же такта идёт.
            rig.run(who, 30, rep);
            const glm::vec3 last = hero.controller.state().position;
            const glm::vec3 nan{ std::nanf(""), std::nanf(""), std::nanf("") };
            hero.controller.setPosition(nan);
            if (auto* tf = ws.registry.get<ecs::Transform>(hero.entity())) tf->position = nan;
            rep = game::TickReport{};
            rig.run(who, 1, rep);
            const glm::vec3 at = hero.controller.state().position;
            const auto* tf = ws.registry.get<ecs::Transform>(hero.entity());
            const f32 surf = (f32)ws.world->generator().surfaceHeight((i32)std::floor(last.x),
                                                                      (i32)std::floor(last.z));
            const bool back = std::isfinite(at.x) && std::isfinite(at.y) && std::isfinite(at.z) &&
                              std::fabs(at.x - last.x) < 1.f && std::fabs(at.z - last.z) < 1.f &&
                              std::fabs(at.y - (surf + 1.5f)) < 0.5f;
            check(back && tf && glm::length(tf->position - at) < 1e-3f && rep.participants.size() == 1 &&
                      rep.participants[0].bodyUpdated,
                  "NaN в месте до такта: тело — на поверхности у последнего места, сущность там же, "
                  "физика такта шла");
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Злость босса — по беде деревень вокруг его зала, в сеансе
// ------------------------------------------------------------
//
// Покрытие 2 ноября 2026 (TEST-004): функцию, которую сеанс отдаёт
// спавнеру (WorldSession::populate → Spawner::setBossWrath), не
// исполняла ни одна проверка — была только сверка текста исходника.
// Здесь — она сама, на службах сеанса: у спокойной деревни босс
// спокоен, убитый житель (насилие) его злит, дальний зал — не трогает.
void testBossWrathFromVillageTrouble() {
    group("сеанс мира: злость босса — по беде деревень вокруг зала");
    world::blocks();
    constexpr u64 SEED = 0xB055;
    game::WorldSession ws;
    ws.worldSeed = SEED;
    ws.world = std::make_unique<world::ChunkManager>(SEED, 2);
    ws.populate();
    // Службу поселений реестру отдаёт такт жителей (NpcSpawner::update) —
    // здесь тактов нет.
    settlement::Settlements& store = ws.npcSpawner->settlements();
    ws.registry.setService(&store);
    store.setTime(1.0 * (f64)world::DayCycle::DAY_LENGTH_SEC + 1.0);

    const world::TerrainGenerator& gen = ws.world->generator();
    i32 vx = 0, vz = 0;
    bool found = false;
    for (i32 r = 0; r <= 6 && !found; ++r)
        for (i32 a = -r; a <= r && !found; ++a)
            for (i32 b = -r; b <= r && !found; ++b)
                if (std::max(std::abs(a), std::abs(b)) == r && world::villageAt(a, b, SEED, &gen).exists) {
                    vx = a; vz = b; found = true;
                }
    check(found, "деревня в округе нашлась");
    if (!found) return;
    const i32 S = world::SUPER_CHUNK_BLOCKS;
    const glm::ivec2 hall{ vx * S + S / 2, vz * S + S / 2 };
    const glm::ivec2 far{ (vx + 6) * S + S / 2, (vz + 6) * S + S / 2 };
    const u8 calm = ws.spawner->wrathAt(hall);
    const u8 farBefore = ws.spawner->wrathAt(far);

    settlement::Settlement* s = store.at(gen, vx, vz, SEED);
    const settlement::Resident* victim = nullptr;
    if (s)
        for (const settlement::Resident& r : s->residents)
            if (r.alive) { victim = &r; break; }
    check(s && victim, "в деревне есть живой житель");
    if (!s || !victim) return;
    check(store.markDead(s->id, victim->key, 0x1234), "житель убит — беда насилия");
    const u8 angry = ws.spawner->wrathAt(hall);
    const u8 farAfter = ws.spawner->wrathAt(far);
    char m[200];
    std::snprintf(m, sizeof(m), "злость зала у деревни: до убийства %u, после %u; дальнего зала — %u и %u",
                  (unsigned)calm, (unsigned)angry, (unsigned)farBefore, (unsigned)farAfter);
    check(calm == 0 && angry > 0 && farAfter == farBefore, m);
}
