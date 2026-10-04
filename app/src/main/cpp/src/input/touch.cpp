/**
 * @file touch.cpp
 * @brief Сенсорное управление: джойстик, экранные кнопки, геймпад.
 */
#include "touch.h"
#include <algorithm>
#include <cmath>
#include <functional>

namespace input {

// ============================================================
// Геометрия
// ============================================================

void TouchInput::setViewport(i32 w, i32 h) {
    screenW_ = w > 0 ? w : 1;
    screenH_ = h > 0 ? h : 1;
}

glm::vec2 TouchInput::buttonCenterPx(const Button& b) const {
    glm::vec2 ndc = b.center + b.userOffset;
    // Режим для левши — зеркалим раскладку по горизонтали.
    if (!joystickLeft_) ndc.x = -ndc.x;
    return {
        ( ndc.x * 0.5f + 0.5f) * (f32)screenW_,
        (-ndc.y * 0.5f + 0.5f) * (f32)screenH_,   // NDC Y вверх, экран Y вниз
    };
}

bool TouchInput::onJoystickHalf(f32 x) const {
    const f32 mid = (f32)screenW_ * 0.5f;
    return joystickLeft_ ? (x < mid) : (x > mid);
}

glm::vec4 TouchInput::joystickZone() const {
    const f32 w = (f32)screenW_ * JOY_ZONE_W;
    const f32 y = (f32)screenH_ * JOY_ZONE_TOP;
    return { joystickLeft_ ? 0.f : (f32)screenW_ - w, y, w, (f32)screenH_ - y };
}

bool TouchInput::inJoystickZone(f32 x, f32 y) const {
    const glm::vec4 z = joystickZone();
    return x >= z.x && x < z.x + z.z && y >= z.y && y < z.y + z.w;
}

bool TouchInput::inPinchZone(glm::vec2 p) const {
    const f32 u = p.x / (f32)screenW_, v = p.y / (f32)screenH_;
    return u >= PINCH_ZONE_X0 && u <= PINCH_ZONE_X1 &&
           v >= PINCH_ZONE_Y0 && v <= PINCH_ZONE_Y1;
}

glm::vec2 TouchInput::joystickCenterFor(glm::vec2 p) const {
    const f32 r = joystick_.radius;
    // Границы центра: кольцо целиком вне выреза — только с тех сторон,
    // где он есть (как Gallery::stickCenterFor полигона). Без выреза
    // границы нет: у края кольцо, как было, встаёт под палец и может
    // частью уйти за край. Экран уже двух радиусов между вырезами —
    // граница не действует. В отличие от полигона край экрана напротив
    // выреза границей не служит: на окне уже «вырез + 2 радиуса» (на
    // телефонах таких нет) кольцо уйдёт за тот край, а не под вырез.
    f32 lx = safe_.x > 0.f ? safe_.x + r : -1e9f;
    f32 hx = safe_.z > 0.f ? (f32)screenW_ - safe_.z - r : 1e9f;
    f32 ly = safe_.y > 0.f ? safe_.y + r : -1e9f;
    f32 hy = safe_.w > 0.f ? (f32)screenH_ - safe_.w - r : 1e9f;
    if (lx > hx) { lx = -1e9f; hx = 1e9f; }
    if (ly > hy) { ly = -1e9f; hy = 1e9f; }
    p = { std::clamp(p.x, lx, hx), std::clamp(p.y, ly, hy) };

    if (keepOut_.z <= 0.f || keepOut_.w <= 0.f) return p;
    // Запретная область, раздутая на радиус кольца: центр внутри неё
    // — и кольцо легло бы на пояс.
    const f32 x0 = keepOut_.x - r, x1 = keepOut_.x + keepOut_.z + r;
    const f32 y0 = keepOut_.y - r, y1 = keepOut_.y + keepOut_.w + r;
    if (p.x <= x0 || p.x >= x1 || p.y <= y0 || p.y >= y1) return p;

    // Выталкиваем к ближайшей стороне, на которой кольцо целиком
    // помещается на экране, вне выреза и на своей половине. Вниз
    // некуда: пояс стоит у нижнего края.
    glm::vec2 best{ p.x, y0 };
    f32 bestD = p.y - y0;
    auto consider = [&](glm::vec2 c) {
        if (c.x - r < 0.f || c.x + r > (f32)screenW_) return;
        if (c.x < lx || c.x > hx) return;
        if (!onJoystickHalf(c.x)) return;
        const f32 d = std::fabs(c.x - p.x);
        if (d < bestD) { bestD = d; best = c; }
    };
    consider({ x0, p.y });
    consider({ x1, p.y });
    // Выше кольцо тоже не должно уходить за край и под вырез.
    best.y = std::max({ best.y, r, ly });
    return best;
}

// ============================================================
// Пул касаний
// ============================================================

TouchPoint* TouchInput::findTouch(i32 id) {
    for (auto& t : touches_)
        if (t.active && t.id == id) return &t;
    return nullptr;
}

TouchPoint* TouchInput::allocTouch() {
    for (auto& t : touches_)
        if (!t.active) return &t;
    return nullptr;   // больше MAX_TOUCHES пальцев — лишние игнорируем
}

void TouchInput::cancelAll() {
    for (auto& t : touches_) {
        if (t.active && t.uiConsumed && uiRouter_) uiRouter_(t.id, t.pos.x, t.pos.y, 1);
        t = TouchPoint{};
    }
    for (auto& b : buttons_) {
        if (b.pressed) {
            b.pressed = false;
            b.touchId = -1;
            if (b.onRelease) b.onRelease(b.id);
        }
    }
    joystick_.active  = false;
    joystick_.touchId = -1;
    cameraDelta_ = {0, 0};
    pinching_ = false;
    pinchA_ = pinchB_ = -1;
    zoom_ = 1.f;
}

void TouchInput::clearButtons() {
    cancelAll();
    buttons_.clear();
    draggedBtn_ = 0;
    dragTouch_  = -1;
}

// ============================================================
// Кнопки
// ============================================================

u32 TouchInput::addButton(glm::vec2 centerNdc, f32 radiusPx,
                          std::function<void(u32)> onPress,
                          std::function<void(u32)> onRelease)
{
    Button b;
    b.id        = nextButtonId_++;
    b.center    = centerNdc;
    b.radiusPx  = radiusPx;
    b.onPress   = std::move(onPress);
    b.onRelease = std::move(onRelease);
    buttons_.push_back(std::move(b));
    return buttons_.back().id;
}

Button* TouchInput::findButton(u32 id) {
    for (auto& b : buttons_) if (b.id == id) return &b;
    return nullptr;
}

const Button* TouchInput::findButton(u32 id) const {
    for (const auto& b : buttons_) if (b.id == id) return &b;
    return nullptr;
}

bool TouchInput::isButtonHeld(u32 id) const {
    const Button* b = findButton(id);
    return b && b->pressed;
}



void TouchInput::setButtonPlace(u32 id, glm::vec2 centerNdc, f32 radiusPx) {
    if (Button* b = findButton(id)) {
        b->center   = centerNdc;
        b->radiusPx = radiusPx;
    }
}

void TouchInput::setButtonOffset(u32 id, glm::vec2 offsetNdc) {
    if (Button* b = findButton(id)) b->userOffset = offsetNdc;
}

glm::vec2 TouchInput::buttonOffset(u32 id) const {
    const Button* b = findButton(id);
    return b ? b->userOffset : glm::vec2{0, 0};
}

void TouchInput::setButtonSize(u32 id, f32 size) {
    if (Button* b = findButton(id))
        b->scale = size < BUTTON_SIZE_MIN ? BUTTON_SIZE_MIN
                 : (size > BUTTON_SIZE_MAX ? BUTTON_SIZE_MAX : size);
}


glm::vec2 TouchInput::buttonCenter(u32 id) const {
    const Button* b = findButton(id);
    if (!b) return {0, 0};
    glm::vec2 ndc = b->center + b->userOffset;
    if (!joystickLeft_) ndc.x = -ndc.x;
    return ndc;
}

void TouchInput::setButtonLabel(u32 id, const char* text) {
    if (Button* b = findButton(id)) b->label = text;
}

void TouchInput::setButtonIcon(u32 id, i16 icon) {
    if (Button* b = findButton(id)) b->icon = icon;
}

glm::vec2 TouchInput::buttonCenterPx(u32 id) const {
    const Button* b = findButton(id);
    return b ? buttonCenterPx(*b) : glm::vec2{0, 0};
}

f32 TouchInput::buttonRadiusPx(u32 id) const {
    const Button* b = findButton(id);
    return b ? buttonRadiusPx(*b) : 0.f;
}

void TouchInput::setButtonVisible(u32 id, bool v) {
    if (Button* b = findButton(id)) b->visible = v;
}

void TouchInput::setLayoutMode(bool on) {
    if (layoutMode_ == on) return;
    layoutMode_ = on;
    draggedBtn_ = 0;
    dragTouch_  = -1;
    // Выходя из режима, гасим «залипшие» нажатия.
    for (auto& b : buttons_) {
        if (b.pressed) {
            b.pressed = false;
            b.touchId = -1;
        }
    }
}

void TouchInput::setJoystickLeftHanded(bool leftHanded) {
    if (joystickLeft_ == leftHanded) return;
    joystickLeft_ = leftHanded;
    // Активный джойстик остался бы на чужой половине — сбрасываем.
    joystick_.active  = false;
    joystick_.touchId = -1;
}

// ============================================================
// Разбор касания
// ============================================================

bool TouchInput::onTouch(const platform::TouchEvent& e) {
    switch (e.phase) {
        case platform::TouchPhase::Down:
            beginTouch(e.pointerId, e.x, e.y, e.timeSec);
            return true;
        case platform::TouchPhase::Up:
            endTouch(e.pointerId, e.x, e.y, e.timeSec);
            return true;
        case platform::TouchPhase::Move:
            moveTouch(e.pointerId, e.x, e.y, e.timeSec);
            return true;
        case platform::TouchPhase::Cancel:
            cancelAll();
            return true;
    }
    return false;
}

void TouchInput::beginTouch(i32 id, f32 x, f32 y, f32 t) {
    TouchPoint* tp = findTouch(id);
    if (!tp) tp = allocTouch();
    if (!tp) return;

    tp->id        = id;
    tp->pos       = {x, y};
    tp->start     = {x, y};
    tp->delta     = {0, 0};
    tp->startTime = t;
    tp->duration  = 0.f;
    tp->active    = true;
    tp->uiConsumed = false;
    tp->look       = false;

    // 1. UI имеет приоритет над игровым вводом.
    if (uiRouter_ && uiRouter_(id, x, y, 0)) {
        tp->uiConsumed = true;
        return;
    }

    // 2. Экранные кнопки. Расстояние считаем в пикселях, поэтому
    //    попадание не зависит от соотношения сторон.
    for (auto& b : buttons_) {
        if (!b.visible) continue;
        const glm::vec2 c = buttonCenterPx(b);
        const f32 r = buttonRadiusPx(b);
        if (glm::length(glm::vec2(x, y) - c) > r) continue;

        // В режиме раскладки касание кнопки её перетаскивает,
        // а не запускает действие.
        if (layoutMode_) {
            draggedBtn_ = b.id;
            dragTouch_  = id;
            dragGrabNdc_ = {
                 (x / (f32)screenW_) * 2.f - 1.f,
                -((y / (f32)screenH_) * 2.f - 1.f),
            };
            dragGrabNdc_ -= buttonCenter(b.id);
            return;
        }

        if (b.pressed) continue;
        b.pressed = true;
        b.touchId = id;
        if (b.onPress) b.onPress(b.id);
        return;
    }

    // 3. Джойстик появляется под пальцем в своей зоне — нижнем углу
    //    своей стороны. Зона была половиной экрана во всю высоту, и
    //    палец, опущенный у полос здоровья или у середины, шёл, а не
    //    смотрел.
    if (inJoystickZone(x, y) && !joystick_.active) {
        joystick_.active  = true;
        joystick_.touchId = id;
        joystick_.center  = joystickCenterFor({x, y});
        joystick_.grab    = glm::vec2(x, y) - joystick_.center;
        joystick_.current = joystick_.center;

        // Второе нажатие двойного включает бег — и держит его, пока
        // палец на экране. Засчитывается, только если оно пришло
        // быстро и рядом с тем местом, где кончился короткий тап:
        // иначе бег включался бы при любом повторном заходе пальца.
        const bool soon = (t - lastTapTime_) < VirtualJoystick::DOUBLE_TAP_TIME;
        const bool near_ =
            glm::length(glm::vec2(x, y) - lastTapPos_) < joystick_.radius;
        joystick_.sprint = soon && near_;

        joyPressTime_ = t;
        joyPressPos_  = {x, y};
        return;
    }

    // 4. Всё остальное — обзор. В режиме раскладки камеру не крутят:
    //    там тащат кнопки, а мимо кнопки палец просто промахнулся.
    if (layoutMode_) return;
    tp->look = true;
    tryStartPinch(*tp);
}

// Щипок начинается, когда на экране два пальца обзора и середина
// между ними — в средней части экрана. С этого момента оба пальца
// камеру не вращают: щипок, сползающий вбок, иначе ещё и поворачивал
// бы взгляд.
void TouchInput::tryStartPinch(TouchPoint& second) {
    if (pinching_) return;
    for (auto& o : touches_) {
        if (!o.active || !o.look || o.id == second.id) continue;
        const f32 span = glm::length(second.pos - o.pos);
        if (span < PINCH_MIN_SPAN_PX) continue;
        if (!inPinchZone((second.pos + o.pos) * 0.5f)) continue;
        pinching_  = true;
        pinchA_    = o.id;
        pinchB_    = second.id;
        pinchSpan_ = span;
        o.look = second.look = false;
        return;
    }
}

void TouchInput::moveTouch(i32 id, f32 x, f32 y, f32 t) {
    TouchPoint* tp = findTouch(id);
    if (!tp) return;

    const glm::vec2 prev = tp->pos;
    tp->pos      = {x, y};
    tp->delta    = tp->pos - prev;
    tp->duration = t - tp->startTime;

    if (tp->uiConsumed) {
        if (uiRouter_) uiRouter_(id, x, y, 2);
        return;
    }

    // Перетаскивание кнопки в режиме раскладки.
    if (layoutMode_ && draggedBtn_ && dragTouch_ == id) {
        Button* b = findButton(draggedBtn_);
        if (b) {
            glm::vec2 ndc{
                 (x / (f32)screenW_) * 2.f - 1.f,
                -((y / (f32)screenH_) * 2.f - 1.f),
            };
            ndc -= dragGrabNdc_;
            // Кнопка целиком на экране: утащенную за край ни увидеть,
            // ни взять обратно.
            const f32 rx = std::min(0.95f, buttonRadiusPx(*b) / ((f32)screenW_ * 0.5f));
            const f32 ry = std::min(0.95f, buttonRadiusPx(*b) / ((f32)screenH_ * 0.5f));
            ndc.x = glm::clamp(ndc.x, -1.f + rx, 1.f - rx);
            ndc.y = glm::clamp(ndc.y, -1.f + ry, 1.f - ry);
            // Раскладка хранится до зеркалирования под левшу.
            glm::vec2 base = b->center;
            if (!joystickLeft_) { ndc.x = -ndc.x; }
            b->userOffset = ndc - base;
        }
        return;
    }

    if (joystick_.active && joystick_.touchId == id) {
        glm::vec2 d = glm::vec2(x, y) - joystick_.grab - joystick_.center;
        const f32 len = glm::length(d);
        if (len > joystick_.radius) d = d / len * joystick_.radius;
        joystick_.current = joystick_.center + d;
        return;
    }

    // Щипок: дальность камеры — обратно расстоянию между пальцами.
    // Раздвинули вдвое — камера вдвое ближе, как у приближения
    // картинки: к игроку тянутся раздвиганием.
    if (pinching_ && (id == pinchA_ || id == pinchB_)) {
        const TouchPoint* a = findTouch(pinchA_);
        const TouchPoint* b = findTouch(pinchB_);
        if (a && b) {
            const f32 span = glm::length(a->pos - b->pos);
            if (span >= PINCH_MIN_SPAN_PX && pinchSpan_ >= PINCH_MIN_SPAN_PX)
                zoom_ *= pinchSpan_ / span;
            pinchSpan_ = std::max(span, PINCH_MIN_SPAN_PX);
        }
        return;
    }

    // Камера — палец обзора: всё, что не интерфейс, не кнопка, не
    // джойстик и не щипок. Палец, удерживающий кнопку, её не вращает.
    if (tp->look) {
        // Нормируем на высоту экрана: одинаковый свайп пальцем даёт
        // одинаковый поворот на любом разрешении.
        glm::vec2 d = tp->delta / (f32)screenH_;
        if (invertX_) d.x = -d.x;
        if (invertY_) d.y = -d.y;
        cameraDelta_ += d;
    }
}

void TouchInput::endTouch(i32 id, f32 x, f32 y, f32 t) {
    TouchPoint* tp = findTouch(id);
    if (!tp) return;
    tp->duration = t - tp->startTime;

    if (layoutMode_ && draggedBtn_ && dragTouch_ == id) {
        if (onLayoutChanged_) {
            if (const Button* b = findButton(draggedBtn_))
                onLayoutChanged_(b->id, b->userOffset);
        }
        draggedBtn_ = 0;
        dragTouch_  = -1;
        *tp = TouchPoint{};
        return;
    }

    // Конец щипка — с любым из двух пальцев. Оставшийся палец камеру
    // так и не вращает до отпускания: он был частью щипка, и взгляд,
    // дёрнувшийся, когда игрок убирает руку, был бы неожиданностью.
    if (pinching_ && (id == pinchA_ || id == pinchB_)) {
        pinching_ = false;
        pinchA_ = pinchB_ = -1;
    }

    if (tp->uiConsumed) {
        if (uiRouter_) uiRouter_(id, x, y, 1);
    } else {
        if (joystick_.active && joystick_.touchId == id) {
            // Коротким тапом считается только быстрое касание почти
            // без ведения. Ведение — это ходьба, и засчитывать его за
            // первую половину двойного нажатия нельзя: иначе игрок,
            // отпустив джойстик и снова взявшись, каждый раз убегал бы.
            const f32 held  = t - joyPressTime_;
            const f32 moved = glm::length(glm::vec2(x, y) - joyPressPos_);
            if (held < VirtualJoystick::TAP_MAX_TIME &&
                moved < joystick_.radius * 0.5f) {
                lastTapTime_ = t;
                lastTapPos_  = {x, y};
            } else {
                lastTapTime_ = -100.f;
            }

            joystick_.active  = false;
            joystick_.touchId = -1;
            joystick_.sprint  = false;
        }
        for (auto& b : buttons_) {
            if (b.pressed && b.touchId == id) {
                b.pressed = false;
                b.touchId = -1;
                if (b.onRelease) b.onRelease(b.id);
            }
        }
    }

    *tp = TouchPoint{};
}

// ============================================================
// Выход
// ============================================================

glm::vec2 TouchInput::moveAxis() const {
    const glm::vec2 stick = joystick_.axis();
    if (glm::length(stick) > 1e-4f) return stick;
    // Геймпад работает, пока не тронут экранный джойстик.
    return padMove_;
}

glm::vec2 TouchInput::cameraDelta() const {
    return (cameraDelta_ + padLook_) * cameraSensitivity_;
}

void TouchInput::injectGamepadButton(u32 buttonId, bool down) {
    padActive_ = true;
    Button* b = findButton(buttonId);
    if (!b) return;
    if (down && !b->pressed) {
        b->pressed = true;
        b->touchId = -1;
        if (b->onPress) b->onPress(b->id);
    } else if (!down && b->pressed && b->touchId == -1) {
        b->pressed = false;
        if (b->onRelease) b->onRelease(b->id);
    }
}

void TouchInput::injectMouseLook(glm::vec2 deltaPx) {
    glm::vec2 d = deltaPx / (f32)(screenH_ > 0 ? screenH_ : 1);
    if (invertX_) d.x = -d.x;
    if (invertY_) d.y = -d.y;
    cameraDelta_ += d;
}

void TouchInput::endFrame() {
    cameraDelta_ = {0, 0};
    padLook_     = {0, 0};
    zoom_        = 1.f;
    for (auto& t : touches_) t.delta = {0, 0};
}

} // namespace input
