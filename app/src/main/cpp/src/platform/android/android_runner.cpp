/**
 * @file android_runner.cpp
 * @brief Платформа Android: всё, что даёт система, и цикл событий.
 */
#include "android_runner.h"
#include "android_input.h"
#include "../../core/crashlog.h"
#include "../../core/job_system.h"
#include "../../core/log.h"
#include <android_native_app_glue.h>
#include <android/input.h>
#include <android/native_activity.h>
#include <jni.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

namespace platform {

namespace {

/// «Назад» с Android 13: система зовёт обратный вызов активности
/// (EngineActivity.nativeBack) в потоке интерфейса Java, а не шлёт
/// AKEYCODE_BACK в очередь ввода; с targetSdk 36 — только так. Нажатия
/// копятся здесь и уходят в игру клавишей Key::Back из её потока.
std::atomic<i32> gBackPresses{0};
/// Принимает ли игра ввод — поток игры обновляет каждый проход цикла;
/// нет (загрузка) — «Назад» отдаётся системе (EngineActivity).
std::atomic<bool> gAcceptsBack{false};
/// Цикл потока игры — разбудить его, если он спит в ожидании событий.
/// Под замком: поток игры обнуляет его, прежде чем цикл исчезнет.
std::mutex gLooperMutex;
ALooper*   gLooper = nullptr;

/// Геймпад отключился (EngineActivity, слушатель InputManager; поток
/// интерфейса Java). Ось геймпада система при отключении в ноль не
/// возвращает: стик, наклонённый в миг, когда сел геймпад, вёл бы
/// персонажа до переподключения. Поток игры отпускает всё сам.
std::atomic<i32> gPadRemoved{0};
/// Геймпад — состоянием: оси и кнопки (PadButtons). Только поток игры.
PadAxes    gPadAxes;
PadButtons gPadButtons;

void setLooper(ALooper* looper) {
    std::lock_guard<std::mutex> lk(gLooperMutex);
    gLooper = looper;
}

/// Что раннеру нужно в обратных вызовах glue: приложение и платформа.
struct Ctx {
    AndroidPlatform* platform = nullptr;
    App*             app = nullptr;
};

/// Ось геймпада; значения нет — ноль (у геймпада нет такой оси).
f32 padAxis(const AInputEvent* e, i32 axis) { return AMotionEvent_getAxisValue(e, axis, 0); }

int32_t onInput(android_app* app, AInputEvent* e) {
    auto* ctx = static_cast<Ctx*>(app->userData);
    if (!ctx) return 0;
    App& a = *ctx->app;
    const bool accepts = a.acceptsInput();
    // Кнопки геймпада: смены состояния — приложению, пока оно берёт ввод.
    auto sendPad = [&](Key k, bool down) { if (accepts) a.onKey(k, down); };

    const i32 type   = AInputEvent_getType(e);
    const i32 source = AInputEvent_getSource(e);

    // ---- Геймпад осями: стики, крестовина-HAT, курки ----
    //
    // Состояние ведётся и тогда, когда игра ввод не берёт (загрузка):
    // иначе отпускание, пришедшее под экраном загрузки, потерялось бы,
    // и кнопка осталась бы нажатой. Событие геймпада забирается всегда
    // (1): необработанное система переводит в стрелки и «Назад».
    if (type == AINPUT_EVENT_TYPE_MOTION && (source & AINPUT_SOURCE_CLASS_JOYSTICK)) {
        gPadAxes.lx = padAxis(e, AMOTION_EVENT_AXIS_X);
        gPadAxes.ly = padAxis(e, AMOTION_EVENT_AXIS_Y);
        gPadAxes.rx = padAxis(e, AMOTION_EVENT_AXIS_Z);
        gPadAxes.ry = padAxis(e, AMOTION_EVENT_AXIS_RZ);
        // Крестовина у многих геймпадов — оси HAT, а не кнопки DPAD.
        gPadButtons.hat(padAxis(e, AMOTION_EVENT_AXIS_HAT_X),
                        padAxis(e, AMOTION_EVENT_AXIS_HAT_Y), sendPad);
        // Курок — LTRIGGER/RTRIGGER или BRAKE/GAS, смотря по геймпаду.
        gPadButtons.trigger(true, std::max(padAxis(e, AMOTION_EVENT_AXIS_LTRIGGER),
                                           padAxis(e, AMOTION_EVENT_AXIS_BRAKE)), sendPad);
        gPadButtons.trigger(false, std::max(padAxis(e, AMOTION_EVENT_AXIS_RTRIGGER),
                                            padAxis(e, AMOTION_EVENT_AXIS_GAS)), sendPad);
        if (accepts) a.onPadAxes(gPadAxes);
        return 1;
    }

    // ---- Касания ----
    if (type == AINPUT_EVENT_TYPE_MOTION) {
        if (!accepts) return 0;
        const i32 action  = AMotionEvent_getAction(e);
        const usize count = AMotionEvent_getPointerCount(e);
        const f32 t = (f32)AMotionEvent_getEventTime(e) / 1e9f;
        for (usize i = 0; i < count; ++i) {
            TouchEvent ev;
            if (androidTouch(action, (i32)i, AMotionEvent_getPointerId(e, i),
                             AMotionEvent_getX(e, i), AMotionEvent_getY(e, i), t, ev))
                a.onTouch(ev);
        }
        return 1;
    }

    // ---- Кнопки: «назад» и геймпад ----
    if (type == AINPUT_EVENT_TYPE_KEY) {
        const i32 code   = AKeyEvent_getKeyCode(e);
        const i32 action = AKeyEvent_getAction(e);
        Key k;
        if (!androidKey(code, k)) return 0;
        // Системная «Назад» (до Android 13): игра ввод не берёт — системе.
        if (code == AKEYCODE_BACK && !accepts) return 0;
        // Удержание система повторяет нажатиями (repeatCount > 0), а
        // игра считает нажатием каждое: сумка открывалась и закрывалась,
        // а в меню удержанная A жала кнопку снова и снова. Повтор шага по
        // меню игра ведёт сама (controls::MenuNavRepeat), как на SDL.
        if (action == AKEY_EVENT_ACTION_DOWN && AKeyEvent_getRepeatCount(e) > 0) return 1;
        if (action != AKEY_EVENT_ACTION_DOWN && action != AKEY_EVENT_ACTION_UP) return 1;
        const bool down = action == AKEY_EVENT_ACTION_DOWN;
        if (code == AKEYCODE_BACK) return a.onKey(k, down) ? 1 : 0;
        gPadButtons.button(k, down, sendPad);
        return 1;
    }
    return 0;
}

void onCmd(android_app* app, int32_t cmd) {
    auto* ctx = static_cast<Ctx*>(app->userData);
    if (!ctx) return;
    App& a = *ctx->app;

    switch (cmd) {
        case APP_CMD_INIT_WINDOW:
            if (app->window) {
                ctx->platform->attach(app);
                a.onWindowInit();
            }
            break;
        case APP_CMD_TERM_WINDOW:
            a.onWindowTerm();
            break;
        case APP_CMD_WINDOW_RESIZED:
        case APP_CMD_CONFIG_CHANGED:
            if (app->window) a.onWindowResized();
            break;
        case APP_CMD_GAINED_FOCUS:
            a.onFocus(true);
            break;
        case APP_CMD_LOST_FOCUS:
            a.onFocus(false);
            break;
        case APP_CMD_LOW_MEMORY:
            a.onLowMemory();
            break;
        default:
            break;
    }
}

} // namespace

void AndroidPlatform::attach(android_app* app) {
    window.reset(app->window);
    services.reset(app->activity, app->config);
    assets.reset(app->activity ? app->activity->assetManager : nullptr);
}

void runAndroid(android_app* app, AndroidPlatform& platform, App& a) {
    crash::step("старт планировщика задач");
    jobs::gJobs.start();

    Ctx ctx{ &platform, &a };
    app->userData     = &ctx;
    app->onAppCmd     = onCmd;
    app->onInputEvent = onInput;
    setLooper(app->looper);

    while (true) {
        // ALooper_pollAll помечен недоступным начиная с NDK r27: он мог
        // проглотить пробуждение. У ALooper_pollOnce есть отличие,
        // которое нельзя терять при замене: он возвращает
        // ALOOPER_POLL_CALLBACK, когда отработал колбэк дескриптора.
        // Это не конец очереди — опрос надо продолжать, а source при
        // этом не заполняется.
        for (;;) {
            // Таймаут пересчитывается на каждый опрос, и это существенно.
            // Пока рисовать нечего, ждём события бесконечно. Но готовность
            // окна наступает внутри обработки команды — прямо в этом цикле.
            // Со значением, вычисленным до цикла, следующий опрос снова
            // ждал бы бесконечно, и поток не доходил бы до отрисовки:
            // приложение запускалось, звучало и показывало пустой экран,
            // просыпаясь только на команды системы.
            const int timeoutMs = a.wantsFrames() ? 0 : -1;

            int events = 0;
            android_poll_source* source = nullptr;
            const int res = ALooper_pollOnce(timeoutMs, nullptr, &events,
                                             reinterpret_cast<void**>(&source));
            if (res < 0 && res != ALOOPER_POLL_CALLBACK) break;
            if (source) source->process(app, source);
            if (app->destroyRequested) {
                gAcceptsBack.store(false);
                setLooper(nullptr);
                a.shutdown();
                app->userData = nullptr;
                jobs::gJobs.stop();
                return;
            }
        }

        // Геймпад отключился: стики — в ноль, нажатое — отпустить (как
        // SDL_EVENT_GAMEPAD_REMOVED, Н9), игре — onPadRemoved (пауза).
        // Какой из двух ушёл, не важно: оставшийся пришлёт свои оси и
        // кнопки заново при первом же движении.
        if (gPadRemoved.exchange(0) > 0) {
            gPadButtons.removed([&](Key k, bool) { a.onKey(k, false); });
            gPadAxes = PadAxes{};
            if (a.acceptsInput()) {
                a.onPadAxes(gPadAxes);
                a.onPadRemoved();
            }
        }

        // «Назад» из обратного вызова — тем же путём, что AKEYCODE_BACK.
        gAcceptsBack.store(a.acceptsInput());
        for (i32 n = gBackPresses.exchange(0); n > 0; --n) {
            if (!a.acceptsInput()) continue;
            a.onKey(Key::Back, true);
            a.onKey(Key::Back, false);
        }

        if (a.wantsQuit()) {
            gAcceptsBack.store(false);
            setLooper(nullptr);
            a.shutdown();
            app->userData = nullptr;
            jobs::gJobs.stop();
            ANativeActivity_finish(app->activity);
            return;
        }

        if (a.wantsFrames()) a.frame();
        else std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
}

} // namespace platform

/// «Назад» от активности движка (EngineActivity.nativeBack): Android 13+
/// с обратным вызовом вместо клавиши. Поток интерфейса Java — копим и
/// будим поток игры. false — игра ввод не принимает: нажатие отдаётся
/// системе (раньше необработанный KEYCODE_BACK уходил ей сам).
extern "C" JNIEXPORT jboolean JNICALL
Java_voxel_engine_EngineActivity_nativeBack(JNIEnv*, jclass) {
    using namespace platform;
    if (!gAcceptsBack.load()) return JNI_FALSE;
    gBackPresses.fetch_add(1);
    std::lock_guard<std::mutex> lk(gLooperMutex);
    if (gLooper) ALooper_wake(gLooper);
    return JNI_TRUE;
}

/// Геймпад отключился (EngineActivity, слушатель InputManager, поток
/// интерфейса Java): поток игры отпустит нажатое на нём.
extern "C" JNIEXPORT void JNICALL
Java_voxel_engine_EngineActivity_nativePadRemoved(JNIEnv*, jclass) {
    using namespace platform;
    gPadRemoved.fetch_add(1);
    std::lock_guard<std::mutex> lk(gLooperMutex);
    if (gLooper) ALooper_wake(gLooper);
}
