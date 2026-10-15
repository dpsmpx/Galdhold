/**
 * @file sdl_platform.h
 * @brief Платформа SDL3: окно, звук, службы и цикл на компьютере.
 *
 * Компьютерная сборка — рабочий инструмент (решение Р2): запустить
 * настоящую игру без телефона. Первой — Linux.
 */
#pragma once
#include "../app.h"
#include "../dir_assets.h"
#include <mutex>
#include <string>
#include <utility>
#include <vector>

struct SDL_Window;
struct SDL_AudioStream;

namespace platform {

/// Окно SDL с поверхностью Vulkan.
class SdlWindow final : public Window {
public:
    SDL_Window* native() const { return window_; }
    void reset(SDL_Window* w) { window_ = w; }

    i32  width() const override;
    i32  height() const override;
    void vulkanExtensions(std::vector<const char*>& out) const override;
    bool createSurface(VkInstance instance, VkSurfaceKHR* out) const override;
    void setMouseCaptured(bool on) override;
    bool mouseCaptured() const override { return captured_; }
    void setTextInput(bool on) override;
    bool textInput() const { return textInput_; }
    bool setFullscreen(bool on) override;
    bool fullscreen() const override;
    bool windowedSize(i32& w, i32& h) const override;
    void setWindowedSize(i32 w, i32 h) override;
    /// Частота режима экрана, на котором окно: на компьютере режим
    /// выбирает игрок в системе, и он же — наибольшая частота.
    f32  refreshRate() const override;
    bool setIcon(const IconImage* images, u32 count) override;

private:
    SDL_Window* window_ = nullptr;
    bool captured_ = false;
    bool textInput_ = false;
};

/// Звуковой вывод SDL: поток устройства по умолчанию, который сам
/// просит кадры. Переход на другое устройство SDL делает сам.
class SdlAudioOutput final : public AudioOutput {
public:
    ~SdlAudioOutput() override { close(); }

    bool available() const override;
    bool open(u32 rate, Fill fill, Lost lost, void* user) override;
    u32  sampleRate() const override { return rate_; }
    bool start() override;
    void close() override;
    bool isOpen() const override { return stream_ != nullptr; }

    /// Для обратного вызова SDL.
    void feed(SDL_AudioStream* stream, int bytes);

private:
    SDL_AudioStream* stream_ = nullptr;
    u32   rate_ = 48000;
    Fill  fill_ = nullptr;
    void* user_ = nullptr;
    std::vector<f32> buf_;
};

/// Службы на компьютере: каталог данных SDL, буфер обмена, диалог выбора
/// файла. Общего каталога нет: всё и так лежит в файловой системе.
class SdlServices final : public Services {
public:
    void setWindow(SDL_Window* w) { window_ = w; }
    void setDataDir(std::string dir) { dataDir_ = std::move(dir); }

    std::string dataDir() const override { return dataDir_; }
    std::string sharedDir() const override { return {}; }
    i32  densityDpi() const override;
    bool desktop() const override { return true; }
    bool copyToClipboard(const char* text) override;
    bool openFilePicker() override;
    std::string takePickedFile() override;
    bool filePickerPending() const override;
    bool showFatalError(const char* title, const char* text) override;

    /// Для обратного вызова диалога (его поток).
    void picked(const char* path);

private:
    SDL_Window* window_ = nullptr;
    std::string dataDir_ = ".";
    mutable std::mutex pickMutex_;
    std::string picked_;
    bool pending_ = false;
};

/// Платформа SDL целиком.
class SdlPlatform {
public:
    explicit SdlPlatform(std::vector<std::string> assetRoots)
        : assets(std::move(assetRoots)) {}
    ~SdlPlatform();

    /// Поднять SDL и открыть окно. org и app — имена для каталога
    /// данных (SDL_GetPrefPath). false — не вышло (причина в журнале);
    /// каталог данных к этому времени уже может быть известен.
    /// instanceLock — имя файла-замка в каталоге данных: приложение
    /// хочет быть одной копией (sys::holdExclusive). nullptr — без замка.
    bool init(const char* title, i32 width, i32 height,
              const char* org, const char* app, const char* instanceLock = nullptr);

    /// init не прошёл потому, что в системе нет Vulkan для окна:
    /// загрузчика (vulkan-1.dll, libvulkan.so.1) не нашлось или он не
    /// умеет поверхности окна.
    bool vulkanMissing() const { return vulkanMissing_; }
    /// init не прошёл потому, что замок держит другая копия программы:
    /// окна нет, каталог данных известен (services.dataDir()).
    bool alreadyRunning() const { return alreadyRunning_; }

    SdlWindow      window;
    SdlServices    services;
    DirAssets      assets;
    SdlAudioOutput audio;

    Host host() { return Host{ window, services, assets, audio }; }

private:
    bool vulkanLoaded_  = false;
    bool vulkanMissing_ = false;
    bool alreadyRunning_ = false;
};

/// Каталог программы (UTF-8, без разделителя в конце); пусто — SDL не
/// знает. Собранный архив игры кладёт ассеты рядом с программой.
std::string programDir();

/// Цикл приложения на SDL: события окна и ввода, кадры, выход по
/// закрытию окна или по желанию приложения. Планировщик задач — как на
/// устройстве: до цикла и после shutdown().
void runSdl(SdlPlatform& platform, App& a);

} // namespace platform
