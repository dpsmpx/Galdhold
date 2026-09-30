/**
 * @file app.h
 * @brief Полигон: приложение поверх платформы движка.
 *
 * Та же схема, что у VoxelRPG (platform/app.h): платформа крутит цикл и
 * зовёт frame(), приложение решает всё остальное. Одно приложение на
 * три режима:
 *
 *   * интерактивный — окно SDL3: клавиатура ведёт выбранного участника,
 *     мышь нажимает галерею;
 *   * автоматический с поверхностью без экрана (lavapipe в CI) — кадры
 *     рисуются настоящим Vulkan со слоем проверки, ведёт сценарий;
 *   * автоматический без поверхности — то же без рисования: проверки
 *     симуляции, звука, сохранения и галереи.
 *
 * Кто ведёт прогон, решает Script: у человека его нет.
 */
#pragma once
#include "body_layer.h"
#include "gallery.h"
#include "sim.h"
#include "sound.h"
#include "config/engine_settings.h"
#include "platform/app.h"
#include "render/render_system.h"
#include "vk/vk_context.h"
#include <chrono>
#include <memory>
#include <string>

namespace polygon {

class PolygonApp;

/// Сценарий: ведёт прогон вместо человека.
class Script {
public:
    virtual ~Script() = default;
    /// Перед тактами кадра `frame`: команды участникам, смена мира.
    virtual void before(PolygonApp& app, u32 frame) = 0;
    /// После кадра: проверки. false — сценарий кончился, пора выходить.
    virtual bool after(PolygonApp& app, u32 frame) = 0;
};

struct Options {
    WorldKind world = WorldKind::Course;
    u64       seed = 1;
    i32       viewDistance = 4;
    /// Автоматический прогон: шаг кадра ровно такт, без часов стены —
    /// один и тот же результат на каждом запуске.
    bool      fixedStep = false;
    config::QualityLevel quality = config::QualityLevel::Medium;
    /// Каталог данных: сохранение полигона.
    std::string dataDir = ".";
};

class PolygonApp final : public platform::App {
public:
    PolygonApp(platform::Host host, Options o);
    ~PolygonApp() override;

    // ---- platform::App ----
    void onWindowInit() override;
    void onWindowTerm() override;
    void onWindowResized() override;
    void onFocus(bool gained) override { focused_ = gained; }
    void onLowMemory() override {}
    bool acceptsInput() const override { return true; }
    void onTouch(const platform::TouchEvent& e) override;
    void onPadAxes(const platform::PadAxes& a) override { axes_ = a; }
    bool onKey(platform::Key k, bool down) override;
    bool wantsFrames() const override { return !quit_; }
    void frame() override;
    bool wantsQuit() const override { return quit_; }
    void shutdown() override;

    // ---- для сценариев ----
    void setScript(Script* s) { script_ = s; }
    void quit() { quit_ = true; }

    Sim&           sim()     { return sim_; }
    Gallery&       gallery() { return gallery_; }
    GalleryModel&  model()   { return model_; }
    BodyLayer&     layer()   { return layer_; }
    vk::Context&   vk()      { return vk_; }
    CaptureOutput& capture() { return capture_; }
    render::RenderSystem* render() { return render_.get(); }
    config::EngineSettings& settings() { return settings_; }
    const Options& options() const { return opt_; }

    /// Кадры рисуются: окно есть, Vulkan и рендер встали.
    bool drawing() const { return render_ != nullptr; }
    u64  framesDrawn() const { return framesDrawn_; }
    u32  galleryDrawCalls() const { return galleryCalls_; }

    /// Новый мир для обоих участников; рендер забывает прежние меши.
    void restartWorld(WorldKind k, u64 seed);
    /// Уровень графики (Low/Medium/High) — пресет движка.
    void setQuality(config::QualityLevel q);
    /// Камера: над площадкой (обзор) или за участником `who`.
    void overviewCamera(const glm::vec3& eye, f32 yaw, f32 pitch);
    void followCamera(u32 who);

    /// Звук: движок с выводом платформы (интерактивно) или с выводом в
    /// память (сценарий). Возвращает, встал ли микшер.
    bool startSound(bool capture);

    std::string savePath() const { return opt_.dataDir + "/polygon.sav"; }

private:
    void buildStatus();
    void interactiveCommands();
    void applyGeometry();

    platform::Host         host_;
    Options                opt_;
    Sim                    sim_;
    Gallery                gallery_;
    GalleryModel           model_;
    BodyLayer              layer_;
    config::EngineSettings settings_;
    vk::Context            vk_;
    std::unique_ptr<render::RenderSystem> render_;
    CaptureOutput          capture_;
    Script*                script_ = nullptr;

    platform::PadAxes axes_{};
    bool  jumpHeld_ = false, sprintHeld_ = false;
    bool  wantBreak_ = false, wantPlace_ = false;
    u32   controlled_ = 0;
    f32   lookYaw_ = 3.14159265f, lookPitch_ = -0.35f;
    bool  follow_ = true;
    bool  showGallery_ = true;
    bool  focused_ = true;
    bool  quit_ = false;
    bool  soundUp_ = false;

    u32   frameIndex_ = 0;
    u64   framesDrawn_ = 0;
    u32   galleryCalls_ = 0;
    f32   timeSec_ = 0.f;
    std::chrono::steady_clock::time_point last_ = std::chrono::steady_clock::now();
};

} // namespace polygon
