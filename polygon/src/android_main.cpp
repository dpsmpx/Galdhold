/**
 * @file android_main.cpp
 * @brief Полигон движка на телефоне: точка входа APK полигона.
 *
 * Та же программа, что на компьютере, на платформе Android движка:
 * окно, касания, звук, ассеты из APK. Игры в сборке нет — если
 * движковой части Android понадобится что-то от VoxelRPG, APK
 * полигона не соберётся (polygon/android).
 *
 * Запуск ничего не спрашивает:
 *
 *   1. проверки автоматического режима — те же сценарии, что в CI на
 *      lavapipe, но на GPU и драйвере телефона; итог — строкой на
 *      экране и в журнале, журнал — сразу в буфер обмена;
 *   2. дальше — интерактивный режим с касаниями: стик слева, взгляд
 *      пальцем справа, столбец кнопок; LOG — журнал в буфер обмена;
 *   3. кнопка MEASURE — замер (measure.h): развёртка проходов, цена
 *      настроек, динамическое разрешение и частота кадров, около
 *      восьми минут, оставшееся время — на экране; таблицы — в журнал,
 *      журнал — в буфер обмена после каждой.
 *
 * Этот путь на хосте повторяет polygon --auto --phone (hostcheck).
 *
 * Журнал: /sdcard/Android/media/com.voxelrpg.polygon/polygon.log —
 * читается из Termux (termux-setup-storage).
 */
#if defined(__ANDROID__)
#include "app.h"
#include "build_stamp.h"
#include "palette.h"
#include "scenarios.h"
#include "core/crashlog.h"
#include "core/log.h"
#include "data/toml.h"
#include "platform/android/android_runner.h"
#include <android_native_app_glue.h>
#include <string>

extern "C" void android_main(android_app* app) {
    ANativeActivity* act = app->activity;
    crash::init("Polygon", act ? act->internalDataPath : nullptr,
                act ? act->externalDataPath : nullptr);
    // У полигона нет настройки «вести журнал»: он для того и стоит на
    // телефоне, чтобы его журнал читали.
    crash::setEnabled(true);
    LOGI("полигон движка: android_main, сборка %s", polygon::buildStamp());
    if (crash::sharedLogPath()[0]) LOGI("журнал (читается из Termux): %s", crash::sharedLogPath());

    platform::AndroidPlatform platform;
    platform.assets.reset(act ? act->assetManager : nullptr);
    data::Errors err;
    polygon::loadPalette(platform.assets, err);
    if (!err.report("полигон")) {
        LOGE("полигон: палитра не прочитана — выход");
        ANativeActivity_finish(act);
        return;
    }

    polygon::Options o;
    o.dataDir = act && act->internalDataPath ? act->internalDataPath : ".";
    o.touchControls = true;
    o.quitAfterScript = false;
    o.pauseWithoutWindow = true;
    o.vsync = true;
    // Проверки при запуске разбирают показанный кадр в числа.
    o.frameCapture = true;
    // Проверки — с шагом ровно в такт, как в CI; интерактивный режим
    // после них идёт по часам (PolygonApp::toInteractive).
    o.fixedStep = true;
    polygon::PolygonApp a(platform.host(), o);
    polygon::AutoScript checks;
    checks.setJournal(true);
    a.setScript(&checks);
    a.setNotice("checks...");
    platform::runAndroid(app, platform, a);
}
#endif
