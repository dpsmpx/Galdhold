/**
 * @file gallery.h
 * @brief Полигон: галерея виджетов со своей темой.
 *
 * Каркас интерфейса у движка — контекст (ui/ui_context.h) с
 * примитивами, текстом, обрезкой и нажатиями, и рисовальщик
 * (ui/ui_renderer.h). Темы, экранов и HUD у движка нет: это дело
 * потребителя. Галерея показывает всё, что каркас умеет, в теме
 * полигона — не в теме Galdhold: кнопки, переключатель, полосу,
 * кольца, текст с переносом и список под обрезкой. Нажатие проверяется
 * тем же путём, каким оно приходит с экрана.
 *
 * Строится кадр без Vulkan (build): так галерею проверяет и сценарий
 * без поверхности; flush — запись в кадр, когда поверхность есть.
 *
 * На телефоне тот же каркас несёт и управление касаниями: столбец
 * кнопок справа и стик под пальцем слева. Это не HUD игры, а самое
 * простое, чем можно водить тело полигона без клавиатуры.
 *
 * Окно полигона, как и игры, заходит под вырез камеры (EngineActivity,
 * targetSdk 36): панель, столбец кнопок, строка состояния и кольцо
 * стика отступают от него, как HUD игры (ui::HudLayout). Руки у
 * полигона одной стороны — столбец всегда справа, стик слева, —
 * поэтому отступы физические, без перестановки у левши.
 */
#pragma once
#include "core/types.h"
#include "ui/ui_context.h"
#include "ui/ui_renderer.h"
#include <functional>
#include <string>
#include <vector>

namespace platform { class Assets; struct SafeArea; }
namespace vk { class Context; }

namespace polygon {

/// Тема полигона: свои цвета и размеры, не Galdhold.
struct Theme {
    ui::UiColor backdrop = ui::rgba(12, 24, 28, 200);
    ui::UiColor panel    = ui::rgba(20, 44, 52, 230);
    ui::UiColor accent   = ui::rgba(255, 140, 40, 255);
    ui::UiColor accentDim = ui::rgba(120, 72, 30, 255);
    ui::UiColor text     = ui::rgba(226, 240, 236, 255);
    ui::UiColor textDim  = ui::rgba(140, 170, 166, 255);
    ui::UiColor good     = ui::rgba(90, 210, 140, 255);
    ui::UiColor red      = ui::rgba(208, 64, 64, 255);
    ui::UiColor blue     = ui::rgba(63, 111, 216, 255);
    f32 padDp  = 10.f;
    f32 rowDp  = 40.f;
};

/// Кнопки управления касаниями — столбец справа, сверху вниз.
enum class Control : u8 {
    Jump, Break, Place, Swap, Save, Load, Log, Measure, Widgets, Count
};
constexpr u32 CONTROL_COUNT = (u32)Control::Count;
inline u32 controlBit(Control c) { return 1u << (u32)c; }

/// Что показывает галерея: состояние виджетов и сведения о прогоне.
struct GalleryModel {
    u32  taps    = 0;       ///< сколько раз нажата кнопка
    bool toggle  = false;   ///< переключатель
    f32  level   = 0.35f;   ///< полоса, 0..1
    u32  scroll  = 0;       ///< первая строка списка
    std::string status;     ///< строка внизу: мир, такты, участники
    std::vector<std::string> rows;   ///< строки списка

    /// Панель виджетов; прячет её кнопка PANEL (на клавиатуре — P).
    bool showWidgets = true;
    /// Управление касаниями: столбец кнопок справа, стик слева.
    bool touchControls = false;
    /// Нажатые с прошлого кадра кнопки управления (controlBit) —
    /// забирает приложение.
    u32  pressed = 0;
    /// Стик: где палец коснулся и где он сейчас, пиксели окна.
    bool stickOn = false;
    f32  stickX = 0.f, stickY = 0.f, knobX = 0.f, knobY = 0.f;
};

class Gallery {
public:
    /// Рисовальщик — на устройстве; без него build() всё равно строит
    /// кадр (вершины и нажимаемые области), только не рисует.
    bool init(vk::Context& ctx, const platform::Assets* assets);
    void destroy();

    /// Размер окна — в нём приходят касания и в нём же считается
    /// раскладка.
    void setScreen(i32 w, i32 h);
    /// Вырез камеры (platform::Window::safeArea), пиксели окна. Читается
    /// каждый кадр: поворот на 180° переносит вырез на другую сторону
    /// без смены размера окна.
    void setSafeArea(const platform::SafeArea& sa);
    /// Доворот при выводе (vk::Context::surfaceRotationDegrees): его
    /// обещали композитору, и интерфейс поворачивается сам, как кадр.
    void setSurfaceRotation(u32 degrees) { renderer_.setSurfaceRotation(degrees); }

    /// Построить кадр интерфейса по модели. Нажатия, пришедшие между
    /// кадрами, уже меняют модель — их зовёт onTap.
    void build(GalleryModel& m);
    /// Записать построенное в кадр; число вызовов рисования.
    u32 flush(vk::Context& ctx);

    /// Касание экрана: 0 — вниз, 1 — вверх, 2 — движение.
    bool touch(i32 id, f32 x, f32 y, int phase) { return ui_.handleTouch(id, x, y, phase); }

    /// Нажата кнопка галереи — звук щелчка и прочее у того, кто слушает.
    std::function<void()> onClick;

    /// Где кнопка и переключатель на этом кадре — сценарий нажимает
    /// ровно туда.
    ui::Rect buttonRect() const { return button_; }
    ui::Rect toggleRect() const { return toggle_; }
    /// Кнопка управления касаниями на этом кадре; пустая — столбца нет.
    ui::Rect controlRect(Control c) const { return controls_[(u32)c]; }
    /// Радиус стика в пикселях: палец дальше — стик до упора.
    f32 stickRadius() const { return ui_.dp(56.f); }
    /// Правый край панели виджетов: касание левее — не стик. 0 —
    /// панель спрятана: стик заводится от самого края экрана, и у
    /// выреза тоже (палец ложится у края), а кольцо отодвигает
    /// stickCenterFor.
    f32 panelRight() const { return panelRight_; }
    i32 screenW() const { return w_; }
    i32 screenH() const { return h_; }
    /// Края области вне выреза, пиксели окна.
    f32 safeLeft() const   { return safeL_; }
    f32 safeTop() const    { return safeT_; }
    f32 safeRight() const  { return (f32)w_ - safeR_; }
    f32 safeBottom() const { return (f32)h_ - safeB_; }
    /// Куда встанет центр кольца стика, если палец коснулся (x, y):
    /// под пальцем — или ближе всего к нему, но так, чтобы кольцо
    /// целиком лежало в области вне выреза (и не уходило за край
    /// экрана). Игра так же отодвигает кольцо от выреза и от пояса
    /// (TouchInput::joystickCenterFor).
    void stickCenterFor(f32 x, f32 y, f32& cx, f32& cy) const;
    /// Строка состояния на этом кадре: где начинается её текст.
    f32 statusTextX() const { return statusX_; }

    const ui::UiRenderer& renderer() const { return renderer_; }
    ui::UiContext&        context()        { return ui_; }
    const Theme&          theme() const    { return theme_; }

private:
    ui::UiRenderer renderer_;
    ui::UiContext  ui_;
    Theme          theme_;
    i32            w_ = 1280, h_ = 720;
    bool           ready_ = false;
    ui::Rect       button_{}, toggle_{};
    ui::Rect       controls_[CONTROL_COUNT]{};
    f32            panelRight_ = 0.f;
    f32            statusX_ = 0.f;
    f32            safeL_ = 0.f, safeT_ = 0.f, safeR_ = 0.f, safeB_ = 0.f;

    void buildControls(GalleryModel& m);
};

} // namespace polygon
