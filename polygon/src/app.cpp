/**
 * @file app.cpp
 * @brief Полигон: приложение поверх платформы движка.
 */
#include "app.h"
#include "build_stamp.h"
#include "measure.h"
#include "palette.h"
#include "savegame.h"
#include "audio/audio_engine.h"
#include "core/clipboard.h"
#include "core/log.h"
#include "physics/raycast.h"
#include "world/day_cycle.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace polygon {

namespace {
constexpr f32 TICK = 1.f / 60.f;
}

PolygonApp::PolygonApp(platform::Host host, Options o)
    : host_(host), opt_(std::move(o)) {
    installSounds();
    setQuality(opt_.quality);
    sim_.onForget = [this](world::ChunkCoord c) {
        if (render_) render_->forgetChunk(c);
    };
    sim_.start(opt_.world, opt_.seed, opt_.viewDistance);
    layer_.attach(&sim_);
    gallery_.onClick = [this]() {
        if (soundUp_) audio::engine().play(SOUND_CLICK);
    };
    for (u32 i = 0; i < 24; ++i) {
        char row[40];
        std::snprintf(row, sizeof(row), "row %02u: engine only", i);
        model_.rows.push_back(row);
    }
    model_.touchControls = opt_.touchControls;
}

PolygonApp::~PolygonApp() = default;

void PolygonApp::setQuality(config::QualityLevel q) {
    auto& g = settings_.graphics;
    config::applyQualityLevel(g, q);
    g.preset = (config::GraphicsPreset)((u8)q + (u8)config::GraphicsPreset::Low);
    // Полигон меряет цену настроек: автонастройка снижала бы как раз то,
    // что меряется, и замер говорил бы не о том уровне.
    g.autoTune = false;
    g.tuneDepth = 0;
    // Без ожидания экрана и без предела: поверхности без экрана ждать
    // нечего, а окну на компьютере незачем. Телефон — как игра.
    opt_.quality = q;
    setFrameMode(!opt_.gamePacing             ? FrameMode::Max
                 : config::GraphicsSettings{}.vsync ? FrameMode::VsyncOn
                                                    : FrameMode::VsyncOff);
}

const char* frameModeName(FrameMode m) {
    switch (m) {
        case FrameMode::VsyncOn:  return "vsync_on";
        case FrameMode::VsyncOff: return "vsync_off";
        case FrameMode::Max:      return "max";
        default:                  return "?";
    }
}

bool PolygonApp::setFrameMode(FrameMode m) {
    frameMode_ = m;
    const f32 refresh = host_.window.refreshRate();
    config::FramePacing p = config::framePacing(m == FrameMode::VsyncOn, refresh);
    if (m == FrameMode::Max) {
        // Без предела, а экран — о наибольшей частоте: иначе телефон
        // отдал бы 60 Гц, и MAILBOX выбрасывал бы всё сверх них.
        p.capFps = 0;
        p.hintHz = config::framePacing(true, refresh).hintHz;
    }
    pacing_ = p;
    settings_.graphics.vsync = p.vsync;
    vk_.setVsync(p.vsync, m == FrameMode::Max);
    pacer_.setCap(p.capFps);
    // Окна ещё нет (конструктор) — попросим, когда появится
    // (onWindowInit). Просим, только когда частота другая: замер
    // ставит уровень графики на каждом отрезке.
    if (!render_) return false;
    render_->setTargetFps(p.targetFps);
    const f32 hint = p.hintHz;
    if (hint == askedHint_) return hintTaken_;
    askedHint_ = hint;
    hintTaken_ = host_.window.requestFrameRate(hint);
    if (hint > 0.f) LOGI("полигон: просьба к экрану о %.0f Гц — %s", (double)hint,
                         hintTaken_ ? "принята" : "не принята");
    return hintTaken_;
}

// ============================================================
// Окно
// ============================================================

void PolygonApp::onWindowInit() {
    vk_.setVsync(pacing_.vsync, frameMode_ == FrameMode::Max);
    vk_.setFrameCapture(opt_.frameCapture);
    if (!vk_.init(host_.window)) {
        LOGE("полигон: Vulkan не встал");
        quit_ = true;
        return;
    }
    render_ = std::make_unique<render::RenderSystem>();
    if (!render_->init(vk_, &host_.assets, settings_, &layer_)) {
        LOGE("полигон: рендер не встал");
        render_.reset();
        quit_ = true;
        return;
    }
    // Полигон меряет цену настроек: страж 30 кадров (Р15) снижал бы
    // как раз то, что меряется, — на lavapipe кадр реже 30 всегда.
    render_->setFrameFloor(false);
    if (!gallery_.init(vk_, &host_.assets)) {
        quit_ = true;
        return;
    }
    render_->setOverlay([this](vk::Context& c) -> u32 {
        galleryCalls_ = gallery_.flush(c);
        return galleryCalls_;
    });
    // Окно есть — теперь и просьба к экрану о частоте: новому окну
    // заново.
    askedHint_ = -1.f;
    setFrameMode(frameMode_);
    applyGeometry();
    auto& cam = render_->camera();
    cam.setFog(90.f, 220.f);
    setSky(0.35f, 0.f);
    cam.setWorldSeed(sim_.seed());
    cam.setFirstPerson(false);
    cam.setThirdPersonDistance(6.f);
    cam.setThirdPersonHeight(1.6f);
    LOGI("полигон: окно %dx%d, Vulkan и рендер готовы", host_.window.width(), host_.window.height());
}

void PolygonApp::applyGeometry() {
    if (!render_) return;
    const VkExtent2D fb = vk_.extent();
    if (fb.width == 0 || fb.height == 0) return;
    // Как у игры (Engine::applySurfaceGeometry): соотношение и размер
    // кадра — у буфера кадра; касания и раскладка интерфейса — в
    // размере окна; доворот, обещанный композитору, делаем сами — и в
    // проекции, и в интерфейсе.
    auto& cam = render_->camera();
    cam.setAspect((f32)fb.width / (f32)fb.height);
    cam.setViewport(fb.width, fb.height);
    cam.setSurfaceRotation(vk_.surfaceRotationDegrees());
    const i32 ww = host_.window.width(), wh = host_.window.height();
    gallery_.setScreen(ww > 0 ? ww : (i32)fb.width, wh > 0 ? wh : (i32)fb.height);
    gallery_.setSurfaceRotation(vk_.surfaceRotationDegrees());
    LOGI("полигон: окно %dx%d, буфер %ux%u, доворот %u", ww, wh, fb.width, fb.height,
         vk_.surfaceRotationDegrees());
}

void PolygonApp::setSky(f32 timeOfDay, f32 cloud) {
    if (!render_) return;
    world::DayCycle day;
    day.reset(timeOfDay);
    auto& cam = render_->camera();
    cam.setSunDir(day.sunDirection());
    cam.setSky(day.skyColor(), day.skyLight(), day.timeOfDay());
    cam.setWeather(cloud, 0.f, 0.f, 0.f, glm::vec2(0.f));
}

void PolygonApp::onWindowResized() {
    if (!render_) return;
    vk_.onWindowChanged((u32)std::max(0, host_.window.width()),
                        (u32)std::max(0, host_.window.height()));
    applyGeometry();
}

void PolygonApp::onWindowTerm() {
    // Замер без окна продолжать нечем, а новому рендеру после
    // возвращения развёртку никто не запускал: обрываем и возвращаем
    // полигон человеку.
    if (ownScript_) {
        LOGI("полигон: замер прерван — окно ушло");
        setNotice("measure stopped");
        script_ = nullptr;
        ownScript_.reset();
        toInteractive();
        copyJournal();
    }
    if (!render_) return;
    vk_.waitIdle();
    render_->setOverlay(nullptr);
    render_->shutdown();
    render_.reset();
    gallery_.destroy();
    vk_.shutdown();
}

void PolygonApp::shutdown() {
    // Выход — не сворачивание: восстанавливать после замера нечего.
    if (ownScript_) {
        script_ = nullptr;
        ownScript_.reset();
    }
    onWindowTerm();
    stopSound();
    sim_.stop();
}

bool PolygonApp::startSound(bool capture) {
    if (soundUp_ && captureSound_ == capture) return true;
    stopSound();
    audio::engine().setOutput(capture ? (platform::AudioOutput*)&capture_ : &host_.audio);
    soundUp_ = audio::engine().init(48000);
    captureSound_ = capture;
    if (!soundUp_) audio::engine().setOutput(nullptr);
    return soundUp_;
}

void PolygonApp::stopSound() {
    if (!soundUp_) return;
    audio::engine().shutdown();
    audio::engine().setOutput(nullptr);
    soundUp_ = false;
}

// ============================================================
// Мир и камера
// ============================================================

void PolygonApp::restartWorld(WorldKind k, u64 seed) {
    if (render_) {
        vk_.waitIdle();
        for (const world::ChunkCoord& c : sim_.world().loadedCoords()) render_->forgetChunk(c);
        render_->invalidateLights();
    }
    sim_.start(k, seed, opt_.viewDistance);
    opt_.world = k;
    opt_.seed = seed;
    if (render_) render_->camera().setWorldSeed(seed);
}

void PolygonApp::overviewCamera(const glm::vec3& eye, f32 yaw, f32 pitch) {
    follow_ = false;
    if (render_) render_->camera().setDebugCamera(eye, yaw, pitch);
}

void PolygonApp::followCamera(u32 who) {
    follow_ = true;
    controlled_ = std::min<u32>(who, Sim::PARTICIPANTS - 1);
}

// ============================================================
// Ввод (интерактивный режим)
// ============================================================

void PolygonApp::setTouchControls(bool on) {
    opt_.touchControls = on;
    model_.touchControls = on;
    stickId_ = lookId_ = -1;
    model_.stickOn = false;
}

void PolygonApp::onTouch(const platform::TouchEvent& e) {
    using platform::TouchPhase;
    const int phase = e.phase == TouchPhase::Down ? 0
                    : e.phase == TouchPhase::Up || e.phase == TouchPhase::Cancel ? 1 : 2;
    // Кнопки — первыми: палец на кнопке не водит ни стик, ни взгляд.
    // Жест, отнятый системой, — не нажатие: палец «отпускается» вдали
    // от всех кнопок.
    const bool cancel = e.phase == TouchPhase::Cancel;
    const bool ui = gallery_.touch(e.pointerId, cancel ? -1e6f : e.x, cancel ? -1e6f : e.y, phase);
    if (!opt_.touchControls) return;

    if (e.phase == TouchPhase::Cancel) {
        stickId_ = lookId_ = -1;
        model_.stickOn = false;
        return;
    }
    if (phase == 0) {
        if (ui) return;
        // Левая половина экрана (правее панели виджетов, если она
        // видна) — стик, правая — взгляд.
        const bool left = e.x < (f32)gallery_.screenW() * 0.5f;
        if (left && stickId_ < 0 && e.x > gallery_.panelRight()) {
            stickId_ = e.pointerId;
            model_.stickOn = true;
            gallery_.stickCenterFor(e.x, e.y, model_.stickX, model_.stickY);
            model_.knobX = model_.stickX;
            model_.knobY = model_.stickY;
            stickGrabX_ = e.x - model_.stickX;
            stickGrabY_ = e.y - model_.stickY;
        } else if (!left && lookId_ < 0) {
            lookId_ = e.pointerId;
            lookX_ = e.x;
            lookY_ = e.y;
        }
        return;
    }
    if (e.pointerId == stickId_) {
        if (phase == 1) {
            stickId_ = -1;
            model_.stickOn = false;
            return;
        }
        // Ручка — под пальцем, но не дальше края стика.
        const f32 R = gallery_.stickRadius();
        glm::vec2 d{ e.x - stickGrabX_ - model_.stickX, e.y - stickGrabY_ - model_.stickY };
        const f32 len = glm::length(d);
        if (len > R) d *= R / len;
        model_.knobX = model_.stickX + d.x;
        model_.knobY = model_.stickY + d.y;
    } else if (e.pointerId == lookId_) {
        if (phase == 1) { lookId_ = -1; return; }
        // Взгляд — ведением пальца: полный оборот за две ширины экрана.
        const f32 perPx = 6.2832f / std::max(1.f, (f32)gallery_.screenW() * 2.f);
        lookYaw_  -= (e.x - lookX_) * perPx;
        lookPitch_ = std::clamp(lookPitch_ - (e.y - lookY_) * perPx, -1.3f, 0.6f);
        lookX_ = e.x;
        lookY_ = e.y;
    }
}

void PolygonApp::saveNow() {
    const auto st = saveSim(sim_, savePath());
    LOGI("полигон: сохранение %s — %s", savePath().c_str(), save::statusString(st));
    setNotice(st == save::SaveStatus::Ok ? "saved" : "save failed");
}

void PolygonApp::loadNow() {
    if (render_) {
        vk_.waitIdle();
        for (const world::ChunkCoord& c : sim_.world().loadedCoords()) render_->forgetChunk(c);
    }
    const auto st = loadSim(sim_, savePath(), opt_.viewDistance);
    LOGI("полигон: загрузка %s — %s", savePath().c_str(), save::statusString(st));
    setNotice(st == save::SaveStatus::Ok ? "loaded" : "load failed");
}

bool PolygonApp::onKey(platform::Key k, bool down) {
    using platform::Key;
    switch (k) {
        case Key::Back:
            // Замер можно оборвать, не закрывая полигон.
            if (down && ownScript_) {
                if (render_) render_->passSweep().stop();
                LOGI("полигон: замер прерван");
                setNotice("measure stopped");
                script_ = nullptr;
                ownScript_.reset();
                toInteractive();
                copyJournal();
                return true;
            }
            if (down) quit_ = true;
            return true;
        case Key::Start:     if (down) model_.showWidgets = !model_.showWidgets; return true;
        case Key::PadA:      jumpHeld_ = down; return true;
        case Key::PadThumbL: sprintHeld_ = down; return true;
        case Key::PadL1:     if (down) wantBreak_ = true; return true;
        case Key::PadR1:     if (down) wantPlace_ = true; return true;
        // Другой участник: оба управляются командами, клавиатура ведёт
        // одного, а второй идёт за ним.
        case Key::PadY:      if (down) controlled_ = (controlled_ + 1) % Sim::PARTICIPANTS; return true;
        case Key::PadX:      if (down) saveNow(); return true;
        case Key::PadB:      if (down) loadNow(); return true;
        default: return false;
    }
}

void PolygonApp::handleControls() {
    const u32 p = model_.pressed;
    model_.pressed = 0;
    if (!p) return;
    auto on = [&](Control c) { return (p & controlBit(c)) != 0; };
    // Прыжок и правки — в команду этого же кадра (inputCommand).
    if (on(Control::Jump))    jumpTap_ = true;
    if (on(Control::Break))   wantBreak_ = true;
    if (on(Control::Place))   wantPlace_ = true;
    if (on(Control::Swap))    controlled_ = (controlled_ + 1) % Sim::PARTICIPANTS;
    if (on(Control::Save))    saveNow();
    if (on(Control::Load))    loadNow();
    if (on(Control::Widgets)) model_.showWidgets = !model_.showWidgets;
    if (on(Control::Log))     copyJournal();
    if (on(Control::Measure)) startMeasure();
}

BodyCommand PolygonApp::inputCommand() {
    const f32 dt = TICK;
    lookYaw_   -= axes_.rx * 2.4f * dt * 4.f;
    lookPitch_  = std::clamp(lookPitch_ - axes_.ry * 1.6f * dt * 4.f, -1.3f, 0.6f);

    // Стик касаний — как левый стик геймпада: -1..1, Y вниз.
    glm::vec2 stick{ axes_.lx, axes_.ly };
    if (model_.stickOn) {
        const f32 R = gallery_.stickRadius();
        stick = { (model_.knobX - model_.stickX) / R, (model_.knobY - model_.stickY) / R };
    }

    const glm::vec2 fwd{ std::sin(lookYaw_), std::cos(lookYaw_) };
    const glm::vec2 right{ -std::cos(lookYaw_), std::sin(lookYaw_) };
    BodyCommand c;
    c.move   = fwd * -stick.y + right * stick.x;
    if (glm::dot(c.move, c.move) > 1.f) c.move = glm::normalize(c.move);
    c.yaw    = std::atan2(c.move.x, c.move.y);
    if (glm::dot(c.move, c.move) < 0.01f) c.yaw = sim_.bodies()[controlled_].yaw;
    c.jump   = jumpHeld_ || jumpTap_;
    // Стик до упора — бег.
    c.sprint = sprintHeld_ || glm::dot(stick, stick) > 0.9f;
    jumpTap_ = false;

    // Правка — по лучу из камеры.
    if ((wantBreak_ || wantPlace_) && render_) {
        const auto& cam = render_->camera();
        const physics::RayHit hit = physics::raycastVoxels(sim_.world(), cam.position(),
                                                           cam.forward(), 10.f);
        if (hit.hit) {
            c.edit  = wantBreak_ ? BodyCommand::Edit::Break : BodyCommand::Edit::Place;
            c.cell  = wantBreak_ ? hit.block : hit.block + hit.normal;
            c.block = palette().markRed + (u16)controlled_;
        }
    }
    wantBreak_ = wantPlace_ = false;
    return c;
}

void PolygonApp::interactiveCommands() {
    sim_.push(controlled_, inputCommand());

    // Второй идёт за первым — тоже командой.
    const u32 other = (controlled_ + 1) % Sim::PARTICIPANTS;
    const glm::vec3 a = sim_.position(controlled_), b = sim_.position(other);
    glm::vec2 d{ a.x - b.x, a.z - b.z };
    BodyCommand f;
    f.yaw = sim_.bodies()[other].yaw;
    if (glm::dot(d, d) > 9.f) {
        f.move = glm::normalize(d);
        f.yaw  = std::atan2(f.move.x, f.move.y);
    }
    sim_.push(other, f);
}

// ============================================================
// Сценарии
// ============================================================

bool PolygonApp::startMeasure() {
    if (script_) {
        LOGW("полигон: замер не начат — идёт другой сценарий");
        return false;
    }
    ownScript_ = std::make_unique<MeasureScript>();
    script_ = ownScript_.get();
    LOGI("полигон: замер начат, сборка %s", buildStamp());
    return true;
}

void PolygonApp::finishScript() {
    const std::string sum = script_ ? script_->summary() : std::string();
    script_ = nullptr;
    // Свой сценарий (замер) живёт до конца этой функции: здесь же может
    // начаться следующий, и его разбирать нельзя.
    const std::unique_ptr<Script> done = std::move(ownScript_);
    if (!sum.empty()) {
        LOGI("полигон: %s", sum.c_str());
        setNotice(sum);
    }
    if (opt_.quitAfterScript) {
        quit_ = true;
        return;
    }
    toInteractive();
    // Итог — сразу в буфер обмена: на телефоне журнал иначе лежит
    // файлом в каталоге данных, куда другим программам хода нет.
    copyJournal();
    if (onScriptDone) onScriptDone(*this);
}

void PolygonApp::toInteractive() {
    // Сценарий трогал мир, качество, небо, камеру и звук — вернуть
    // человеку то, с чего полигон начинается.
    opt_.fixedStep = false;
    // Снимки были нужны проверкам; цепочка — снова как у игры.
    opt_.frameCapture = false;
    vk_.setFrameCapture(false);
    last_ = std::chrono::steady_clock::now();
    setQuality(config::QualityLevel::Medium);
    restartWorld(WorldKind::Course, opt_.seed);
    setSky(0.35f, 0.f);
    followCamera(controlled_);
    model_.pressed = 0;
    if (soundUp_ && captureSound_) startSound(false);
}

bool PolygonApp::copyJournal() {
    const char* path = crash::logPath();
    const std::string text = sys::clipboardTextFromFile(path);
    const bool ok = !text.empty() && host_.services.copyToClipboard(text.c_str());
    LOGI("полигон: журнал (%s, %zu байт) в буфер обмена — %s", path, text.size(),
         ok ? "да" : "нет");
    const std::string was = notice_;
    const std::string tail = ok ? "journal copied" : "journal NOT copied";
    const usize cut = was.find("  |  journal");
    setNotice((cut == std::string::npos ? was : was.substr(0, cut)) +
              (was.empty() ? "" : "  |  ") + tail);
    return ok;
}

// ============================================================
// Кадр
// ============================================================

void PolygonApp::buildStatus() {
    char buf[160];
    const glm::vec3 a = sim_.position(0), b = sim_.position(1);
    std::snprintf(buf, sizeof(buf), "%s  tick %llu  red %.1f %.1f %.1f  blue %.1f %.1f %.1f  chunks %zu",
                  worldName(sim_.kind()), (unsigned long long)sim_.ticks(),
                  (double)a.x, (double)a.y, (double)a.z, (double)b.x, (double)b.y, (double)b.z,
                  sim_.world().loadedChunks());
    model_.status = notice_.empty() ? std::string(buf) : notice_ + "   " + buf;
}

void PolygonApp::frame() {
    f32 dt = TICK;
    if (!opt_.fixedStep) {
        const auto now = std::chrono::steady_clock::now();
        dt = std::clamp(std::chrono::duration<f32>(now - last_).count(), 0.f, 0.1f);
        last_ = now;
    }
    lastDt_ = dt;

    if (script_) {
        // Нажатое во время сценария не копится: сохранение посреди
        // проверок испортило бы их.
        model_.pressed = 0;
        script_->before(*this, frameIndex_);
    } else {
        handleControls();
        if (!script_) interactiveCommands();
    }

    sim_.advance(dt);
    sim_.stream(dt);
    timeSec_ += dt;

    if (soundUp_) {
        audio::AudioListener l;
        l.position = sim_.position(controlled_);
        audio::engine().update(dt, l);
    }

    buildStatus();
    // Вырез — каждый кадр, как у игры: поворот на 180° переносит его на
    // другую сторону без смены размера окна.
    gallery_.setSafeArea(host_.window.safeArea());
    gallery_.build(model_);

    if (render_) {
        auto& cam = render_->camera();
        if (follow_) {
            cam.setTargetPosition(sim_.smoothed(controlled_, sim_.alpha()));
            cam.setYawPitch(lookYaw_, lookPitch_);
            cam.followTarget(sim_.world(), cam.forward());
        }
        render_->prepareFrame(vk_, sim_.world(), sim_.registry(), timeSec_, dt, sim_.alpha());
        if (vk_.beginFrame()) {
            render_->render(vk_);
            vk_.endFrame();
            ++framesDrawn_;
        } else {
            vk_.onResize();
            applyGeometry();
        }
    }

    if (script_ && !script_->after(*this, frameIndex_)) finishScript();
    ++frameIndex_;
    // Программный предел частоты (30, 40, 45…), как в игре: кадр
    // ждёт своего срока, а не экрана.
    paceMs_ = pacer_.wait();
}

} // namespace polygon
