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

/// Окна нет. С нулевым размером нет и поверхности: приложение не
/// получает onWindowInit и не рисует вовсе — так гоняются проверки
/// логики. С ненулевым — поверхность без экрана (VK_EXT_headless_surface):
/// кадры рисуются настоящим Vulkan, как в окне, только не показываются
/// никому. Так идут автоматические прогоны кадра на lavapipe в CI:
/// слой проверки видит тот же кадр, что и телефон.
class NoWindow final : public Window {
public:
    NoWindow(i32 width = 0, i32 height = 0) : w_(width), h_(height) {}
    i32  width() const override { return w_; }
    i32  height() const override { return h_; }
    /// Будет ли поверхность: без неё приложению незачем готовить кадр.
    bool drawing() const { return w_ > 0 && h_ > 0; }
    void vulkanExtensions(std::vector<const char*>& out) const override;
    bool createSurface(VkInstance instance, VkSurfaceKHR* out) const override;
private:
    i32 w_, h_;
};

/// Платформа без окна: ассеты из каталогов, службы компьютера, звука нет.
/// `width`/`height` — размер поверхности без экрана; 0 — без неё.
class HeadlessPlatform {
public:
    HeadlessPlatform(std::vector<std::string> assetRoots, std::string dataDir,
                     i32 width = 0, i32 height = 0)
        : window(width, height), services(std::move(dataDir)),
          assets(std::move(assetRoots)) {}

    NoWindow        window;
    DesktopServices services;
    DirAssets       assets;
    NullAudioOutput audio;

    Host host() { return Host{ window, services, assets, audio }; }
};

/// Прогнать приложение без окна: кадр за кадром, пока оно просит
/// кадры, не выйдет само или не наберётся maxFrames; затем shutdown().
/// С поверхностью без экрана приложение, как в окне, получает
/// onWindowInit до первого кадра и onWindowTerm после последнего.
/// Планировщик задач — как на устройстве: до цикла и после выхода.
/// Возвращает, сколько кадров сыграно.
u32 runHeadless(HeadlessPlatform& platform, App& a, u32 maxFrames);

} // namespace platform
