/**
 * @file scenarios.cpp
 * @brief Полигон: автоматический режим — сценарии и их проверки.
 */
#include "scenarios.h"
#include "frame_numbers.h"
#include "palette.h"
#include "savegame.h"
#include "audio/audio_engine.h"
#include "core/log.h"
#include "platform/window.h"
#include "render/pass_sweep.h"
#include "vk/vk_context.h"
#include "world/block.h"
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace polygon {

namespace {

AutoResult* gResult = nullptr;
const char* gGroup = "";
bool        gJournal = false;

/// Строка отчёта: в stdout и, на телефоне, в журнал.
void say(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void say(const char* fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    std::printf("%s\n", line);
    if (gJournal) LOGI("%s", line);
}

void group(const char* name) {
    gGroup = name;
    say("\n  %s", name);
}

void check(bool cond, const char* what) {
    ++gResult->checks;
    if (cond) {
        say("    ok   %s", what);
    } else {
        ++gResult->failed;
        say("    FAIL %s  [%s]", what, gGroup);
    }
}

void skip(const char* what) {
    ++gResult->skipped;
    say("    --   %s (нет поверхности)", what);
}

void skipBecause(const char* what, const char* why) {
    ++gResult->skipped;
    say("    --   %s (%s)", what, why);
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

// ============================================================
// Управление касаниями (APK полигона)
// ============================================================

platform::TouchEvent touch(platform::TouchPhase ph, i32 id, f32 x, f32 y) {
    platform::TouchEvent e;
    e.phase = ph;
    e.pointerId = id;
    e.x = x;
    e.y = y;
    return e;
}

void tapRect(PolygonApp& app, i32 id, const ui::Rect& r) {
    using platform::TouchPhase;
    app.onTouch(touch(TouchPhase::Down, id, r.x + r.w * 0.5f, r.y + r.h * 0.5f));
    app.onTouch(touch(TouchPhase::Up, id, r.x + r.w * 0.5f, r.y + r.h * 0.5f));
}

void touchControls(PolygonApp& app) {
    using platform::TouchPhase;
    group("полигон: управление касаниями — телефон без клавиатуры");
    Gallery& g = app.gallery();
    GalleryModel& m = app.model();
    app.setTouchControls(true);
    app.restartWorld(WorldKind::Plaza, 7);
    app.sim().waitForGround(30.f);
    g.build(m);

    // Кнопки — столбцом у правого края, друг на друга не наезжают и
    // не лезут на панель виджетов и строку состояния.
    const i32 W = 960, H = 540;
    g.setScreen(W, H);
    g.build(m);
    bool apart = true, inside = true;
    for (u32 i = 0; i < CONTROL_COUNT; ++i) {
        const ui::Rect a = g.controlRect((Control)i);
        inside &= a.w > 0.f && a.x > g.panelRight() && a.x + a.w <= (f32)W &&
                  a.y >= 0.f && a.y + a.h < (f32)H - g.context().lineStep(2.f);
        for (u32 j = i + 1; j < CONTROL_COUNT; ++j) {
            const ui::Rect b = g.controlRect((Control)j);
            apart &= a.y + a.h <= b.y || b.y + b.h <= a.y || a.x + a.w <= b.x || b.x + b.w <= a.x;
        }
    }
    check(inside && apart, "столбец кнопок справа: все на экране, не перекрываются");
    check(g.context().interactiveCount() == 2 + CONTROL_COUNT,
          "нажимаемых областей — виджеты и кнопки управления");

    // Стик: палец слева, правее панели, ведём вперёд до упора.
    const f32 sx = (g.panelRight() + (f32)W * 0.5f) * 0.5f, sy = (f32)H * 0.6f;
    app.onTouch(touch(TouchPhase::Down, 5, sx, sy));
    app.onTouch(touch(TouchPhase::Move, 5, sx, sy - 400.f));
    BodyCommand c = app.inputCommand();
    const glm::vec2 fwd{ std::sin(app.lookYaw()), std::cos(app.lookYaw()) };
    check(m.stickOn && glm::dot(c.move, fwd) > 0.95f && c.sprint,
          "стик вперёд до упора — идти вперёд по взгляду, бегом");
    app.onTouch(touch(TouchPhase::Up, 5, sx, sy - 400.f));
    c = app.inputCommand();
    check(!m.stickOn && glm::dot(c.move, c.move) < 0.01f, "палец отпущен — стоять");

    // Взгляд: палец справа ведём влево — поворот.
    const f32 yaw0 = app.lookYaw();
    app.onTouch(touch(TouchPhase::Down, 6, (f32)W * 0.7f, sy));
    app.onTouch(touch(TouchPhase::Move, 6, (f32)W * 0.7f - 200.f, sy));
    app.onTouch(touch(TouchPhase::Up, 6, (f32)W * 0.7f - 200.f, sy));
    check(app.lookYaw() > yaw0 + 0.1f, "палец справа поворачивает взгляд");

    // Стик и кнопка разом: второй палец жмёт прыжок, пока первый ведёт.
    app.onTouch(touch(TouchPhase::Down, 7, sx, sy));
    app.onTouch(touch(TouchPhase::Move, 7, sx + 30.f, sy));
    tapRect(app, 8, g.controlRect(Control::Jump));
    app.handleControls();
    c = app.inputCommand();
    check(c.jump && c.move.x * c.move.x + c.move.y * c.move.y > 0.01f,
          "кнопка вторым пальцем, пока первый держит стик: прыжок на ходу");
    app.onTouch(touch(TouchPhase::Up, 7, sx + 30.f, sy));
    c = app.inputCommand();
    check(!c.jump, "прыжок — один раз на нажатие");

    // Смена участника, сохранение, панель.
    const u32 who = app.controlled();
    tapRect(app, 9, g.controlRect(Control::Swap));
    app.handleControls();
    check(app.controlled() != who, "SWAP — ведём другого участника");
    std::remove(app.savePath().c_str());
    tapRect(app, 10, g.controlRect(Control::Save));
    app.handleControls();
    std::FILE* f = std::fopen(app.savePath().c_str(), "rb");
    check(f != nullptr, "SAVE — сохранение файлом движка");
    if (f) std::fclose(f);
    const bool shown = m.showWidgets;
    tapRect(app, 11, g.controlRect(Control::Widgets));
    app.handleControls();
    g.build(m);
    check(m.showWidgets != shown && g.panelRight() == 0.f && g.buttonRect().w == 0.f,
          "PANEL прячет виджеты, кнопки управления остаются");
    tapRect(app, 12, g.controlRect(Control::Widgets));
    app.handleControls();

    // Вырез камеры: окно полигона заходит под него, как окно игры.
    // Слева и справа (поворот на 180°): панель, столбец кнопок, текст
    // строки состояния и кольцо стика — вне выреза. Палец у самого края
    // (у выреза — над ним) стик заводит, кольцо отодвигается, а тело не
    // дёргается: ход — от места касания, а не от центра кольца.
    {
        const i32 cut = 60;
        const bool widgetsWas = m.showWidgets;
        const glm::vec2 ahead{ std::sin(app.lookYaw()), std::cos(app.lookYaw()) };
        bool clear = true, ring = true, still = true;
        for (int right = 0; right < 2; ++right) {
            platform::SafeArea sa;
            (right ? sa.right : sa.left) = cut;
            g.setSafeArea(sa);
            m.showWidgets = true;
            g.build(m);
            const f32 L = g.safeLeft(), R = g.safeRight();
            auto in = [&](const ui::Rect& r) { return r.w > 0.f && r.x >= L && r.x + r.w <= R; };
            for (u32 i = 0; i < CONTROL_COUNT; ++i) clear &= in(g.controlRect((Control)i));
            clear &= in(g.buttonRect()) && in(g.toggleRect()) && g.statusTextX() >= L;

            // Панель спрятана — стик заводится от самого края экрана.
            m.showWidgets = false;
            g.build(m);
            clear &= g.panelRight() == 0.f && g.statusTextX() >= L;
            const f32 x = right ? 2.f : L * 0.5f, y = (f32)H * 0.6f;
            app.onTouch(touch(TouchPhase::Down, 13, x, y));
            const f32 rad = g.stickRadius();
            ring &= m.stickOn && m.stickX - rad >= L - 0.01f && m.stickX + rad <= R + 0.01f;
            c = app.inputCommand();
            still &= glm::dot(c.move, c.move) < 0.01f;
            // Палец на месте касания — хода нет, хотя кольцо от него
            // отодвинуто почти на свой радиус.
            app.onTouch(touch(TouchPhase::Move, 13, x, y));
            c = app.inputCommand();
            still &= glm::dot(c.move, c.move) < 0.01f;
            app.onTouch(touch(TouchPhase::Move, 13, x, y - 400.f));
            c = app.inputCommand();
            still &= glm::dot(c.move, ahead) > 0.95f;
            app.onTouch(touch(TouchPhase::Up, 13, x, y - 400.f));
        }
        m.showWidgets = widgetsWas;
        g.setSafeArea(platform::SafeArea{});
        g.build(m);
        check(clear, "вырез слева и справа: панель, кнопки и строка состояния — вне его");
        check(ring, "вырез: палец у края заводит стик, кольцо — целиком вне выреза");
        check(still, "кольцо отодвинуто — палец на месте касания не двигает, вперёд — вперёд");
    }

    // Без поверхности замер не начинается сам по себе, но встаёт
    // сценарием — и не поверх другого.
    check(app.scripted() && !app.startMeasure(), "замер не встаёт поверх идущего сценария");

}

} // namespace

void AutoScript::logic(PolygonApp& app) {
    gResult = &result_;
    gJournal = journal_;
    say("полигон: автоматический режим (%s)",
        app.drawing() ? "кадры на поверхности" : "без поверхности");
    paletteAndWorlds(app);
    participants(app);
    editsAndSave(app);
    sound(app);

    // Проверки каркаса интерфейса ставят свои условия: касания
    // выключены, экран 960x540. На телефоне после проверок полигон
    // остаётся человеку — его касания и его экран обязаны вернуться:
    // иначе у него пропадают стик и кнопки, а раскладка расходится с
    // экраном.
    const bool touchWas = app.options().touchControls;
    const i32 sw = app.gallery().screenW(), sh = app.gallery().screenH();
    app.setTouchControls(false);
    gallery(app);
    touchControls(app);
    app.setTouchControls(touchWas);
    app.gallery().setScreen(sw, sh);
    app.relayout();
    check(app.options().touchControls == touchWas && app.gallery().screenW() == sw &&
          app.gallery().screenH() == sh,
          "после проверок касания и экран — те же, что до них");
}

void AutoScript::afterOnPhone(PolygonApp& app) {
    gResult = &result_;
    group("полигон: как на телефоне — после проверок полигон отдан человеку");
    Gallery& g = app.gallery();
    GalleryModel& m = app.model();
    g.build(m);
    char msg[200];
    check(app.options().touchControls && m.touchControls && !app.scripted(),
          "касания включены, сценария нет — управляет человек");
    if (app.drawing()) {
        std::snprintf(msg, sizeof(msg), "раскладка интерфейса — по окну (%dx%d, окно %dx%d)",
                      g.screenW(), g.screenH(), app.windowWidth(), app.windowHeight());
        check(g.screenW() == app.windowWidth() && g.screenH() == app.windowHeight(), msg);
    } else {
        skip("раскладка интерфейса — по окну");
    }
    bool buttons = true;
    for (u32 i = 0; i < CONTROL_COUNT; ++i) buttons &= g.controlRect((Control)i).w > 0.f;
    check(buttons, "все кнопки управления на экране, MEASURE и LOG тоже");
    std::snprintf(msg, sizeof(msg), "итог проверок и отдача журнала — строкой на экране: «%s»",
                  app.notice().c_str());
    check(app.notice().rfind("checks ", 0) == 0 &&
          app.notice().find("journal") != std::string::npos, msg);
    check(app.sim().kind() == WorldKind::Course && app.settings().graphics.preset ==
          config::GraphicsPreset::Medium, "мир и качество — те, с которых начинается полигон");
    // Журнал — тот, что уходит в буфер обмена: в нём проверки и их итог.
    std::string journal;
    if (std::FILE* f = std::fopen(crash::logPath(), "rb")) {
        char buf[4096];
        for (usize n; (n = std::fread(buf, 1, sizeof(buf), f)) > 0;) journal.append(buf, n);
        std::fclose(f);
    }
    std::snprintf(msg, sizeof(msg), "журнал в файле: проверки и их итог (%zu байт, %s)",
                  journal.size(), crash::logPath());
    check(journal.find("автоматический режим") != std::string::npos &&
          journal.find("полигон: checks ") != std::string::npos, msg);

    tapRect(app, 30, g.controlRect(Control::Measure));
    app.handleControls();
    check(app.scripted(), "MEASURE — замер начинается");
}

std::string AutoScript::summary() const {
    char buf[160];
    std::snprintf(buf, sizeof(buf), "checks %u/%u%s, skipped %u",
                  result_.checks - result_.failed, result_.checks,
                  result_.failed ? " FAILED" : " ok", result_.skipped);
    return buf;
}

// ============================================================
// Кадр движка: миры и уровни графики, картинка числами
// ============================================================

namespace {

/// Чем снимок кадра служит проверкам.
enum class Shot : u8 {
    Own,        ///< только свои числа: закрашен ли кадр, нет ли шва
    Reference,  ///< опорный кадр сравнения: тела стоят
    Compare,    ///< та же сцена с другими настройками — сравнить с опорным
};

struct GpuStep {
    const char*          name;
    const char*          key;      ///< имя снимка PNG (--shots)
    WorldKind            world;
    config::QualityLevel quality;
    u32                  frames;
    /// Своё разрешение и сглаживание поверх уровня (0 — как у уровня).
    i32                  scale = 0;
    config::AntiAliasing aa    = config::AntiAliasing::Off;
    config::DynamicResolution dyn = config::DynamicResolution::Off;
    Shot                 shot  = Shot::Own;
};

// MSAA 4x на пониженном разрешении — как у тестировщика на Tecno Spark
// Go 2 (Mali-G57). Картинка сцены при этом пересоздаётся на каждом
// шаге, и сведение обязано перейти на новую: сверка по номеру
// картинки, а слой проверки поймал бы выборку из уничтоженной.
//
// Дальше — одна сцена при разных настройках: тела стоят, мир и камера
// те же, меняются только разрешение и сглаживание — на ходу, как у
// игрока в меню. Картинка обязана остаться той же, что опорная. Сцена,
// сжатая в угол, или край из чужой части картинки сцены — нет.
// Динамическое разрешение — последним: только оно рисует ЧАСТЬ
// картинки сцены, и только там сведение берёт долю картинки меньше
// единицы.
constexpr GpuStep GPU_STEPS[] = {
    { "plaza, среднее качество",  "plaza-medium",    WorldKind::Plaza,  config::QualityLevel::Medium, 40 },
    { "course, низкое качество",  "course-low",      WorldKind::Course, config::QualityLevel::Low,    40 },
    { "course, высокое качество", "course-high",     WorldKind::Course, config::QualityLevel::High,   40 },
    { "course, MSAA 4x на 50%",   "course-msaa4-50", WorldKind::Course, config::QualityLevel::High,   30,
      50, config::AntiAliasing::Msaa4 },
    { "course, MSAA 4x на 70%",   "course-msaa4-70", WorldKind::Course, config::QualityLevel::High,   30,
      70, config::AntiAliasing::Msaa4 },
    { "hills, среднее качество",  "hills-medium",    WorldKind::Hills,  config::QualityLevel::Medium, 60 },

    { "опорный кадр: course, 100%, без сглаживания", "same-ref", WorldKind::Course,
      config::QualityLevel::High, 20, 100, config::AntiAliasing::Off,
      config::DynamicResolution::Off, Shot::Reference },
    { "та же сцена с FXAA",           "same-fxaa",     WorldKind::Course, config::QualityLevel::High, 6,
      100, config::AntiAliasing::Fxaa,  config::DynamicResolution::Off, Shot::Compare },
    { "та же сцена на 50%",           "same-50",       WorldKind::Course, config::QualityLevel::High, 6,
      50,  config::AntiAliasing::Off,   config::DynamicResolution::Off, Shot::Compare },
    { "та же сцена на 50%, MSAA 4x",  "same-50-msaa4", WorldKind::Course, config::QualityLevel::High, 6,
      50,  config::AntiAliasing::Msaa4, config::DynamicResolution::Off, Shot::Compare },
    { "та же сцена на 70%, MSAA 4x",  "same-70-msaa4", WorldKind::Course, config::QualityLevel::High, 6,
      70,  config::AntiAliasing::Msaa4, config::DynamicResolution::Off, Shot::Compare },
    { "та же сцена на 85%, MSAA 2x",  "same-85-msaa2", WorldKind::Course, config::QualityLevel::High, 6,
      85,  config::AntiAliasing::Msaa2, config::DynamicResolution::Off, Shot::Compare },
    { "та же сцена, динамическое разрешение", "same-dynamic", WorldKind::Course,
      config::QualityLevel::High, 100, 100, config::AntiAliasing::Off,
      config::DynamicResolution::Performance, Shot::Compare },
};
constexpr u32 GPU_STEP_COUNT = sizeof(GPU_STEPS) / sizeof(GPU_STEPS[0]);

/// Цель кадра на шаге с динамическим разрешением. Оно меряет кадр против
/// цели, а с тёплым кэшем шейдеров Mesa кадр lavapipe укладывался в 60:
/// масштаб не падал, и второй прогон в том же контейнере краснел (пилот
/// DP Verify, 11 октября 2026). Тысяча кадров — 1 мс: кадр заведомо
/// дольше на любой машине, и проверка судит сведение, а не скорость.
constexpr f32 DYN_TARGET_FPS = 1000.f;

/// Заливка картинки цепочки до кадра: цвет, которого в сцене нет.
constexpr u8 FILL[4] = { 255, 0, 255, 255 };

/// Пределы чисел кадра. Подобраны по кадрам lavapipe и проверены
/// порчами: сведение, не дотянувшееся до края на несколько точек, и
/// сцена, сжатая в угол, их не проходят (docs/ARCHITECTURE.md §1.7).
constexpr f32 SEAM_MAX       = 2.5f;  ///< шов у края против следующих пар полос
constexpr f32 LUMA_MIN       = 40.f, LUMA_MAX = 230.f;
constexpr f32 DETAIL_MIN     = 0.01f; ///< доля точек, отличных от соседа
constexpr f32 SKY_TOP_MIN    = 0.5f;  ///< дневное небо в верхней восьмой
constexpr f32 SKY_BOTTOM_MAX = 0.25f; ///< и не оно внизу
constexpr f32 SAME_MEAN_MAX  = 6.f;   ///< средняя разница клеток с опорным, 0..255
constexpr f32 SAME_CELL_MAX  = 40.f;  ///< худшая клетка

/// Камера шага: над площадкой или над холмами, взгляд вниз.
void stepCamera(PolygonApp& app, WorldKind w) {
    const f32 F = (f32)FLOOR_Y;
    if (w == WorldKind::Hills)
        app.overviewCamera({ 0.f, 62.f, 40.f }, 3.14159f, -0.45f);
    else
        app.overviewCamera({ 0.f, F + 9.f, 16.f }, 3.14159f, -0.45f);
}

/// Мир дорисован: очередь мира разобрана, чанков в кадре без меша нет.
bool settled(PolygonApp& app) {
    return app.sim().world().pendingJobs() == 0 && app.render() &&
           app.render()->waitingChunks() == 0;
}

} // namespace

void AutoScript::before(PolygonApp& app, u32) {
    if (!logicDone_) {
        logic(app);
        logicDone_ = true;
        group("полигон: кадр движка — миры и уровни графики, картинка числами");
    }
    if (step_ >= GPU_STEP_COUNT) return;
    const GpuStep& s = GPU_STEPS[step_];
    if (!app.drawing()) return;
    if (!stepStarted_) {
        app.setQuality(s.quality);
        if (s.scale) {
            config::GraphicsSettings& g = app.settings().graphics;
            g.preset       = config::GraphicsPreset::Custom;
            g.renderScale  = s.scale;
            g.antiAliasing = s.aa;
            g.dynamicRes   = s.dyn;
        }
        if (app.render())
            app.render()->setTargetFps(s.dyn != config::DynamicResolution::Off ? DYN_TARGET_FPS
                                                                               : app.pacing().targetFps);
        // Сравнение — на той же сцене: мир, камера и тела опорного
        // кадра остаются, меняются только настройки.
        if (s.shot != Shot::Compare) {
            app.restartWorld(s.world, 7);
            app.sim().waitForGround(30.f);
            stepCamera(app, s.world);
        }
        stepStarted_ = true;
        stepFrames_ = 0;
        shootNow_ = false;
    }
    // Снимок этого кадра — с заливкой: что от неё останется, кадр не
    // закрасил. И без интерфейса: он рисуется после сведения в родном
    // разрешении и закрыл бы края кадра — строка состояния внизу
    // полупрозрачна, и кайма под ней не осталась бы цветом заливки.
    // Интерфейс проверен кадром раньше.
    // Цепочка без снимков — кадр всё равно идёт, а разбор скажет, что
    // снимать нечем (pictureChecks).
    if (shootNow_) {
        app.vk().requestFrameCapture(FILL);
        savedPasses_ = app.settings().renderPasses;
        app.settings().renderPasses &= ~render::passBit(vk::Context::GpuPass::Ui);
    }
    if (s.shot != Shot::Own) return;
    // Оба участника идут кругом: тела в кадре — в движении.
    for (u32 i = 0; i < Sim::PARTICIPANTS; ++i) {
        const f32 a = (f32)stepFrames_ * 0.05f + (f32)i * 3.14159f;
        BodyCommand c;
        c.move = { std::cos(a), std::sin(a) };
        c.yaw = std::atan2(c.move.x, c.move.y);
        app.sim().push(i, c);
    }
}

void AutoScript::pictureChecks(PolygonApp& app) {
    const GpuStep& s = GPU_STEPS[step_];
    char msg[400];
    vk::Context::FrameCapture shot;
    if (!app.vk().frameCaptureAvailable()) {
        std::snprintf(msg, sizeof(msg), "%s: картинка числами", s.name);
        skipBecause(msg, "цепочка показа не отдаёт кадр");
        return;
    }
    if (!app.vk().takeFrameCapture(shot)) {
        std::snprintf(msg, sizeof(msg), "%s: снимок показанного кадра", s.name);
        check(false, msg);
        return;
    }
    const FrameNumbers n = frameNumbers(shot);
    say("    кадр %s", describe(n).c_str());
    if (!app.options().shotsDir.empty()) {
        char path[512];
        std::snprintf(path, sizeof(path), "%s/%02u-%s.png", app.options().shotsDir.c_str(),
                      step_, s.key);
        if (!saveShot(shot, path)) say("    снимок не записан: %s", path);
    }

    using E = FrameNumbers;
    std::snprintf(msg, sizeof(msg),
                  "%s: кадр закрашен весь — незакрашенных точек %u, кайма слева %u, справа %u, "
                  "сверху %u, снизу %u", s.name, n.unpainted, n.unpaintedEdge[E::Left],
                  n.unpaintedEdge[E::Right], n.unpaintedEdge[E::Top], n.unpaintedEdge[E::Bottom]);
    check(n.unpainted == 0, msg);
    const f32 seam = std::max(std::max(n.seam[E::Left], n.seam[E::Right]),
                              std::max(n.seam[E::Top], n.seam[E::Bottom]));
    std::snprintf(msg, sizeof(msg), "%s: у краёв нет шва (%.1f %.1f %.1f %.1f, предел %.1f)",
                  s.name, (double)n.seam[E::Left], (double)n.seam[E::Right],
                  (double)n.seam[E::Top], (double)n.seam[E::Bottom], (double)SEAM_MAX);
    check(seam < SEAM_MAX, msg);
    std::snprintf(msg, sizeof(msg), "%s: кадр что-то показывает — яркость %.0f, подробность %.1f%%",
                  s.name, (double)n.meanLuma, (double)n.detail * 100.0);
    check(n.meanLuma > LUMA_MIN && n.meanLuma < LUMA_MAX && n.detail > DETAIL_MIN, msg);
    std::snprintf(msg, sizeof(msg), "%s: небо сверху (%.0f%%), внизу — не оно (%.0f%%)", s.name,
                  (double)n.skyTop * 100.0, (double)n.skyBottom * 100.0);
    check(n.skyTop > SKY_TOP_MIN && n.skyBottom < SKY_BOTTOM_MAX, msg);

    if (s.shot == Shot::Reference) {
        reference_ = n;
        return;
    }
    if (s.shot != Shot::Compare) return;
    if (s.dyn != config::DynamicResolution::Off) {
        const VkExtent2D se = app.vk().sceneExtent(), ae = app.vk().scene().allocExtent();
        std::snprintf(msg, sizeof(msg), "%s: сцена рисует часть своей картинки (%ux%u из %ux%u)",
                      s.name, se.width, se.height, ae.width, ae.height);
        check(app.vk().sceneOffscreen() && se.width < ae.width && se.height < ae.height, msg);
    }
    const f32 mean = gridDistance(n, reference_), worst = gridWorstCell(n, reference_);
    std::snprintf(msg, sizeof(msg),
                  "%s: картинка та же, что опорная — разница клеток %.1f (предел %.0f), "
                  "худшая %.1f (предел %.0f)", s.name, (double)mean, (double)SAME_MEAN_MAX,
                  (double)worst, (double)SAME_CELL_MAX);
    check(mean < SAME_MEAN_MAX && worst < SAME_CELL_MAX, msg);
}

bool AutoScript::gpuStep(PolygonApp& app) {
    const GpuStep& s = GPU_STEPS[step_];
    char msg[256];
    if (shootNow_) {
        // Кадр снимка: числа картинки и слой проверки за весь шаг.
        app.settings().renderPasses = savedPasses_;
        pictureChecks(app);
        const u32 errs = vk::validationErrorCount();
        std::snprintf(msg, sizeof(msg), "%s: слой проверки Vulkan молчит%s%s", s.name,
                      errs ? " — первая: " : "", errs ? vk::firstValidationError() : "");
        check(errs == 0, msg);
        ++step_;
        stepStarted_ = false;
        shootNow_ = false;
        return true;
    }
    // Снимок — когда шаг отыграл свои кадры, а сравнению ещё и мир
    // дорисован: недостроенный чанк — не та же картинка.
    ++stepFrames_;
    const bool still = s.shot != Shot::Own;
    if (stepFrames_ < s.frames) return true;
    if (still && !settled(app) && stepFrames_ < s.frames + 600) return true;

    render::RenderSystem* r = app.render();
    std::snprintf(msg, sizeof(msg), "%s: чанки в кадре (%u), тела в кадре (%u частей)",
                  s.name, r->drawnChunks(), app.layer().instances());
    check(r->drawnChunks() > 0 && app.layer().instances() > 0, msg);
    std::snprintf(msg, sizeof(msg), "%s: интерфейс поверх кадра (%u вызовов)",
                  s.name, app.galleryDrawCalls());
    check(app.galleryDrawCalls() > 0, msg);
    if (app.vk().sceneOffscreen()) {
        std::snprintf(msg, sizeof(msg), "%s: сведение читает нынешнюю картинку сцены (%ux%u)",
                      s.name, app.vk().sceneExtent().width, app.vk().sceneExtent().height);
        check(r->compositeSceneGeneration() == app.vk().scene().generation(), msg);
    }
    shootNow_ = true;
    return true;
}

// Android шлёт APP_CMD_WINDOW_RESIZED и APP_CMD_CONFIG_CHANGED и окну,
// которое не изменилось, — на каждом запуске и возвращении; пересборка
// цепочки стоит vkDeviceWaitIdle, глубины и картинки сцены
// (vk::Context::onWindowChanged). На телефоне — то же окно, как у игры;
// на lavapipe поверхность без экрана размера не знает, как Wayland, и
// размер ей задаёт окно — там проверяется и другое окно.
void AutoScript::windowChecks(PolygonApp& app) {
    group("кадр: сообщение окна — цепочка показа только под другое окно");
    vk::Context& vk = app.vk();
    const VkExtent2D was = vk.extent();
    const u64 r0 = vk.swapchainRebuilds();
    char msg[200];
    app.onWindowResized();
    std::snprintf(msg, sizeof(msg), "окно то же (%ux%u) — цепочка не пересоздана (пересборок %llu)",
                  was.width, was.height, (unsigned long long)(vk.swapchainRebuilds() - r0));
    check(vk.swapchainRebuilds() == r0 && vk.extent().width == was.width &&
              vk.extent().height == was.height, msg);
    if (!vk.extentFromWindow()) {
        skipBecause("окно другого размера — цепочка под него", "размер задаёт поверхность");
        return;
    }
    const u32 w = std::max(64u, was.width - 64u), h = std::max(64u, was.height - 36u);
    const bool rebuilt = vk.onWindowChanged(w, h);
    std::snprintf(msg, sizeof(msg), "окно %ux%u — цепочка пересоздана под него (%ux%u)", w, h,
                  vk.extent().width, vk.extent().height);
    check(rebuilt && vk.swapchainRebuilds() == r0 + 1 && vk.extent().width == w &&
              vk.extent().height == h, msg);
    vk.onWindowChanged(was.width, was.height);
    check(vk.extent().width == was.width && vk.extent().height == was.height &&
              vk.swapchainRebuilds() == r0 + 2,
          "и обратно под прежнее окно");

    // Пересоздать уже попросили (смена синхронизации), и тут пришло
    // сообщение окна: одна пересборка, и просьба ею исполнена — второй
    // на следующем кадре с причиной «кадр не начался» нет.
    const bool vs = vk.vsync();
    const bool maxRate = app.frameMode() == FrameMode::Max;
    vk.setVsync(!vs, maxRate);
    const bool pending = vk.resizePending();
    vk.onWindowChanged(was.width, was.height);
    check(pending && !vk.resizePending() && vk.swapchainRebuilds() == r0 + 3,
          "просьба пересоздать и сообщение окна — одна пересборка, просьба исполнена");
    vk.setVsync(vs, maxRate);
    vk.onWindowChanged(was.width, was.height);
    check(!vk.resizePending() && vk.swapchainRebuilds() == r0 + 4, "синхронизация — как была");
}

bool AutoScript::after(PolygonApp& app, u32) {
    if (step_ < GPU_STEP_COUNT) {
        if (!app.drawing()) {
            for (; step_ < GPU_STEP_COUNT; ++step_) skip(GPU_STEPS[step_].name);
            return false;
        }
        gpuStep(app);
        if (step_ < GPU_STEP_COUNT) return true;
        windowChecks(app);
    }
    return false;
}

} // namespace polygon
