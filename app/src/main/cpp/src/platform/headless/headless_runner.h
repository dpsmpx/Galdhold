/**
 * @file headless_runner.h
 * @brief Платформа без окна: для CI и автоматических прогонов.
 */
#pragma once
#include "../app.h"
#include "../desktop_services.h"
#include "../dir_assets.h"
#include <string>
#include <utility>
#include <vector>

namespace platform {

/// Окна нет: поверхность не создать. Приложение, которому нужен
/// экран, в этом режиме не получает onWindowInit и рисует, если умеет,
/// в свою картинку.
class NoWindow final : public Window {
public:
    i32  width() const override { return 0; }
    i32  height() const override { return 0; }
    void vulkanExtensions(std::vector<const char*>&) const override {}
    bool createSurface(VkInstance, VkSurfaceKHR*) const override { return false; }
};

/// Платформа без окна: ассеты из каталогов, службы компьютера, звука нет.
class HeadlessPlatform {
public:
    HeadlessPlatform(std::vector<std::string> assetRoots, std::string dataDir)
        : services(std::move(dataDir)), assets(std::move(assetRoots)) {}

    NoWindow        window;
    DesktopServices services;
    DirAssets       assets;
    NullAudioOutput audio;

    Host host() { return Host{ window, services, assets, audio }; }
};

/// Прогнать приложение без окна: кадр за кадром, пока оно просит
/// кадры, не выйдет само или не наберётся maxFrames; затем shutdown().
/// Планировщик задач — как на устройстве: до цикла и после выхода.
/// Возвращает, сколько кадров сыграно.
u32 runHeadless(HeadlessPlatform& platform, App& a, u32 maxFrames);

} // namespace platform
