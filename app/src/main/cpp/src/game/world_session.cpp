/**
 * @file world_session.cpp
 * @brief Конвейер такта мира игры — один для игры и проверок.
 */
#include "world_session.h"
#include "../audio/audio_events.h"
#include "../books/book.h"
#include "../combat/hurt_marks.h"
#include "../combat/projectile.h"
#include "../combat/status_effects.h"
#include "../config/settings.h"
#include "../core/debug_metrics.h"
#include "../core/log.h"
#include "../debug/game_metrics.h"
#include "../ecs/interpolation.h"
#include "../items/item_def.h"
#include "../items/inventory.h"
#include "../items/throwable.h"
#include "../map/known_map.h"
#include "../mobs/mob_ai.h"
#include "../mobs/spawner.h"
#include "../npc/npc_ai.h"
#include "../npc/npc_spawner.h"
#include "../progression/progression.h"
#include "../quests/errands.h"
#include "../quests/quest.h"
#include "../quests/story.h"
#include "../settlement/settlement.h"
#include "../world/block_types.h"
#include "../world/features.h"
#include "../world/fire.h"
#include "../world/particles.h"
#include "../world/world_spec.h"
#include "../world/start_marker.h"
#include "../world/spawn.h"
#include "../settlement/situation.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <utility>
#include <vector>

namespace game {

WorldSession::WorldSession() { registry.setService<world::FireField>(&fire); }
WorldSession::~WorldSession() {
    // Кто кладёт службу, тот и снимает (ecs::Registry::setService): огонь,
    // знак начала пути, спавнеры и поселения — члены сеанса и уходят
    // раньше реестра.
    registry.setService<world::FireField>(nullptr);
    registry.setService<world::StartMarker>(nullptr);
    registry.setService<mobs::DangerOrigin>(nullptr);
    registry.setService<mobs::Spawner>(nullptr);
    registry.setService<settlement::Settlements>(nullptr);
}

u32 WorldSession::build(u64 seed, i32 viewDistance, usize memoryBudget) {
    worldSeed = seed;
    world = std::make_unique<world::ChunkManager>(seed, viewDistance);
    if (memoryBudget > 0) world->setMemoryBudget(memoryBudget);
    // Правки игрока — и записываются, и накладываются на каждый
    // строящийся чанк: ушедший из памяти и построенный заново чанк
    // обязан вернуться с ними, а не таким, каким его сделал мир.
    worldDelta.attach(*world);
    populate();

    // Где появиться — не «в точке (4,4)»: там с равным успехом море,
    // обрыв или чужая стена. Воксели спрашиваются по-настоящему: перебор
    // по рельефу не знает про деревья. Знак начала пути — после точки и
    // вокруг неё, правкой мира: чанков ещё нет, правки лягут на них при
    // постройке.
    world::SpawnVoxelProbe probe(world->generator(), seed);
    {
        world::StartPoint sp = world::startPointOf(world->generator(), seed, probe);
        playerSpawn = sp.spawn;
        startMarker = std::move(sp.marker);
    }
    for (const world::MarkerBlock& b : startMarker.blocks)
        worldDelta.recordBlock(b.x, b.y, b.z, b.block, b.was);
    registry.setService<world::StartMarker>(&startMarker);
    dangerOrigin.start = { playerSpawn.x, playerSpawn.z };
    registry.setService<mobs::DangerOrigin>(&dangerOrigin);

    // Поселения у точки появления — заготовка в рабочих потоках, пока
    // строится мир (SIM-001): первый вопрос жителей не строит их регион
    // на главном потоке.
    if (npcSpawner) {
        const sim::ParticipantView at{ ecs::Entity{}, playerSpawn };
        npcSpawner->prefetchAround(*world, sim::one(at), seed);
    }

    // Погода у мира своя и догоняется сразу.
    weather.init(seed);
    weather.snap(world->generator(), playerSpawn, dayCycle.worldSeconds());
    // Имя по умолчанию — чтобы мир было чем назвать в списке.
    world::defaultWorldName(worldName, sizeof(worldName), seed);
    return probe.chunksBuilt();
}

void WorldSession::enter(player::Player& who, u32 participant) {
    who.init(registry, playerSpawn, participant);
    // Записки путника — книга-гайд, она же справка (ROADMAP 3.3.5): в
    // сумке каждого нового участника.
    books::giveGuide(registry, who.entity());
}

void WorldSession::populate() {
    spawner = std::make_unique<mobs::Spawner>();
    // Спавнер помнит побеждённых боссов — сюжет спрашивает его, жив ли
    // ещё босс подземелья, куда он посылает (quests/story.cpp).
    registry.setService<mobs::Spawner>(spawner.get());
    // Злость босса — по беде деревень вокруг его зала: деревни строятся
    // по требованию, а не берутся из уже построенных.
    spawner->setBossWrath([this](glm::ivec2 hall) -> u8 {
        auto* all = registry.service<settlement::Settlements>();
        if (!all || !world) return 0;
        const i32 sx = (i32)std::floor((f32)hall.x / (f32)world::SUPER_CHUNK_BLOCKS);
        const i32 sz = (i32)std::floor((f32)hall.y / (f32)world::SUPER_CHUNK_BLOCKS);
        u8 worst = 0;
        for (i32 dz = -1; dz <= 1; ++dz)
            for (i32 dx = -1; dx <= 1; ++dx) {
                const settlement::Settlement* st = all->at(world->generator(), sx + dx, sz + dz, worldSeed);
                if (!st) continue;
                const settlement::Situation sit = settlement::situationOf(*st, &world->generator());
                if (sit.threat == settlement::Threat::Violence || sit.threat == settlement::Threat::Roads)
                    worst = std::max(worst, sit.threatLevel);
            }
        return worst;
    });
    trapSpawner = std::make_unique<hazards::TrapSpawner>();
    npcSpawner  = std::make_unique<npc::NpcSpawner>();
}

save::SaveStatus WorldSession::saveTo(save::SaveManager& mgr, const save::SaveSlot& slot,
                                      const player::Player& who) {
    if (!world || !npcSpawner) return save::SaveStatus::WriteError;
    return mgr.save(slot, *world, registry, who.entity(), worldDelta, worldSeed,
                    playtime.seconds(), dayCycle, *npcSpawner, treasures, worldName,
                    spawner.get());
}

save::SaveStatus WorldSession::applyLoaded(const save::SaveManager& mgr,
                                           const save::LoadedSave& loaded, player::Player& who) {
    if (!world || !npcSpawner) return save::SaveStatus::CorruptedData;
    // Наложенное сохранение — уже не свежий мир, даже без единого такта:
    // из главного меню (там тактов нет) тот же мир открывают второй раз,
    // и второе наложение легло бы поверх первого.
    fresh = false;

    u64 loadedSeed = worldSeed;
    u32 loadedPlaytime = 0;
    const save::SaveStatus st = mgr.apply(loaded, *world, registry, who.entity(), worldDelta,
                                          &loadedSeed, &loadedPlaytime, &dayCycle, *npcSpawner,
                                          treasures, spawner.get());
    if (st != save::SaveStatus::Ok) return st;

    worldSeed = loadedSeed;
    playtime.set(loadedPlaytime);
    // Имя мира живёт в метаданных слота: мир, открытый из списка, обязан
    // и называться так же, как в списке.
    if (loaded.meta.worldName[0] != '\0')
        std::snprintf(worldName, sizeof(worldName), "%s", loaded.meta.worldName);

    if (const auto* tf = registry.get<ecs::Transform>(who.entity()))
        who.controller.setPosition(tf->position);
    // Смерть прошлой жизни не переживает загрузку: павший в последнем
    // такте перед ней встаёт тем, что в сохранении, а записанный в паузе
    // смерти — вернувшимся, у точки возвращения (SAVE-006). До погоды: она
    // — по месту героя.
    who.clearDeathState(*world);
    // Время в загруженном мире другое, а погода считается от него: без
    // этого первые полминуты в мире стояла бы погода того момента, когда
    // сохранение открывали.
    weather.snap(world->generator(), who.controller.state().position, dayCycle.worldSeconds());

    // Загруженная репутация — не событие: объявлять смену тира за прошлую
    // жизнь незачем. Здоровье из сохранения — тоже: трясти камеру за урон
    // прошлой жизни незачем.
    who.resyncReputationBaseline();
    who.resyncImpactBaseline();
    return st;
}

void WorldSession::refreshParticipants(const std::vector<TickParticipant>& who) {
    participants_.clear();
    for (const TickParticipant& t : who) {
        if (t.body)
            participants_.push_back({ t.body->entity(), t.body->controller.state().position,
                                      t.body->lookDir() });
        // Место без тела: мир вокруг живёт, а сущности нет.
        else if (t.place)
            participants_.push_back({ ecs::Entity{}, t.at });
    }
}

void WorldSession::tick(u64 tick, f32 dt, std::vector<TickParticipant>& who, TickReport& out) {
    // Прожитый такт — мир уже не свежий (SAVE-001).
    fresh = false;
    // Ключи случайности этого такта (sim/keyed_random.h): зерно мира и
    // номер такта — из реестра, чей выбор — у каждой системы свой.
    registry.sim() = { worldSeed, tick };
    // Где всё было до такта: между этим и тем, что станет после,
    // рисование и смешивает (ecs/interpolation.h).
    ecs::rememberPositions(registry);

    out.participants.assign(who.size(), ParticipantReport{});
    out.cues.clear();
    // Звук и осколки систем такта — в отчёт, а не в звук (RC-01): на
    // время такта события ложатся сюда (world::cue).
    world::CueSink sink{ &out.cues };
    registry.setService<world::CueSink>(&sink);
    struct Unset {
        ecs::Registry& r;
        ~Unset() { r.setService<world::CueSink>(nullptr); }
    } unset{ registry };
    for (usize i = 0; i < who.size(); ++i)
        if (who[i].body) out.participants[i].who = who[i].body->entity();

    dbg::Collector& dm = dbg::metrics();
    f64 sysT0 = dbg::now();
    auto lap = [&](u32 id) {
        const f64 t = dbg::now();
        dm.addAt(id, (f32)((t - sysT0) * 1000.0), t);
        sysT0 = t;
    };

    playtime.tick(dt);
    dayCycle.tick(dt);
    // Сорванное и срезанное отрастает по часам мира (ROADMAP 3.4.14):
    // хранилище отпускает правки с вышедшим сроком, и построенные чанки
    // получают растение назад. Мост мира для сбора жителей — к хранилищу
    // до отрастания: он говорит, какие правки у колодцев держать после
    // срока (3.4.14, шаг 8), и после загрузки первый regrow иначе стёр
    // бы их.
    if (npcSpawner) npcSpawner->attachWorld(*world, &worldDelta);
    worldDelta.regrow(dayCycle.worldSeconds(), regrown_);
    for (const save::FloraRegrowth& r : regrown_)
        world->restoreFlora(r.wx, r.y, r.wz, (world::FloraKind)r.kind, r.variant);
    // Погода — вокруг хозяина мира.
    if (rainOverride < 0.f && !who.empty() && who[0].body)
        weather.update(world->generator(), who[0].body->controller.state().position,
                       dayCycle.worldSeconds(), dayCycle.sunElevation(), dt);

    // Ассортимент торговцев сам собой больше не пополняется: прилавок —
    // вид на склад поселения, а склад пополняют работа жителей и
    // торговля (trade.h, settlement::advance).
    out.dayChanged = dayCycle.dayJustChanged();
    if (out.dayChanged) LOGI("Новый игровой день: %u", dayCycle.day());

    // Spatial hash стареет по тактам (лениво).
    spatialHash.tick();
    lap(dbg::SimWorldMs);

    // ---- Участники (DECISIONS Р3) ----
    //
    // Тело каждого живёт каждый такт — с командой или с пустой
    // (ARCH-001): открытый экран — не остановка физики и смерти.
    for (usize i = 0; i < who.size(); ++i)
        if (who[i].body) stepBody(*who[i].body, who[i].command, dt, out.participants[i], out.cues);

    // Действия из экранов — тем же тактом, в том числе пока экран
    // открыт: он для того и открыт.
    for (usize i = 0; i < who.size(); ++i) {
        if (!who[i].body) continue;
        for (const player::ScreenAction& a : who[i].actions)
            out.participants[i].outcomes.push_back(
                player::perform({ registry, *world }, *who[i].body, a));
        who[i].actions.clear();
    }
    lap(dbg::SimPlayerMs);

    tickAround(dt, who, out);
}

namespace {

bool finiteAt(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

/// Тело вне мира — на поверхность по генератору. NaN проходил мимо
/// проверок высоты (сравнения с NaN ложны), а (i32)floor(NaN) —
/// неопределённое поведение: игрок навсегда «исчезал», и то же NaN
/// уходило в сохранение. У NaN место — последнее конечное (или начало
/// мира). Сущность — вместе с контроллером: её место читает запись
/// (покрытие 2 ноября 2026, TEST-004).
void rescueToSurface(world::ChunkManager& w, player::Player& p, glm::vec3 pos) {
    const bool finite = finiteAt(pos);
    if (!finite) pos = p.haveFinitePos ? p.lastFinitePos : glm::vec3(0.f);
    // Где тело встанет (standHeight): земля после рек — на береговом
    // валу высота до рек внутри насыпи, — а над рекой и морем — над
    // водой, не на дне.
    const i32 surf = w.generator().standHeight((i32)std::floor(pos.x), (i32)std::floor(pos.z));
    const glm::vec3 rescued{ pos.x, (f32)surf + 1.5f, pos.z };
    LOGW("Игрок вне мира (%s) — возвращён на поверхность y=%.1f",
         finite ? "за высотой мира" : "место не число", (double)rescued.y);
    p.placeAt(rescued);
}

} // namespace

void WorldSession::stepBody(player::Player& p, const player::PlayerCommand& c, f32 dt,
                            ParticipantReport& rep, std::vector<Cue>& cues) {
    spatialHash.ensureFresh(registry);

    // NaN в месте ещё до физики (из записи или прошлого такта): по нему
    // не узнать, построен ли чанк, — (i32)floor(NaN) — неопределённое
    // поведение, и тело ждало бы землю без конца. Сначала — на место.
    if (!finiteAt(p.controller.state().position))
        rescueToSurface(*world, p, p.controller.state().position);

    // Пока чанк под участником не сгенерирован, мир о нём ничего не
    // знает: всё вокруг считается камнем, и столкновения вытолкнут его
    // вверх. Ждём — это доли секунды на старте.
    // И чанки вокруг: коробка у границы задевает соседний, и
    // непостроенный — «камень до потолка» — выталкивал бы вверх.
    const glm::vec3 prePos = p.controller.state().position;
    const bool groundKnown = world->isReadyAround(prePos.x, prePos.z,
                                                  world::ChunkManager::BODY_READY_MARGIN);
    if (!groundKnown) {
        if (!p.waitingForGround) {
            p.waitingForGround = true;
            LOGI("Жду генерацию чанка под игроком (%.1f %.1f)",
                 (double)prePos.x, (double)prePos.z);
        }
    } else {
        if (p.waitingForGround) {
            p.waitingForGround = false;
            LOGI("Чанк под игроком готов, физика включена");
        }

        p.updateWithHash(*world, &spatialHash, player::toInput(c), dt, c.yaw, c.pitch);
        rep.bodyUpdated = true;

        // Спасение из-под мира. Провалиться теперь неоткуда — ниже
        // нулевой отметки мир отвечает камнем, — но сохранения, сделанные
        // до этой починки, хранят игрока далеко внизу, да и любая будущая
        // щель в столкновениях не должна означать падение без возврата.
        const glm::vec3 pos = p.controller.state().position;
        if (!finiteAt(pos) || pos.y < 0.f || pos.y > (f32)world::CHUNK_SIZE_Y + 16.f) {
            rescueToSurface(*world, p, pos);
        } else {
            p.lastFinitePos = pos;
            p.haveFinitePos = true;
        }
    }

    if (c.presses(player::PRESS_USE_ITEM)) {
        if (auto* inv = p.inventory()) {
            const u32 slot = items::INV_HOTBAR_OFFSET + inv->activeHotbar;
            p.useItem(*world, slot);
        }
    }

    if (c.presses(player::PRESS_PLACE)) {
        const u16 blockId = p.selectedBlock();
        if (blockId != 0 && p.tryPlaceBlock(*world, blockId)) {
            rep.placed = blockId;
            const glm::vec3 d = p.aimDir();
            const glm::vec3 target = p.controller.state().position +
                                     glm::vec3(0.f, 1.3f, 0.f) + d * 2.f;
            Cue cue{ Cue::Kind::BlockPlace, blockId, false };
            cue.at = target;
            cues.push_back(cue);
        }
    }

    // ---- Добыча ----
    //
    // Кнопку держат, а не жмут: блок бьют, пока она зажата, и сколько
    // бить — решают блок и инструмент (Player::mine). Нажатие этого
    // такта тоже в счёт: касание и первый опрос удержания приходятся на
    // разные такты.
    const bool pressed = c.presses(player::PRESS_BREAK);
    const bool held = c.holds(player::HOLD_BREAK) || pressed;
    rep.mine = p.mine(*world, pressed, held, dt);
    const player::MineEvents& me = rep.mine;
    const glm::vec3 at = glm::vec3(me.block) + glm::vec3(0.5f);
    if (me.broke) {
        // Звук разлома и щепки цвета самого блока — представлению.
        cues.push_back({ Cue::Kind::BlockBreak, me.blockType, true, me.block, glm::ivec3(0), at });
        // Разобрана постройка деревни на глазах у жителей — ответ, как
        // на удар (NPC-008; решение автора 1 ноября 2026). Только блок,
        // поставленный миром: после разбора правка в клетке осталась —
        // значит, там стояло сгенерированное; свой поставленный блок
        // возвращает клетку к генерации, и правки нет.
        u16 now = 0;
        if (!me.branch && !me.cut && worldDelta.blockModAt(me.block.x, me.block.y, me.block.z, now))
            npc::answerVandalism(*world, registry, p.entity(), me.block, me.blockType);
    } else if (me.hit) {
        cues.push_back({ Cue::Kind::BlockHit, me.blockType, true, me.block, me.face, at });
    } else if (me.refused) {
        // Удар пришёлся, но взять нечем: стук без крошки, а слово — у
        // интерфейса.
        cues.push_back({ Cue::Kind::BlockHit, me.blockType, false, me.block, me.face, at });
    }
    // Сорвано рукой (Player::tryInteract): шорох листвы с надломом
    // стебля (ROADMAP 3.3.8) и горсть листочков там, где росло (3.4.14).
    if (const player::Player::Gathered g = p.takeGathered(); g.any)
        cues.push_back({ Cue::Kind::Gather, world::LEAVES, true, glm::ivec3(glm::floor(g.at)),
                         glm::ivec3(0), g.at });
}

void WorldSession::tickAround(f32 dt, std::vector<TickParticipant>& who, TickReport& out) {
    dbg::Collector& dm = dbg::metrics();
    auto lap = [&, t0 = dbg::now()](u32 id) mutable {
        const f64 t = dbg::now();
        dm.addAt(id, (f32)((t - t0) * 1000.0), t);
        t0 = t;
    };
    auto reportOf = [&](ecs::Entity e) -> ParticipantReport* {
        for (ParticipantReport& r : out.participants)
            if (r.who == e) return &r;
        return nullptr;
    };

    // ---- Мир вокруг участников (DECISIONS Р3) ----
    //
    // Системы мира не знают, кто из участников сидит за этим
    // устройством: твари, жители, ловушки, станки и алтари живут вокруг
    // каждого из списка, подбирает ближайший.
    refreshParticipants(who);

    // «Шире живой мир» (тяжёлая нагрузка) — настройка этого устройства:
    // до кооператива хост и игрок — одно.
    const bool wide = config::settingsConst().wideWorld();
    if (spawner) {
        spawner->setWide(wide);
        spawner->update(*world, registry, participants_, dayCycle, worldSeed, dt);
        mobs::updateMobs(*world, registry, participants_, dt);
        // Хозяин подземелья пал (ROADMAP 3.2.10, след в мире): весть — в
        // деревни ячейки зала и восьми соседних; жители о ней помнят и
        // говорят.
        for (const mobs::SlainBoss& sb : spawner->takeSlainHalls()) {
            if (!npcSpawner) continue;
            const i32 sx = (i32)std::floor((f32)sb.hall.x / (f32)world::SUPER_CHUNK_BLOCKS);
            const i32 sz = (i32)std::floor((f32)sb.hall.y / (f32)world::SUPER_CHUNK_BLOCKS);
            for (i32 dz = -1; dz <= 1; ++dz)
                for (i32 dx = -1; dx <= 1; ++dx)
                    npcSpawner->settlements().bossSlain(settlement::settlementId(sx + dx, sz + dz),
                                                        sb.by, sb.siteKey);
        }
    }
    lap(dbg::SimMobsMs);
    if (npcSpawner) {
        // Поселения рядом с участниками живут по часам мира: за прошедшие
        // сутки едят, работают и голодают (settlement::advance).
        npcSpawner->settlements().setTime(dayCycle.worldSeconds());
        npcSpawner->setWide(wide);
        npcSpawner->update(*world, registry, participants_, worldSeed, dt);
        npc::updateNpcs(*world, registry, participants_, dayCycle, dt);
    }
    lap(dbg::SimNpcsMs);
    // Ловушки: сперва заводим и перезаряжаем, потом смотрим, не наступил
    // ли кто. В обратном порядке только что заведённая ловушка
    // срабатывала бы в тот же кадр, ещё до того, как игрок её увидит.
    if (trapSpawner) {
        trapSpawner->update(*world, registry, participants_, worldSeed, dt);
        for (const sim::ParticipantView& p : participants_) {
            const f32 hurt = hazards::tickTraps(registry, p.entity, p.position, dt);
            if (hurt > 0.f)
                if (ParticipantReport* r = reportOf(p.entity)) r->trapHurt += hurt;
        }

        // Тайник: докопавшемуся высыпается всё разом. Весть — тому, кто
        // дошёл.
        // Клады открывают тела: место без тела (ролик: место кадра) рук
        // не имеет — ни клада не откроет, ни раскладок вокруг себя не
        // потребует.
        treasureFinds_.clear();
        bodies_.clear();
        for (const sim::ParticipantView& p : participants_)
            if (p.entity.valid()) bodies_.push_back(p);
        if (treasures.update(*world, registry, bodies_, worldSeed, &treasureFinds_) > 0)
            for (const hazards::TreasureFind& f : treasureFinds_)
                if (ParticipantReport* r = reportOf(f.by)) r->treasure = true;
    }
    lap(dbg::SimHazardsMs);

    // Лежащее падает, истлевает и подбирается и тогда, когда у участника
    // открыт экран: мир не стоит ради одного участника. Подобранное —
    // тому, кто подобрал.
    pickedUp_.clear();
    blockedPickups_.clear();
    items::updatePickups(*world, registry, participants_, dt, &pickedUp_, &blockedPickups_);
    for (const items::PickedUp& pk : pickedUp_)
        if (ParticipantReport* r = reportOf(pk.by)) r->pickups.push_back(pk);
    for (const items::PickedUp& pk : blockedPickups_)
        if (ParticipantReport* r = reportOf(pk.by); r && r->bagFullItem == 0) r->bagFullItem = pk.itemId;
    items::updateGustSeals(registry, dt);
    lap(dbg::SimItemsMs);

    combat::updateProjectiles(*world, registry, dt);
    combat::updateHitFx(registry, dt);
    combat::tickStatuses(registry, dt);
    // Лава жжёт тех, кто в ней, — до огня: обожжённый в этот такт уже
    // горит, и пламя на нём видно сразу.
    hazards::burnInLava(*world, registry, dt);
    // Паутина — сторожевая нить: задевший её участник рвёт её, а
    // сорванная рукой — тот же шум; твари рядом идут на звук.
    webTears_.clear();
    hazards::tearWebs(*world, participants_, webTears_);
    for (const hazards::WebTear& t : webTears_)
        out.cues.push_back({ Cue::Kind::BlockBreak, world::PROP_COBWEB, true,
                             glm::ivec3(glm::floor(t.at)), glm::ivec3(0), t.at });
    for (TickParticipant& t : who)
        if (t.body && t.body->webTorn) {
            webTears_.push_back({ t.body->webTornAt, t.body->entity() });
            t.body->webTorn = false;
        }
    for (const hazards::WebTear& t : webTears_)
        mobs::raiseAlarm(registry, t.by, t.at, hazards::webRules().alarm);
    // Огонь — после статусов: погасший в этот кадр не должен пылать ещё
    // кадр. Дождь гасит открытое пламя, снег — нет.
    fire.update(*world, registry,
                rainOverride >= 0.f ? rainOverride : weather.precip() * (1.f - weather.snowMix()), dt);
    lap(dbg::SimCombatMs);
    progression::tickProgression(registry, dt);

    // Своё у каждого участника: отметки «откуда ударили» и цели «принеси
    // N таких-то». Срока у заданий нет (решение автора 18 октября 2026).
    for (const sim::ParticipantView& p : participants_) {
        // Место без тела (ролик): своего у него нет.
        if (!p.entity.valid()) continue;
        // Отметки гаснут сами: у них своё время жизни, не привязанное ни
        // к бою, ни к здоровью.
        if (auto* hm = registry.get<combat::HurtMarks>(p.entity))
            combat::tickHurtMarks(*hm, dt);
        // Цели «принеси N таких-то» считаются по сумке, а не по событиям
        // подбора: потратил принесённое — цель снова не выполнена.
        quests::syncCarriedProgress(registry, (u32)p.entity);
        // Дела к жителям: получатель жив, стая «защити» и её время.
        ParticipantReport* rep = reportOf(p.entity);
        quests::tickErrands(registry, *world, p, participants_, dt,
                            rep ? &rep->questsLost : nullptr);
    }

    locCheckTimer_ += dt;
    if (locCheckTimer_ >= 0.5f) {
        locCheckTimer_ = 0.f;
        for (const sim::ParticipantView& p : participants_) {
            if (!p.entity.valid()) continue;   // место без тела: ни заданий, ни карты
            const glm::ivec3 ip{ (i32)p.position.x, (i32)p.position.y, (i32)p.position.z };
            quests::notifyLocationReached(registry, (u32)p.entity, ip);
            // У задания есть исход: погиб раздатчик — поручение уходит,
            // хозяин зала пал — глава засчитана (INTEG-001, QUEST-001).
            ParticipantReport* r = reportOf(p.entity);
            quests::resolveGiverFate(registry, p.entity, r ? &r->questsLost : nullptr);
            // Карта участника: земля вокруг, места рядом и места заданий
            // (ROADMAP 3.3.9) — на той же доле такта.
            map::explore(registry, p.entity, *world, p.position);
        }

        // Первая цель — каждому участнику с телом (Р3), и тому, кто вошёл
        // в мир позже. Выдаётся здесь, а не при рождении: цель ищется В
        // МИРЕ, а мир вокруг участника к первому кадру ещё не готов.
        // Проверяется на той же полусекундной доле, что и «дошёл ли» —
        // чаще незачем. Выданная участнику раньше — в этом процессе или до
        // перезапуска — второй раз не выдаётся: признак у самого участника
        // и едет в сохранении (StoryProgress::firstSteps, INTEG-008), его
        // ставит выдача. firstStepsDone_ — выключатель сеанса: у ролика
        // первой цели нет.
        if (!firstStepsDone_)
            for (const TickParticipant& t : who) {
                if (!t.body || quests::firstStepsGiven(registry, t.body->entity())) continue;
                const glm::vec3 p = t.body->controller.state().position;
                const glm::ivec3 ip{ (i32)p.x, (i32)p.y, (i32)p.z };
                quests::offerFirstSteps(registry, *world, t.body->entity(), ip);
            }
    }

    lap(dbg::SimProgressMs);
}

void playCues(const TickReport& report, u64 listener) {
    for (const Cue& c : report.cues)
        if (world::heardBy(c, listener)) world::playCue(c);
}

} // namespace game
