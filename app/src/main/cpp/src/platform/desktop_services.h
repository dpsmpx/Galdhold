/**
 * @file desktop_services.h
 * @brief Платформа: службы системы на компьютере и без окна.
 */
#pragma once
#include "audio_output.h"
#include "services.h"
#include <string>
#include <utility>

namespace platform {

/// Службы там, где активности нет: компьютер, проверки, режим без
/// окна. Каталог данных задают при создании; буфера обмена и выбора
/// файла здесь нет (окну SDL их даст своя реализация).
class DesktopServices : public Services {
public:
    explicit DesktopServices(std::string dataDir = ".", i32 densityDpi = 0)
        : dataDir_(std::move(dataDir)), dpi_(densityDpi) {}

    std::string dataDir() const override { return dataDir_; }
    std::string sharedDir() const override { return {}; }
    i32  densityDpi() const override { return dpi_; }
    bool copyToClipboard(const char*) override { return false; }
    bool openFilePicker() override { return false; }
    std::string takePickedFile() override { return {}; }
    bool filePickerPending() const override { return false; }
    bool showFatalError(const char*, const char*) override { return false; }

private:
    std::string dataDir_;
    i32 dpi_ = 0;
};

/// Звукового вывода нет: движок звука микширует вхолостую.
class NullAudioOutput final : public AudioOutput {
public:
    bool available() const override { return false; }
    bool open(u32, Fill, Lost, void*) override { return false; }
    u32  sampleRate() const override { return 48000; }
    bool start() override { return false; }
    void close() override {}
    bool isOpen() const override { return false; }
};

} // namespace platform
