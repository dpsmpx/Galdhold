/**
 * @file app.cpp
 * @brief Полигон: приложение поверх платформы движка.
 */
#include "app.h"
#include "palette.h"
#include "savegame.h"
#include "audio/audio_engine.h"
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
}

PolygonApp::~PolygonApp() = default;

void PolygonApp::setQuality(config::QualityLevel q) {
    auto& g = settings_.graphics;
    config::applyQualityLevel(g, q);
    g.preset = (config::GraphicsPreset)((u8)q + (u8)config::GraphicsPreset::Low);
    // Кадры идут без ожидания экрана: поверхности без экрана ждать
    // нечего, а окну полигона незачем.
    g.frameRate = config::FrameRate::Unlimited;
    opt_.quality = q;
}

// ============================================================
// Окно
// ============================================================

void PolygonApp::onWindowInit() {
    vk_.setVsync(false);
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
    if (!gallery_.init(vk_, &host_.assets)) {
        quit_ = true;
        return;
    }
    render_->setOverlay([this](vk::Context& c) -> u32 {
        if (!showGallery_) return 0u;
        galleryCalls_ = gallery_.flush(c);
        return galleryCalls_;
    });
    applyGeometry();
    world::DayCycle day;
    day.reset(0.35f);
    auto& cam = render_->camera();
    cam.setFog(90.f, 220.f);
    cam.setSunDir(day.sunDirection());
    cam.setSky(day.skyColor(), day.skyLight(), day.timeOfDay());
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
    auto& cam = render_->camera();
    cam.setAspect((f32)fb.width / (f32)fb.height);
    cam.setViewport(fb.width, fb.height);
    cam.setSurfaceRotation(vk_.surfaceRotationDegrees());
    gallery_.setScreen((i32)fb.width, (i32)fb.height);
}

void PolygonApp::onWindowResized() {
    if (!render_) return;
    vk_.onResize();
    applyGeometry();
}

void PolygonApp::onWindowTerm() {
    if (!render_) return;
    vk_.waitIdle();
    render_->setOverlay(nullptr);
    render_->shutdown();
    render_.reset();
    gallery_.destroy();
    vk_.shutdown();
}

void PolygonApp::shutdown() {
    onWindowTerm();
    if (soundUp_) {
        audio::engine().shutdown();
        audio::engine().setOutput(nullptr);
        soundUp_ = false;
    }
    sim_.stop();
}

bool PolygonApp::startSound(bool capture) {
    if (soundUp_) return true;
    audio::engine().setOutput(capture ? (platform::AudioOutput*)&capture_ : &host_.audio);
    soundUp_ = audio::engine().init(48000);
    if (!soundUp_) audio::engine().setOutput(nullptr);
    return soundUp_;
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

void PolygonApp::onTouch(const platform::TouchEvent& e) {
    const int phase = e.phase == platform::TouchPhase::Down ? 0
                    : e.phase == platform::TouchPhase::Up   ? 1 : 2;
    if (showGallery_) gallery_.touch(e.pointerId, e.x, e.y, phase);
}

bool PolygonApp::onKey(platform::Key k, bool down) {
    using platform::Key;
    switch (k) {
        case Key::Back:      if (down) quit_ = true; return true;
        case Key::Start:     if (down) showGallery_ = !showGallery_; return true;
        case Key::PadA:      jumpHeld_ = down; return true;
        case Key::PadThumbL: sprintHeld_ = down; return true;
        case Key::PadL1:     if (down) wantBreak_ = true; return true;
        case Key::PadR1:     if (down) wantPlace_ = true; return true;
        // Другой участник: оба управляются командами, клавиатура ведёт
        // одного, а второй идёт за ним.
        case Key::PadY:      if (down) controlled_ = (controlled_ + 1) % Sim::PARTICIPANTS; return true;
        case Key::PadX:
            if (down) {
                const auto st = saveSim(sim_, savePath());
                LOGI("полигон: сохранение %s — %s", savePath().c_str(), save::statusString(st));
            }
            return true;
        case Key::PadB:
            if (down) {
                if (render_) {
                    vk_.waitIdle();
                    for (const world::ChunkCoord& c : sim_.world().loadedCoords())
                        render_->forgetChunk(c);
                }
                const auto st = loadSim(sim_, savePath(), opt_.viewDistance);
                LOGI("полигон: загрузка %s — %s", savePath().c_str(), save::statusString(st));
            }
            return true;
        default: return false;
    }
}

void PolygonApp::interactiveCommands() {
    const f32 dt = TICK;
    lookYaw_   -= axes_.rx * 2.4f * dt * 4.f;
    lookPitch_  = std::clamp(lookPitch_ - axes_.ry * 1.6f * dt * 4.f, -1.3f, 0.6f);

    const glm::vec2 fwd{ std::sin(lookYaw_), std::cos(lookYaw_) };
    const glm::vec2 right{ -std::cos(lookYaw_), std::sin(lookYaw_) };
    BodyCommand c;
    c.move   = fwd * -axes_.ly + right * axes_.lx;
    c.yaw    = std::atan2(c.move.x, c.move.y);
    if (glm::dot(c.move, c.move) < 0.01f) c.yaw = sim_.bodies()[controlled_].yaw;
    c.jump   = jumpHeld_;
    c.sprint = sprintHeld_;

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
    sim_.push(controlled_, c);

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
// Кадр
// ============================================================

void PolygonApp::buildStatus() {
    char buf[160];
    const glm::vec3 a = sim_.position(0), b = sim_.position(1);
    std::snprintf(buf, sizeof(buf), "%s  tick %llu  red %.1f %.1f %.1f  blue %.1f %.1f %.1f  chunks %zu",
                  worldName(sim_.kind()), (unsigned long long)sim_.ticks(),
                  (double)a.x, (double)a.y, (double)a.z, (double)b.x, (double)b.y, (double)b.z,
                  sim_.world().loadedChunks());
    model_.status = buf;
}

void PolygonApp::frame() {
    f32 dt = TICK;
    if (!opt_.fixedStep) {
        const auto now = std::chrono::steady_clock::now();
        dt = std::clamp(std::chrono::duration<f32>(now - last_).count(), 0.f, 0.1f);
        last_ = now;
    }

    if (script_) script_->before(*this, frameIndex_);
    else         interactiveCommands();

    sim_.advance(dt);
    sim_.stream(dt);
    timeSec_ += dt;

    if (soundUp_) {
        audio::AudioListener l;
        l.position = sim_.position(controlled_);
        audio::engine().update(dt, l);
    }

    buildStatus();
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

    if (script_ && !script_->after(*this, frameIndex_)) quit_ = true;
    ++frameIndex_;
}

} // namespace polygon
