/**
 * @file touch_layout.h
 * @brief Круглые кнопки: переходник к общей раскладке экрана.
 */
#pragma once
#include "../core/types.h"
#include "../ui/hud_layout.h"
#include "touch.h"
#include <glm/glm.hpp>
#include <span>

namespace input {

/// Сами числа живут в ui/hud_layout.h — там же, где HUD.
///
/// Раньше раскладка была разрезана надвое: прямоугольники интерфейса
/// в одном файле, круги управления в другом. Каждая сторона знала
/// только свои числа, и наложения обнаруживались только на устройстве:
/// «CAM» приходилась ровно на «ATT», «JMP» целиком пряталась под
/// правым нижним углом HUD. Согласовывать два набора глазами —
/// работа, которой не должно быть.
using ui::PadAnchor;
using ui::PadDef;
using ui::PAD_BUTTONS;

constexpr u32 DEFAULT_BUTTON_COUNT = ui::PAD_BUTTON_COUNT;

/// Центр кнопки в точках экрана.
inline glm::vec2 buttonCenterPx(const ui::HudLayout& L, u32 i) {
    const auto c = L.padButton(i);
    return { c.cx, c.cy };
}

inline f32 buttonRadiusPx(const ui::HudLayout& L, u32 i) {
    return L.padButton(i).r;
}

inline const char* buttonLabel(u32 i) {
    return PAD_BUTTONS[i < DEFAULT_BUTTON_COUNT ? i : 0].label;
}

/// То же в NDC — TouchInput хранит центры именно так: пользовательские
/// сдвиги и зеркальная раскладка для левшей работают в NDC.
///
/// Центр — ДО зеркала: TouchInput отражает кнопки сам, по тому же
/// тумблеру, и хранит раскладку необращённой (так её можно
/// переключить на лету, не пересоздавая кнопки, — с вырезом вместе с
/// placeButtons: место до зеркала у правши и левши разное). Отражённая
/// раскладка здесь возвращается к обычной — иначе кнопка отражалась бы
/// дважды и оказывалась на исходной стороне, а не рядом со столбцом.
inline glm::vec2 buttonCenterNdc(const ui::HudLayout& L, u32 i) {
    const glm::vec2 px = buttonCenterPx(L, i);
    const f32 w = L.width(), h = L.height();
    const f32 x = px.x / w * 2.f - 1.f;
    return { L.mirrored() ? -x : x,
             -(px.y / h * 2.f - 1.f) };
}

/// Штатные места и радиусы кнопок — заново из раскладки: звать при
/// каждой её пересборке (вырез, поворот на 180°, левша, масштаб). Место
/// до зеркала у правши и левши при вырезе с одной стороны разное, и
/// центры, посчитанные один раз при запуске, после поворота или смены
/// руки клали кнопки под камеру. ids — номера кнопок по слотам
/// раскладки (0 — кнопки нет); сдвиги и размеры игрока остаются.
inline void placeButtons(TouchInput& t, const ui::HudLayout& L, std::span<const u32> ids) {
    for (u32 slot = 0; slot < (u32)ids.size() && slot < DEFAULT_BUTTON_COUNT; ++slot)
        if (ids[slot]) t.setButtonPlace(ids[slot], buttonCenterNdc(L, slot), buttonRadiusPx(L, slot));
}

} // namespace input
