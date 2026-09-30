/**
 * @file gallery.h
 * @brief Полигон: галерея виджетов со своей темой.
 *
 * Каркас интерфейса у движка — контекст (ui/ui_context.h) с
 * примитивами, текстом, обрезкой и нажатиями, и рисовальщик
 * (ui/ui_renderer.h). Темы, экранов и HUD у движка нет: это дело
 * потребителя. Галерея показывает всё, что каркас умеет, в теме
 * полигона — не в теме VoxelRPG: кнопки, переключатель, полосу,
 * кольца, текст с переносом и список под обрезкой. Нажатие проверяется
 * тем же путём, каким оно приходит с экрана.
 *
 * Строится кадр без Vulkan (build): так галерею проверяет и сценарий
 * без поверхности; flush — запись в кадр, когда поверхность есть.
 */
#pragma once
#include "core/types.h"
#include "ui/ui_context.h"
#include "ui/ui_renderer.h"
#include <functional>
#include <string>
#include <vector>

namespace platform { class Assets; }
namespace vk { class Context; }

namespace polygon {

/// Тема полигона: свои цвета и размеры, не VoxelRPG.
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

/// Что показывает галерея: состояние виджетов и сведения о прогоне.
struct GalleryModel {
    u32  taps    = 0;       ///< сколько раз нажата кнопка
    bool toggle  = false;   ///< переключатель
    f32  level   = 0.35f;   ///< полоса, 0..1
    u32  scroll  = 0;       ///< первая строка списка
    std::string status;     ///< строка внизу: мир, такты, участники
    std::vector<std::string> rows;   ///< строки списка
};

class Gallery {
public:
    /// Рисовальщик — на устройстве; без него build() всё равно строит
    /// кадр (вершины и нажимаемые области), только не рисует.
    bool init(vk::Context& ctx, const platform::Assets* assets);
    void destroy();

    void setScreen(i32 w, i32 h);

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
};

} // namespace polygon
