/**
 * @file bindings.h
 * @brief Управление: какие клавиши и кнопки геймпада что делают (К5, W4).
 *
 * Действия игры и их привязки: по умолчанию — те же клавиши, что были
 * зашиты в платформе (WASD, Space, F, E, Q, Z, C, R, Ctrl, Shift, P),
 * и те же кнопки геймпада; вид камеры — F5 (решение автора 13 октября
 * 2026). Игрок переназначает их на экране
 * «Клавиши и кнопки»; в settings.cfg пишутся только отличия от
 * умолчаний (config::Settings::inputBinds).
 *
 * Кнопки мыши — у каждого действия своя рядом с клавишей (решение
 * автора 13 октября 2026): по умолчанию левая — удар (по блоку под
 * прицелом — добыча), правая — защита, как было зашито в W3.
 *
 * Финишер — средняя кнопка мыши и R3, клавиши по умолчанию нет (решение
 * автора 19 октября 2026): до того он был только экранной кнопкой. У
 * действия без клавиши она KeyCode::Unknown, в settings.cfg — «None».
 *
 * Не переназначаются: Esc — «назад», F3 — окно отладки, F11 — полный
 * экран; стики и Start/Back геймпада; колесо мыши (пояс, списки, с
 * левым Alt — дальность камеры).
 */
#pragma once
#include "../core/types.h"
#include "../platform/input.h"
#include <array>

namespace config { struct Settings; }

namespace controls {

/// Что игрок делает клавишей или кнопкой.
enum class Action : u8 {
    MoveForward, MoveBack, MoveLeft, MoveRight,
    LookUp, LookDown, LookLeft, LookRight,
    Jump, Attack, Block, Break, Place, Interact, UseItem, Dash, Finisher, Sprint,
    Inventory, Quests, Pause, CameraView,
    /// Карта крупно и свободный курсор (ROADMAP 3.3.9): карта — экран,
    /// курсор — пока держат: камера стоит, мышью наводят на метки
    /// миникарты и жмут их.
    Map, FreeCursor,
    Hotbar1, Hotbar2, Hotbar3, Hotbar4, Hotbar5, Hotbar6, Hotbar7, Hotbar8, Hotbar9,
    Count
};
constexpr u32 ACTION_COUNT = (u32)Action::Count;

/// Имя действия в файле настроек: «move_forward», «jump».
const char* actionId(Action a);
/// Название для игрока — английская строка словаря (cfg::tr).
const char* actionTitle(Action a);
/// Можно ли повесить действие на кнопку геймпада: движение и взгляд —
/// на стиках, экраны и пояс — на клавиатуре и в меню.
bool padBindable(Action a);

/// Кнопка геймпада, на которую можно повесить действие. Start и Back
/// закреплены (пауза и «назад»).
bool padButton(platform::Key k);
/// Имя кнопки геймпада в файле настроек: «PadA», «PadL1»; nullptr — не
/// кнопка геймпада.
const char* padName(platform::Key k);
bool padByName(const char* name, platform::Key& out);

/// Клавиши, закреплённые за игрой: их не переназначить.
bool reservedKey(platform::KeyCode k);

/// Можно ли повесить действие на кнопку мыши: взгляд — у самой мыши.
bool mouseBindable(Action a);
/// Имя кнопки мыши в файле настроек: «MouseLeft», «Mouse4».
const char* mouseName(platform::MouseButton b);
bool mouseByName(const char* name, platform::MouseButton& out);

/// Полная раскладка: клавиша и кнопка на каждое действие.
struct Bindings {
    std::array<platform::KeyCode, ACTION_COUNT> key{};
    std::array<bool, ACTION_COUNT> hasPad{};
    std::array<platform::Key, ACTION_COUNT> pad{};
    std::array<bool, ACTION_COUNT> hasMouse{};
    std::array<platform::MouseButton, ACTION_COUNT> mouse{};

    /// Раскладка по умолчанию.
    static Bindings defaults();
    /// Умолчания с отличиями из настроек поверх; неизвестные имена и
    /// значения пропускаются.
    static Bindings from(const config::Settings& s);
    /// Записать в настройки отличия от умолчаний (и только их).
    void storeTo(config::Settings& s) const;

    /// Какое действие на клавише / кнопке; Count — никакое.
    Action actionForKey(platform::KeyCode k) const;
    Action actionForPad(platform::Key k) const;
    Action actionForMouse(platform::MouseButton b) const;

    /// Повесить действие на клавишу. Была она занята другим действием —
    /// тому достаётся прежняя клавиша этого; не было её (финишер по
    /// умолчанию) — то остаётся без клавиши, как и с кнопками мыши и
    /// геймпада. false — клавиша закреплена.
    bool bindKey(Action a, platform::KeyCode k);
    /// То же для кнопки геймпада. false — действие или кнопка не те.
    bool bindPad(Action a, platform::Key k);
    /// То же для кнопки мыши: занятая уходит обменом. false — действие
    /// не то (взгляд).
    bool bindMouse(Action a, platform::MouseButton b);
};

/// Что держит кнопка мыши: действие, взятое при нажатии, и экранная
/// кнопка, если оно идёт через неё (удар — ударом или добычей по месту);
/// 0 — действием (Engine::performAction).
struct MouseHold {
    Action action = Action::Count;
    u32    btn    = 0;
    bool held() const { return action != Action::Count; }
};

/// Удержание кнопок мыши (К5, W4). Отпускается ровно то, что кнопка
/// взяла при нажатии, — даже если раскладку сменили, пока её держали:
/// иначе защита, взятая правой, «отпускала» бы уже прыжок, а сама
/// оставалась поднятой. Кнопка, которая ничего не взяла, ничего и не
/// отпускает.
class MouseHolds {
public:
    static constexpr u32 BUTTONS = (u32)platform::MouseButton::X2 + 1;
    /// Нажали: запомнить, что держит кнопка.
    void press(platform::MouseButton b, Action a, u32 btn = 0) {
        if ((u32)b < BUTTONS) holds_[(u32)b] = MouseHold{ a, btn };
    }
    /// Отпустили: что отпустить; кнопка его больше не держит. Не держала
    /// ничего — пустое.
    MouseHold release(platform::MouseButton b) {
        if ((u32)b >= BUTTONS) return {};
        const MouseHold h = holds_[(u32)b];
        holds_[(u32)b] = MouseHold{};
        return h;
    }
    const MouseHold& at(platform::MouseButton b) const {
        static const MouseHold none{};
        return (u32)b < BUTTONS ? holds_[(u32)b] : none;
    }
    /// Отпустить всё разом (меню, потеря фокуса): f(MouseHold) на каждую
    /// державшую кнопку.
    template <class F> void releaseAll(F&& f) {
        for (MouseHold& h : holds_) {
            if (!h.held()) continue;
            const MouseHold x = h;
            h = MouseHold{};
            f(x);
        }
    }

private:
    std::array<MouseHold, BUTTONS> holds_{};
};

/// Что сделать по кнопке мыши в игре. Нажатие — действие по раскладке
/// сейчас (Action::Count — кнопке ничего не назначено); его запоминают
/// (MouseHolds::press). Отпускание — то, что кнопка держит с нажатия, и
/// кнопка его больше не держит, даже если раскладку сменили, пока её
/// держали: решает удержание, а не раскладка.
inline MouseHold mouseStep(const Bindings& binds, MouseHolds& holds, platform::MouseButton b,
                           bool down) {
    if (down) return MouseHold{ binds.actionForMouse(b), 0 };
    return holds.release(b);
}

} // namespace controls
