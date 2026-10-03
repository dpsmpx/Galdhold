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

void setLooper(ALooper* looper) {
    std::lock_guard<std::mutex> lk(gLooperMutex);
    gLooper = looper;
}

/// Что раннеру нужно в обратных вызовах glue: приложение и платформа.
struct Ctx {
    AndroidPlatform* platform = nullptr;
    App*             app = nullptr;
};

int32_t onInput(android_app* app, AInputEvent* e) {
    auto* ctx = static_cast<Ctx*>(app->userData);
    if (!ctx || !ctx->app->acceptsInput()) return 0;
    App& a = *ctx->app;

    const i32 type   = AInputEvent_getType(e);
    const i32 source = AInputEvent_getSource(e);

    // ---- Стики геймпада ----
    if (type == AINPUT_EVENT_TYPE_MOTION && (source & AINPUT_SOURCE_CLASS_JOYSTICK)) {
        PadAxes ax;
        ax.lx = AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_X, 0);
        ax.ly = AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_Y, 0);
        ax.rx = AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_Z, 0);
        ax.ry = AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_RZ, 0);
        a.onPadAxes(ax);
        return 1;
    }

    // ---- Касания ----
    if (type == AINPUT_EVENT_TYPE_MOTION) {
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
        Key k;
        if (!androidKey(AKeyEvent_getKeyCode(e), k)) return 0;
        return a.onKey(k, AKeyEvent_getAction(e) == AKEY_EVENT_ACTION_DOWN) ? 1 : 0;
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
