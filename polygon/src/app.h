/**
 * @file app.h
 * @brief Полигон: приложение поверх платформы движка.
 *
 * Та же схема, что у Galdhold (platform/app.h): платформа крутит цикл и
 * зовёт frame(), приложение решает всё остальное. Одно приложение на
 * три режима:
 *
 *   * интерактивный — окно SDL3: клавиатура ведёт выбранного участника,
 *     мышь нажимает галерею; на телефоне (APK полигона) — касания:
 *     стик, взгляд пальцем и столбец кнопок;
 *   * автоматический с поверхностью без экрана (lavapipe в CI) — кадры
 *     рисуются настоящим Vulkan со слоем проверки, ведёт сценарий;
 *   * автоматический без поверхности — то же без рисования: проверки
 *     симуляции, звука, сохранения и галереи.
 *
 * Кто ведёт прогон, решает Script: у человека его нет. На телефоне
 * сценарий идёт при запуске (проверки автоматического режима на
 * настоящем GPU) и по кнопке MEASURE (замер, measure.h), а когда
 * кончается, полигон остаётся интерактивным.
 */
#pragma once
#include "body_layer.h"
#include "gallery.h"
#include "sim.h"
#include "sound.h"
#include "config/engine_settings.h"
#include "core/frame_pacer.h"
#include "platform/app.h"
#include "render/render_system.h"
#include "vk/vk_context.h"
#include <chrono>
#include <functional>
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
    /// После кадра: проверки. false — сценарий кончился.
    virtual bool after(PolygonApp& app, u32 frame) = 0;
    /// Итог одной строкой — в журнал и на экран, когда сценарий
    /// кончился.
    virtual std::string summary() const { return {}; }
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
    /// Управление касаниями: стик слева, взгляд пальцем справа, столбец
    /// кнопок (телефон; на компьютере — ключ --touch, мышью).
    bool      touchControls = false;
    /// Сценарий кончился — выйти (автоматический режим, замер с
    /// компьютера) или остаться интерактивным (телефон).
    bool      quitAfterScript = true;
    /// Без окна кадров нет: свёрнутый полигон на телефоне стоит и не
    /// тратит батарею. Без поверхности автоматический режим крутит
    /// кадры сам, ему это не нужно.
    bool      pauseWithoutWindow = false;
    /// Кадр идёт как у игры по умолчанию (config::framePacing с
    /// синхронизацией из умолчаний настроек). На телефоне — да: замер
    /// идёт при тех же частотах GPU, что у игры. На компьютере и без
    /// экрана — нет: FrameMode::Max, без ожидания и без предела.
    bool      gamePacing = false;
    /// Снимки показанного кадра для проверок (vk::Context::
    /// setFrameCapture): только пока идёт сценарий проверок —
    /// человеку и замеру достаётся та же цепочка показа, что у игры.
    bool      frameCapture = false;
    /// Каталог, куда проверки кладут снимки PNG (polygon --auto
    /// --shots КАТАЛОГ); пусто — не кладут.
    std::string shotsDir;
};

/// Как идёт кадр полигона. VsyncOn и VsyncOff — как у игры с
/// переключателем вертикальной синхронизации в том или ином положении
/// (config::framePacing, Р15); Max — только для замера: без
/// синхронизации и без предела, сколько выдаёт машина.
enum class FrameMode : u8 { VsyncOn = 0, VsyncOff, Max, Count };
/// Имя для таблиц журнала.
const char* frameModeName(FrameMode m);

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
    bool wantsFrames() const override {
        return !quit_ && (drawing() || !opt_.pauseWithoutWindow);
    }
    void frame() override;
    bool wantsQuit() const override { return quit_; }
    void shutdown() override;

    // ---- для сценариев ----
    void setScript(Script* s) { script_ = s; }
    /// Сценарий кончился и полигон отдан человеку (телефон): тут хост
    /// проверяет, что человеку досталось (polygon --auto --phone).
    std::function<void(PolygonApp&)> onScriptDone;
    i32  windowWidth() const  { return host_.window.width(); }
    i32  windowHeight() const { return host_.window.height(); }
    bool scripted() const { return script_ != nullptr; }
    void quit() { quit_ = true; }
    /// Замер (measure.h) — своим сценарием поверх интерактивного
    /// режима; кнопка MEASURE. Пока идёт другой сценарий — не начнётся.
    bool startMeasure();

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
    /// Уровень графики (Low/Medium/High) — пресет движка. Частота
    /// кадров — та, с которой полигон начинает (Options::gamePacing).
    void setQuality(config::QualityLevel q);
    /// Частота кадров — теми же путями, что у игры (main.cpp,
    /// applyFrameRate): режим показа, программный предел, просьба к
    /// экрану о частоте (90 и 120 без неё не бывает) и цель кадра.
    /// Возвращает, приняла ли платформа просьбу; false — и когда
    /// просить нечего.
    bool setFrameMode(FrameMode m);
    FrameMode frameMode() const { return frameMode_; }
    /// Как идёт кадр сейчас: цель, предел, просьба к экрану.
    const config::FramePacing& pacing() const { return pacing_; }
    /// Сколько кадр ждал программного предела, мс.
    f32  paceMs() const { return paceMs_; }
    /// Камера: над площадкой (обзор) или за участником `who`.
    void overviewCamera(const glm::vec3& eye, f32 yaw, f32 pitch);
    void followCamera(u32 who);

    /// Звук: движок с выводом платформы (интерактивно) или с выводом в
    /// память (сценарий). Возвращает, встал ли микшер.
    bool startSound(bool capture);
    void stopSound();

    /// Небо: время суток (0 — полночь, 0.5 — полдень) и доля туч.
    void setSky(f32 timeOfDay, f32 cloud);

    /// Управление касаниями вкл/выкл (сценарий проверяет его на
    /// компьютере без экрана).
    void setTouchControls(bool on);
    /// Команда выбранному участнику по вводу этого кадра: стик или
    /// стики геймпада, взгляд, прыжок, правка по лучу из камеры.
    /// Одноразовые нажатия при этом гасятся.
    BodyCommand inputCommand();
    /// Кнопки управления, нажатые с прошлого кадра: сохранить,
    /// загрузить, сменить участника, спрятать панель, замер.
    void handleControls();
    u32  controlled() const { return controlled_; }
    f32  lookYaw() const { return lookYaw_; }

    /// Строка над состоянием: итог проверок или ход замера.
    void setNotice(std::string s) { notice_ = std::move(s); }
    const std::string& notice() const { return notice_; }
    /// Время последнего кадра — замеру (развёртке проходов).
    f32  frameDt() const { return lastDt_; }
    /// Журнал целиком — в буфер обмена (на телефоне — чтобы вставить
    /// отчёт куда угодно, не открывая файлов). Итог — и строкой на
    /// экране.
    bool copyJournal();
    /// Раскладка по окну и поверхности заново: размер окна —
    /// интерфейсу, буфер и доворот — камере.
    void relayout() { applyGeometry(); }

    std::string savePath() const { return opt_.dataDir + "/polygon.sav"; }

private:
    void applyGeometry();
    void buildStatus();
    void interactiveCommands();
    void finishScript();
    void toInteractive();
    void saveNow();
    void loadNow();

    platform::Host         host_;
    Options                opt_;
    Sim                    sim_;
    Gallery                gallery_;
    GalleryModel           model_;
    BodyLayer              layer_;
    config::EngineSettings settings_;
    vk::Context            vk_;
    std::unique_ptr<render::RenderSystem> render_;
    core::FramePacer       pacer_;
    f32                    paceMs_ = 0.f;
    FrameMode              frameMode_ = FrameMode::Max;
    config::FramePacing    pacing_{};
    /// О какой частоте экран уже попросили (-1 — ни о какой) и
    /// приняла ли платформа просьбу.
    f32                    askedHint_ = -1.f;
    bool                   hintTaken_ = false;
    CaptureOutput          capture_;
    Script*                script_ = nullptr;
    std::unique_ptr<Script> ownScript_;   ///< замер: его заводит само приложение
    std::string            notice_;

    platform::PadAxes axes_{};
    // Касания: стик (левая часть экрана) и взгляд (правая) — у каждого
    // свой палец; -1 — пальца нет.
    i32   stickId_ = -1, lookId_ = -1;
    /// Палец относительно центра кольца в миг касания: кольцо, отодвинутое
    /// от выреза (Gallery::stickCenterFor), не даёт рывка с места.
    f32   stickGrabX_ = 0.f, stickGrabY_ = 0.f;
    f32   lookX_ = 0.f, lookY_ = 0.f;
    bool  captureSound_ = false;
    f32   lastDt_ = 1.f / 60.f;
    bool  jumpHeld_ = false, sprintHeld_ = false, jumpTap_ = false;
    bool  wantBreak_ = false, wantPlace_ = false;
    u32   controlled_ = 0;
    f32   lookYaw_ = 3.14159265f, lookPitch_ = -0.35f;
    bool  follow_ = true;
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
