/**
 * @file scenarios.cpp
 * @brief Полигон: автоматический режим — сценарии и их проверки.
 */
#include "scenarios.h"
#include "palette.h"
#include "savegame.h"
#include "audio/audio_engine.h"
#include "core/log.h"
#include "vk/vk_context.h"
#include "world/block.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace polygon {

namespace {

AutoResult* gResult = nullptr;
const char* gGroup = "";

void group(const char* name) {
    gGroup = name;
    std::printf("\n  %s\n", name);
}

void check(bool cond, const char* what) {
    ++gResult->checks;
    if (cond) {
        std::printf("    ok   %s\n", what);
    } else {
        ++gResult->failed;
        std::printf("    FAIL %s  [%s]\n", what, gGroup);
    }
}

void skip(const char* what) {
    ++gResult->skipped;
    std::printf("    --   %s (нет поверхности)\n", what);
}

/// Тела стоят: такты без команд.
void settle(Sim& sim, u32 ticks) {
    for (u32 i = 0; i < ticks; ++i) sim.tick();
}

/// Идти участником `who` по направлению `dir` столько тактов.
void walk(Sim& sim, u32 who, glm::vec2 dir, u32 ticks, bool jump = false) {
    for (u32 i = 0; i < ticks; ++i) {
        BodyCommand c;
        c.move = dir;
        c.yaw = std::atan2(dir.x, dir.y);
        c.jump = jump;
        sim.push(who, c);
        sim.tick();
    }
}

bool near(f32 a, f32 b, f32 eps) { return std::fabs(a - b) <= eps; }

bool sameBits(const glm::vec3& a, const glm::vec3& b) {
    return std::memcmp(&a, &b, sizeof(a)) == 0;
}

// ============================================================
// Палитра и миры
// ============================================================

void paletteAndWorlds(PolygonApp& app) {
    group("полигон: своя палитра и тестовые миры");
    const Palette& p = palette();
    const world::BlockRegistry& reg = world::blocks();
    check(p.tileLight && p.water && p.lamp && p.bedrock && reg.count() > p.bedrock,
          "палитра полигона в реестре блоков движка");
    check(reg.get(p.water).isLiquid() && world::isSeeThrough(reg.get(p.water)) &&
          !reg.get(p.water).isSolid,
          "вода — жидкость, сквозь неё видно, и она не твёрдая");
    check(reg.get(p.lamp).emitsLight && reg.get(p.lamp).lightLevel == 14,
          "светильник светит");
    check(reg.get(p.glass).isTransparent && reg.get(p.glass).isSolid,
          "стекло прозрачное, но твёрдое");

    Sim& sim = app.sim();
    const i32 F = FLOOR_Y;
    for (WorldKind k : { WorldKind::Plaza, WorldKind::Course, WorldKind::Hills }) {
        app.restartWorld(k, 7);
        const bool ground = sim.waitForGround(30.f);
        char msg[192];
        std::snprintf(msg, sizeof(msg), "%s: чанки под обоими участниками построены", worldName(k));
        check(ground, msg);
        auto& w = sim.world();
        const auto& src = w.source();
        bool heights = true;
        world::VoxelReader rd(w);
        for (i32 x = -12; x <= 12; x += 3)
            for (i32 z = -12; z <= 12; z += 3)
                if (k != WorldKind::Course && rd.surfaceAt(x, z) != src.surfaceHeight(x, z))
                    heights = false;
        rd.release();
        std::snprintf(msg, sizeof(msg), "%s: высота поверхности чанка — та же, что у источника", worldName(k));
        check(heights, msg);
    }

    app.restartWorld(WorldKind::Course, 7);
    sim.waitForGround(30.f);
    auto& w = sim.world();
    check(w.getVoxel(8, F, 1) == p.rock && w.getVoxel(13, F + 5, 1) == p.rock &&
          w.getVoxel(-10, F - 1, 0) == world::AIR && w.getVoxel(-9, F - 2, 11) == p.water &&
          w.getVoxel(-3, F + 1, 12) == p.glass && w.getVoxel(0, F, -8) == p.rock,
          "course: лестница, яма, бассейн, стекло и стена на местах");
    check(w.getVoxel(RED_MARK_X, F - 1, 0) == p.markRed &&
          w.getVoxel(BLUE_MARK_X, F - 1, 0) == p.markBlue,
          "метки старта участников — свои цвета палитры");

    // Низина ниже уровня воды: участник идёт туда, чанк строится, и
    // над дном стоит вода источника.
    app.restartWorld(WorldKind::Hills, 7);
    bool sea = false;
    for (i32 x = -256; x <= 256 && !sea; x += 8)
        for (i32 z = -256; z <= 256 && !sea; z += 8) {
            if (sim.world().source().surfaceHeight(x, z) >= HILLS_SEA - 1) continue;
            sim.place(1, { (f32)x + 0.5f, (f32)HILLS_SEA + 2.f, (f32)z + 0.5f }, 0.f);
            sim.tick();
            sea = sim.waitForGround(30.f) &&
                  sim.world().getVoxel(x, HILLS_SEA, z) == p.water;
        }
    check(sea, "hills: есть низины под водой — вода рисуется и в холмах");
}

// ============================================================
// Два участника и команды
// ============================================================

void participants(PolygonApp& app) {
    group("полигон: два участника, тела без RPG, команды на такт");
    Sim& sim = app.sim();
    const i32 F = FLOOR_Y;
    app.restartWorld(WorldKind::Course, 7);
    check(sim.waitForGround(30.f), "мир под участниками построен");
    settle(sim, 30);

    const auto& b = sim.bodies();
    auto hasRole = [](const entity::Rig& r, entity::PartRole role) {
        for (u8 i = 0; i < r.count; ++i)
            if (r.parts[i].role == role) return true;
        return false;
    };
    check(b.size() == 2 && hasRole(b[0].rig, entity::PartRole::UpperArmR) &&
          !hasRole(b[0].rig, entity::PartRole::UpperLegBL) &&
          hasRole(b[1].rig, entity::PartRole::UpperLegBL) &&
          !hasRole(b[1].rig, entity::PartRole::UpperArmR),
          "два тела — два разных скелета движка: двуногий и четвероногий");
    check(sim.registry().stableId(b[0].entity) != sim.registry().stableId(b[1].entity) &&
          sim.participants().size() == 2,
          "участники — сущности с устойчивыми номерами");
    check(b[0].ctl.state().onGround && near(sim.position(0).y, (f32)F, 0.05f) &&
          b[1].ctl.state().onGround && near(sim.position(1).y, (f32)F, 0.05f),
          "оба стоят на полу площадки");

    // ---- Команда двигает только того, кому она ----
    const glm::vec3 a0 = sim.position(0), b0 = sim.position(1);
    walk(sim, 0, { 1.f, 0.f }, 60);
    const glm::vec3 a1 = sim.position(0), b1 = sim.position(1);
    check(a1.x - a0.x > 3.f, "команда «идти» двигает участника по такту");
    check(sameBits(b0, b1), "и не двигает другого");
    check(b[0].anim.speedNorm > 0.2f && b[0].gait.phase != 0.f,
          "походка скелета идёт по пройденному пути");

    // ---- Прыжок ----
    f32 top = sim.position(1).y;
    {
        BodyCommand c;
        c.jump = true;
        sim.push(1, c);
        for (u32 i = 0; i < 50; ++i) {
            sim.tick();
            top = std::max(top, sim.position(1).y);
        }
    }
    check(top > (f32)F + 0.8f && near(sim.position(1).y, (f32)F, 0.05f) &&
          b[1].ctl.state().onGround,
          "прыжок: вверх больше чем на 0.8 блока и обратно на пол");

    // ---- Препятствия: стена держит, по ступеням наверх, в яму вниз ----
    sim.place(0, { 0.f, (f32)F, -4.f }, 3.14159f);
    walk(sim, 0, { 0.f, -1.f }, 120);
    check(sim.position(0).z > -7.1f && sim.position(0).z < -6.f,
          "каменная стена останавливает тело");

    sim.place(0, { 6.f, (f32)F, 1.5f }, 1.5708f);
    walk(sim, 0, { 1.f, 0.f }, 200, true);
    check(sim.position(0).y > (f32)F + 5.5f, "по ступеням прыжками — на площадку наверху");

    sim.place(1, { -10.f, (f32)F + 0.2f, 0.f }, 0.f);
    settle(sim, 90);
    check(near(sim.position(1).y, (f32)(F - 4), 0.05f) && b[1].ctl.state().onGround,
          "в яму падают до дна");

    sim.place(1, { -9.f, (f32)F + 0.5f, 11.5f }, 0.f);
    settle(sim, 90);
    check(b[1].ctl.state().inWater, "в бассейне тело в воде");

    // ---- Одно и то же дважды — одно и то же ----
    auto run = [&]() {
        app.restartWorld(WorldKind::Course, 7);
        sim.waitForGround(30.f);
        settle(sim, 10);
        walk(sim, 0, { 0.6f, 0.8f }, 70, true);
        walk(sim, 1, { -1.f, 0.2f }, 45);
        return std::make_pair(sim.position(0), sim.position(1));
    };
    const auto r1 = run();
    const auto r2 = run();
    check(sameBits(r1.first, r2.first) && sameBits(r1.second, r2.second),
          "одни и те же команды дают те же положения до бита");

    // ---- Мир живёт вокруг обоих ----
    app.restartWorld(WorldKind::Plaza, 7);
    sim.waitForGround(30.f);
    sim.place(1, { 200.f, (f32)F, 200.f }, 0.f);
    sim.tick();
    check(sim.waitForGround(30.f), "мир подгрузился и вокруг далёкого участника");
    check(sim.world().findChunk(0, 0) && sim.world().findChunk(6, 6),
          "чанки есть и там, и там: мир не вокруг одного игрока");
    sim.place(1, { 0.f, (f32)F, 2.f }, 0.f);
    sim.tick();
    sim.stream(2.1f);
    check(!sim.world().findChunk(6, 6) && sim.world().findChunk(0, 0),
          "ушёл участник — чанки там выгружены");
}

// ============================================================
// Правки мира и сохранение
// ============================================================

void editsAndSave(PolygonApp& app) {
    group("полигон: правки мира и сохранение");
    Sim& sim = app.sim();
    const Palette& p = palette();
    const i32 F = FLOOR_Y;
    app.restartWorld(WorldKind::Course, 11);
    sim.waitForGround(30.f);
    settle(sim, 20);
    auto& w = sim.world();

    auto edit = [&](u32 who, BodyCommand::Edit e, glm::ivec3 cell, u16 block) {
        BodyCommand c;
        c.edit = e;
        c.cell = cell;
        c.block = block;
        sim.push(who, c);
        sim.tick();
    };
    edit(0, BodyCommand::Edit::Place, { -3, F, 3 }, p.markRed);
    edit(1, BodyCommand::Edit::Break, { 0, F - 1, 5 }, 0);
    check(w.getVoxel(-3, F, 3) == p.markRed && w.getVoxel(0, F - 1, 5) == world::AIR,
          "команды ставят и убирают блок");
    check(sim.deltas().totalMods() == 2 && sim.edits() == 2,
          "правки легли в хранилище отклонений движка");
    edit(0, BodyCommand::Edit::Break, { 0, 0, 0 }, 0);
    check(w.getVoxel(0, 0, 0) == p.bedrock, "неразрушимое не ломается");
    const glm::vec3 feet = sim.position(1);
    edit(0, BodyCommand::Edit::Place,
         { (i32)std::floor(feet.x), (i32)std::floor(feet.y), (i32)std::floor(feet.z) }, p.rock);
    check(sim.edits() == 2, "в тело блок не ставится");

    walk(sim, 1, { 0.f, 1.f }, 30);
    const glm::vec3 at0 = sim.position(0), at1 = sim.position(1);
    const save::SaveStatus st = saveSim(sim, app.savePath());
    check(st == save::SaveStatus::Ok, "сохранение записано файлом движка");

    app.restartWorld(WorldKind::Hills, 99);
    const save::SaveStatus ld = loadSim(sim, app.savePath(), app.options().viewDistance);
    check(ld == save::SaveStatus::Ok && sim.kind() == WorldKind::Course && sim.seed() == 11,
          "загрузка вернула мир и зерно");
    check(sameBits(sim.position(0), at0) && sameBits(sim.position(1), at1),
          "и участников ровно туда, где они стояли");
    check(sim.waitForGround(30.f) && sim.world().getVoxel(-3, F, 3) == p.markRed &&
          sim.world().getVoxel(0, F - 1, 5) == world::AIR,
          "правки мира на месте в заново построенных чанках");

    // Ушли далеко — чанк выгружен; вернулись — правка снова в нём.
    sim.place(0, { 400.f, (f32)F, 400.f }, 0.f);
    sim.place(1, { 404.f, (f32)F, 400.f }, 0.f);
    sim.tick();
    sim.stream(2.1f);
    const bool gone = !sim.world().findChunk(-1, 0);
    sim.place(0, at0, 0.f);
    sim.place(1, at1, 0.f);
    sim.tick();
    check(gone && sim.waitForGround(30.f) && sim.world().getVoxel(-3, F, 3) == p.markRed,
          "правка переживает выгрузку чанка");

    std::vector<u8> junk = { 1, 2, 3 };
    std::FILE* f = std::fopen((app.savePath() + ".bad").c_str(), "wb");
    if (f) { std::fwrite(junk.data(), 1, junk.size(), f); std::fclose(f); }
    check(loadSim(sim, app.savePath() + ".bad", app.options().viewDistance) != save::SaveStatus::Ok,
          "испорченный файл не читается");
}

// ============================================================
// Звук
// ============================================================

f32 peak(const std::vector<f32>& v) {
    f32 m = 0.f;
    for (f32 s : v) m = std::max(m, std::fabs(s));
    return m;
}

void sound(PolygonApp& app) {
    group("полигон: звук — свой банк, микшер движка");
    const bool up = app.startSound(true);
    check(up, "микшер встал на выводе полигона");
    if (!up) return;
    auto& eng = audio::engine();
    std::vector<f32> buf;
    app.capture().pull(480, buf);
    check(peak(buf) == 0.f, "без звуков — тишина");

    const audio::VoiceHandle click = eng.play(SOUND_CLICK);
    app.capture().pull(960, buf);
    check(click.valid() && peak(buf) > 0.05f, "щелчок слышен");
    app.capture().pull(4800, buf);
    app.capture().pull(480, buf);
    check(peak(buf) == 0.f && eng.activeVoiceCount() == 0,
          "короткий звук кончился и отпустил голос");

    const audio::VoiceHandle hum = eng.play(SOUND_HUM, 1.f, true);
    app.capture().pull(48000, buf);
    app.capture().pull(960, buf);
    check(hum.valid() && peak(buf) > 0.05f, "петля звучит дольше своей длины");
    eng.stop(hum);
    app.capture().pull(960, buf);
    app.capture().pull(480, buf);
    check(peak(buf) == 0.f && eng.activeVoiceCount() == 0, "остановленная петля замолкает");
}

// ============================================================
// Галерея виджетов
// ============================================================

bool hasRun(const std::vector<ui::UiContext::TextRun>& runs, const char* s) {
    for (const auto& r : runs)
        if (r.s.find(s) != std::string::npos) return true;
    return false;
}

void gallery(PolygonApp& app) {
    group("полигон: галерея виджетов со своей темой");
    Gallery& g = app.gallery();
    GalleryModel& m = app.model();
    std::vector<ui::UiContext::TextRun> runs;
    g.context().setTextRunSink(&runs);
    g.build(m);
    // Вершины копит рисовальщик, а он встаёт только с Vulkan; без
    // поверхности кадр виден по тексту и нажимаемым областям.
    if (app.drawing()) check(!g.renderer().pendingVertices().empty(), "кадр интерфейса построен");
    else               skip("кадр интерфейса построен");
    check(hasRun(runs, "WIDGETS") && hasRun(runs, "TAP  0") && hasRun(runs, "OFF"),
          "заголовок, кнопка и переключатель на экране");
    usize rowsSeen = 0;
    for (const auto& r : runs)
        if (r.s.rfind("row ", 0) == 0) ++rowsSeen;
    check(rowsSeen > 0 && rowsSeen < m.rows.size(), "список обрезан по своей области");
    check(g.theme().accent != 0 && g.context().interactiveCount() == 2,
          "две нажимаемые области: кнопка и переключатель");

    const u32 taps = m.taps;
    const ui::Rect br = g.buttonRect();
    g.touch(0, br.x + br.w * 0.5f, br.y + br.h * 0.5f, 0);
    g.touch(0, br.x + br.w * 0.5f, br.y + br.h * 0.5f, 1);
    const ui::Rect tr = g.toggleRect();
    g.touch(1, tr.x + tr.w * 0.5f, tr.y + tr.h * 0.5f, 0);
    g.touch(1, tr.x + tr.w * 0.5f, tr.y + tr.h * 0.5f, 1);
    // Нажали и увели палец за кнопку — не нажатие.
    g.touch(2, br.x + br.w * 0.5f, br.y + br.h * 0.5f, 0);
    g.touch(2, br.x + br.w * 0.5f, br.y + br.h * 0.5f, 2);
    g.touch(2, br.x - 50.f, br.y - 50.f, 2);
    g.touch(2, br.x - 50.f, br.y - 50.f, 1);
    runs.clear();
    g.build(m);
    char want[16];
    std::snprintf(want, sizeof(want), "TAP  %u", taps + 1);
    check(m.taps == taps + 1 && m.toggle && hasRun(runs, want) && hasRun(runs, "ON"),
          "нажатие дошло тем же путём, что с экрана; уведённый палец — не нажатие");
    g.context().setTextRunSink(nullptr);
}

} // namespace

void AutoScript::logic(PolygonApp& app) {
    gResult = &result_;
    std::printf("полигон: автоматический режим (%s)\n",
                app.drawing() ? "кадры на поверхности без экрана" : "без поверхности");
    paletteAndWorlds(app);
    participants(app);
    editsAndSave(app);
    sound(app);
    gallery(app);
}

// ============================================================
// Кадр движка: миры и уровни графики
// ============================================================

namespace {

struct GpuStep {
    const char*          name;
    WorldKind            world;
    config::QualityLevel quality;
    u32                  frames;
};

constexpr GpuStep GPU_STEPS[] = {
    { "plaza, среднее качество", WorldKind::Plaza,  config::QualityLevel::Medium, 40 },
    { "course, низкое качество", WorldKind::Course, config::QualityLevel::Low,    40 },
    { "course, высокое качество", WorldKind::Course, config::QualityLevel::High,  40 },
    { "hills, среднее качество", WorldKind::Hills,  config::QualityLevel::Medium, 60 },
};
constexpr u32 GPU_STEP_COUNT = sizeof(GPU_STEPS) / sizeof(GPU_STEPS[0]);

} // namespace

void AutoScript::before(PolygonApp& app, u32) {
    if (!logicDone_) {
        logic(app);
        logicDone_ = true;
        group("полигон: кадр движка — миры и уровни графики");
    }
    if (step_ >= GPU_STEP_COUNT) return;
    const GpuStep& s = GPU_STEPS[step_];
    if (!app.drawing()) return;
    if (!stepStarted_) {
        app.setQuality(s.quality);
        app.restartWorld(s.world, 7);
        app.sim().waitForGround(30.f);
        const f32 F = (f32)FLOOR_Y;
        if (s.world == WorldKind::Hills)
            app.overviewCamera({ 0.f, 62.f, 40.f }, 3.14159f, -0.45f);
        else
            app.overviewCamera({ 0.f, F + 9.f, 16.f }, 3.14159f, -0.45f);
        stepStarted_ = true;
        stepFrames_ = 0;
    }
    // Оба участника идут кругом: тела в кадре — в движении.
    for (u32 i = 0; i < Sim::PARTICIPANTS; ++i) {
        const f32 a = (f32)stepFrames_ * 0.05f + (f32)i * 3.14159f;
        BodyCommand c;
        c.move = { std::cos(a), std::sin(a) };
        c.yaw = std::atan2(c.move.x, c.move.y);
        app.sim().push(i, c);
    }
}

bool AutoScript::gpuStep(PolygonApp& app) {
    const GpuStep& s = GPU_STEPS[step_];
    if (++stepFrames_ < s.frames) return true;
    char msg[256];
    render::RenderSystem* r = app.render();
    std::snprintf(msg, sizeof(msg), "%s: чанки в кадре (%u), тела в кадре (%u частей)",
                  s.name, r->drawnChunks(), app.layer().instances());
    check(r->drawnChunks() > 0 && app.layer().instances() > 0, msg);
    std::snprintf(msg, sizeof(msg), "%s: интерфейс поверх кадра (%u вызовов)",
                  s.name, app.galleryDrawCalls());
    check(app.galleryDrawCalls() > 0, msg);
    const u32 errs = vk::validationErrorCount();
    std::snprintf(msg, sizeof(msg), "%s: слой проверки Vulkan молчит%s%s", s.name,
                  errs ? " — первая: " : "", errs ? vk::firstValidationError() : "");
    check(errs == 0, msg);
    ++step_;
    stepStarted_ = false;
    return true;
}

bool AutoScript::after(PolygonApp& app, u32) {
    if (step_ < GPU_STEP_COUNT) {
        if (!app.drawing()) {
            for (; step_ < GPU_STEP_COUNT; ++step_) skip(GPU_STEPS[step_].name);
            return false;
        }
        gpuStep(app);
        return step_ < GPU_STEP_COUNT;
    }
    return false;
}

} // namespace polygon
