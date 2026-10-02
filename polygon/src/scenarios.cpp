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
// Кадр движка: миры и уровни графики
// ============================================================

namespace {

struct GpuStep {
    const char*          name;
    WorldKind            world;
    config::QualityLevel quality;
    u32                  frames;
    /// Своё разрешение и сглаживание поверх уровня (0 — как у уровня).
    i32                  scale = 0;
    config::AntiAliasing aa    = config::AntiAliasing::Off;
};

// Последние два шага — MSAA 4x на пониженном разрешении, как у
// тестировщика на Tecno Spark Go 2 (Mali-G57). Картинка сцены при этом
// пересоздаётся на каждом шаге, и сведение обязано перейти на новую:
// сверка по номеру картинки, а слой проверки поймал бы выборку из
// уничтоженной.
constexpr GpuStep GPU_STEPS[] = {
    { "plaza, среднее качество", WorldKind::Plaza,  config::QualityLevel::Medium, 40 },
    { "course, низкое качество", WorldKind::Course, config::QualityLevel::Low,    40 },
    { "course, высокое качество", WorldKind::Course, config::QualityLevel::High,  40 },
    { "course, MSAA 4x на 50%",  WorldKind::Course, config::QualityLevel::High,   30,
      50, config::AntiAliasing::Msaa4 },
    { "course, MSAA 4x на 70%",  WorldKind::Course, config::QualityLevel::High,   30,
      70, config::AntiAliasing::Msaa4 },
    { "hills, среднее качество", WorldKind::Hills,  config::QualityLevel::Medium, 60 },
};
constexpr u32 GPU_STEP_COUNT = sizeof(GPU_STEPS) / sizeof(GPU_STEPS[0]);

} // namespace

// ============================================================
// Картинка на экране — числами
// ============================================================
//
// То, что до сих пор проверялось глазом на телефоне: сцена во весь
// экран, без каймы по краю и без обрывков прошлого кадра. Снимок
// показанного кадра (vk::Context::requestFrameShot) отвечает на это
// числами, и числа ложатся в журнал: человеку остаётся отдать журнал.
//
// Мир один на все шаги и неподвижен — площадка без воды, растений и
// команд телам, небо выставлено раз. Поэтому разница между кадрами —
// это разрешение и сглаживание, и ничто другое. Разрешение со
// сглаживанием меняются НА ХОДУ, без пересоздания мира: именно так их
// меняет меню игры, и именно на этом ломалась картинка на Mali-G57.

namespace {

struct ShotStep {
    const char*          name;
    i32                  scale;    ///< разрешение сцены, %
    config::AntiAliasing aa;
};

// Опорный шаг — первый: родное разрешение без сглаживания. Дальше —
// MSAA 4x от 95 до 50 процентов (на чём у тестировщика шла кайма),
// MSAA 2x, FXAA и возвращение к родному: вернуться должно так же
// чисто, как уйти.
constexpr ShotStep SHOT_STEPS[] = {
    { "100% без сглаживания (опора)", 100, config::AntiAliasing::Off  },
    { "95% + MSAA 4x",                 95, config::AntiAliasing::Msaa4 },
    { "85% + MSAA 4x",                 85, config::AntiAliasing::Msaa4 },
    { "70% + MSAA 4x",                 70, config::AntiAliasing::Msaa4 },
    { "50% + MSAA 4x",                 50, config::AntiAliasing::Msaa4 },
    { "50% + MSAA 2x",                 50, config::AntiAliasing::Msaa2 },
    { "70% + FXAA",                    70, config::AntiAliasing::Fxaa  },
    { "100% + FXAA",                  100, config::AntiAliasing::Fxaa  },
    { "назад на 100% без сглаживания", 100, config::AntiAliasing::Off  },
};
constexpr u32 SHOT_STEP_COUNT = sizeof(SHOT_STEPS) / sizeof(SHOT_STEPS[0]);

/// Сколько кадров даётся шагу до снимка: пересоздание картинки сцены,
/// пересборка конвейеров и пара кадров на устоявшуюся картинку.
constexpr u32 SHOT_SETTLE = 12;

/// Цвет, которым очищается проход экрана, когда очистка есть. Пустая
/// точка — это он.
constexpr u8 CLEAR_R = 0, CLEAR_G = 0, CLEAR_B = 0;

/// Два снимка шага: день от камеры A и вечер от камеры B. Сцена та же,
/// свет и взгляд другие — значит всё, что рисуется заново, обязано
/// поменяться, а что осталось от прошлого кадра — нет.
///
/// Меняется и свет, и взгляд, потому что у каждого есть слепое место:
/// угол площадки под светильником от смены неба почти не меняется
/// (0.7% яркости — светит ему лампа, а не солнце), а ровное небо почти
/// не меняется от доворота камеры. Вместе они не оставляют на кадре
/// места, которое могло бы не измениться.
constexpr f32 SKY_DAY     = 0.35f;
constexpr f32 SKY_EVENING = 0.72f;
constexpr f32 SHOT_YAW    = 3.14159f;
constexpr f32 SHOT_YAW_B  = SHOT_YAW + 0.12f;
constexpr f32 SHOT_PITCH  = -0.45f;



/// Докуда плитки двух кадров одной сцены могут разойтись. Смена
/// разрешения и сглаживания даёт по всем плиткам небольшое ровное
/// расхождение; обрывок прошлого кадра или мусор в полосе — большое в
/// своих. Порог между этими двумя случаями.
constexpr f32 TILE_LIMIT = 0.12f;

} // namespace

void AutoScript::shotBefore(PolygonApp& app) {
    if (shot_ >= SHOT_STEP_COUNT || !app.drawing()) return;
    const ShotStep& s = SHOT_STEPS[shot_];
    if (!shotStarted_) {
        if (shot_ == 0) {
            group("полигон: картинка на экране — числами");
            // Площадка: ни воды, ни растений — кадр стои́т, и разница
            // между шагами не может прийти от содержимого.
            app.setQuality(config::QualityLevel::Medium);
            app.restartWorld(WorldKind::Plaza, 7);
            app.sim().waitForGround(30.f);
            app.overviewCamera({ 0.f, (f32)FLOOR_Y + 9.f, 16.f }, SHOT_YAW, SHOT_PITCH);
            app.setSky(SKY_DAY, 0.f);
        }
        config::GraphicsSettings& g = app.settings().graphics;
        g.preset       = config::GraphicsPreset::Custom;
        g.renderScale  = s.scale;
        g.antiAliasing = s.aa;
        // Динамическое разрешение здесь не к месту: оно меняло бы
        // масштаб само, и шаг мерил бы не то, что в нём написано.
        g.dynamicRes   = config::DynamicResolution::Off;
        app.overviewCamera({ 0.f, (f32)FLOOR_Y + 9.f, 16.f }, SHOT_YAW, SHOT_PITCH);
        app.setSky(SKY_DAY, 0.f);
        shotStarted_ = true;
        shotFrames_  = 0;
        shotAsked_   = false;
        shotTake_    = 0;
    }
}

bool AutoScript::shotAfter(PolygonApp& app) {
    const ShotStep& s = SHOT_STEPS[shot_];
    // Первый снимок — после того, как картинка сцены пересоздана и кадр
    // устоялся. Второй — сразу за сменой света и взгляда, а не через
    // несколько кадров: полоса, не перерисованная сейчас, через три
    // кадра успеет обновиться по кругу картинок цепочки показа и станет
    // неотличима от правильной.
    const u32 settle = shotTake_ == 0 ? SHOT_SETTLE : 1;
    if (++shotFrames_ < settle) return true;

    // Кадр снимается в два приёма: просьба — после одного кадра,
    // снимок — после следующего, когда копия записана и кадр ушёл.
    if (!shotAsked_) {
        app.vk().requestFrameShot();
        shotAsked_ = true;
        return true;
    }

    auto nextStep = [&] {
        ++shot_;
        shotStarted_ = false;
        return shot_ < SHOT_STEP_COUNT;
    };

    char msg[320];
    vk::Context::FrameShot frame;
    if (!app.vk().fetchFrameShot(frame)) {
        std::snprintf(msg, sizeof(msg), "%s: снимок кадра получен", s.name);
        check(false, msg);
        return nextStep();
    }
    const ShotStats st = statsOf(frame, CLEAR_R, CLEAR_G, CLEAR_B);
    say("       %s, %s: %s", s.name,
        shotTake_ == 0 ? "день, камера A" : "вечер, камера B", describe(st).c_str());

    if (shotTake_ == 0) {
        std::snprintf(msg, sizeof(msg), "%s: кадр не пустой (не цветом очистки %.1f%% точек)",
                      s.name, (double)(st.coverage * 100.f));
        check(st.coverage > 0.5f, msg);

        // Кайма от пониженного разрешения, если проход экрана её
        // очистил, — это точки цвета очистки по самому краю.
        std::snprintf(msg, sizeof(msg), "%s: каймы по краю нет (пустых точек %u)",
                      s.name, st.edgeHoles);
        check(st.edgeHoles == 0, msg);

        if (shot_ == 0) {
            reference_ = st;
        } else {
            // Сцена закрывает экран так же, как на родном разрешении.
            const f32 drift = std::fabs(st.coverage - reference_.coverage);
            std::snprintf(msg, sizeof(msg),
                          "%s: закрывает экран как опорный кадр (разница покрытия %.2f%%)",
                          s.name, (double)(drift * 100.f));
            check(drift < 0.01f, msg);

            u32 which = 0;
            const f32 worst = worstTile(reference_, st, &which);
            std::snprintf(msg, sizeof(msg),
                          "%s: кадр тот же, что на родном разрешении — "
                          "наибольшее расхождение плитки %.3f (плитка %u,%u)",
                          s.name, (double)worst, which % ShotStats::TILES,
                          which / ShotStats::TILES);
            check(worst < TILE_LIMIT, msg);
        }

        // Сведение обязано читать нынешнюю картинку сцены: на смене
        // разрешения и сглаживания она пересоздаётся.
        if (app.vk().sceneOffscreen()) {
            std::snprintf(msg, sizeof(msg),
                          "%s: сведение читает нынешнюю картинку сцены (%ux%u)",
                          s.name, app.vk().sceneExtent().width, app.vk().sceneExtent().height);
            check(app.render()->compositeSceneGeneration() == app.vk().scene().generation(), msg);
        }

        // Второй снимок — та же сцена при другом свете и другом взгляде.
        day_ = st;
        app.overviewCamera({ 0.f, (f32)FLOOR_Y + 9.f, 16.f }, SHOT_YAW_B, SHOT_PITCH);
        app.setSky(SKY_EVENING, 0.f);
        shotTake_  = 1;
        shotFrames_ = 0;
        shotAsked_  = false;
        return true;
    }

    // ---- Кадр рисуется заново ВЕСЬ ----
    //
    // Проход экрана кадр не очищает: что сведение не закрыло, остаётся
    // от прошлого кадра. На неподвижной сцене такой остаток выглядит
    // правильным, поэтому небо сменилось: перерисованное поменялось,
    // остаток прошлого кадра — нет.
    u32 which = 0;
    const u32 stale = staleTiles(day_, st, &which);
    char where[48] = "";
    if (stale)
        std::snprintf(where, sizeof(where), ", первая %u,%u",
                      which % ShotStats::TILES, which / ShotStats::TILES);
    std::snprintf(msg, sizeof(msg),
                  "%s: со сменой света и взгляда перерисован весь кадр — плиток от "
                  "прошлого кадра %u из %u%s",
                  s.name, stale, ShotStats::TILES * ShotStats::TILES, where);
    check(stale == 0, msg);

    // Края — по отдельности: полоса в две точки шириной в плитке
    // высотой в шестьдесят растворяется, а именно она и остаётся от
    // прошлого кадра, когда сведение не дотянулось до края.
    u32 whichSide = 0;
    const u32 sides = staleSides(day_, st, &whichSide);
    std::snprintf(msg, sizeof(msg),
                  "%s: и все четыре края вместе с ним (сторон от прошлого кадра %u%s%s)",
                  s.name, sides, sides ? ", первая — " : "",
                  sides ? ShotStats::sideName(whichSide) : "");
    check(sides == 0, msg);

    app.overviewCamera({ 0.f, (f32)FLOOR_Y + 9.f, 16.f }, SHOT_YAW, SHOT_PITCH);
    app.setSky(SKY_DAY, 0.f);
    return nextStep();
}

void AutoScript::before(PolygonApp& app, u32) {
    if (!logicDone_) {
        logic(app);
        logicDone_ = true;
        group("полигон: кадр движка — миры и уровни графики");
    }
    if (step_ >= GPU_STEP_COUNT) {
        if (!shotsDone_) shotBefore(app);
        return;
    }
    const GpuStep& s = GPU_STEPS[step_];
    if (!app.drawing()) return;
    if (!stepStarted_) {
        app.setQuality(s.quality);
        if (s.scale) {
            config::GraphicsSettings& g = app.settings().graphics;
            g.preset       = config::GraphicsPreset::Custom;
            g.renderScale  = s.scale;
            g.antiAliasing = s.aa;
        }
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
    if (app.vk().sceneOffscreen()) {
        std::snprintf(msg, sizeof(msg), "%s: сведение читает нынешнюю картинку сцены (%ux%u)",
                      s.name, app.vk().sceneExtent().width, app.vk().sceneExtent().height);
        check(r->compositeSceneGeneration() == app.vk().scene().generation(), msg);
    }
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
            for (; shot_ < SHOT_STEP_COUNT; ++shot_) skip(SHOT_STEPS[shot_].name);
            shotsDone_ = true;
            return false;
        }
        gpuStep(app);
        return true;
    }
    if (!shotsDone_) {
        // Снимок умеет не всякая цепочка показа: без TRANSFER_SRC у её
        // картинок кадр не прочитать, и проверки пропускаются — но об
        // этом сказано, а не промолчано.
        if (!app.vk().frameShotSupported()) {
            group("полигон: картинка на экране — числами");
            for (; shot_ < SHOT_STEP_COUNT; ++shot_) {
                ++result_.skipped;
                say("    --   %s (цепочка показа не отдаёт кадр)", SHOT_STEPS[shot_].name);
            }
            shotsDone_ = true;
            return false;
        }
        if (shotAfter(app)) return true;
        shotsDone_ = true;
        // Экран возвращается к тому, с чем полигон живёт дальше.
        app.setQuality(app.options().quality);
        return false;
    }
    return false;
}

} // namespace polygon
