/**
 * @file android_runner.h
 * @brief Платформа Android: всё, что даёт система, и цикл событий.
 */
#pragma once
#include "../app.h"
#include "aaudio_output.h"
#include "android_assets.h"
#include "android_services.h"
#include "android_window.h"

struct android_app;

namespace platform {

/// Платформа Android целиком: окно, службы, ассеты, звуковой вывод.
/// Живёт дольше приложения: его создают в android_main до игры.
class AndroidPlatform {
public:
    AndroidWindow      window;
    AndroidServices    services;
    AndroidAssets      assets;
    AndroidAudioOutput audio;

    Host host() { return Host{ window, services, assets, audio }; }

    /// Взять у активности то, что она даёт сейчас: окно, активность и
    /// конфигурацию, менеджер ассетов. Зовётся на каждое новое окно.
    void attach(android_app* app);
};

/// Цикл приложения на Android: разбирает события системы и ввода,
/// зовёт frame(), пока приложение просит, и возвращается, когда оно
/// вышло само или система закрывает активность. Планировщик задач
/// запускает до цикла и останавливает после shutdown().
void runAndroid(android_app* app, AndroidPlatform& platform, App& a);

} // namespace platform
