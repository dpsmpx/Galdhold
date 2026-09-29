/**
 * @file android_services.h
 * @brief Платформа Android: службы системы через активность и JNI.
 */
#pragma once
#include "../services.h"
#include <string>

struct ANativeActivity;
struct AConfiguration;

namespace platform {

/// Службы Android. Активность и конфигурация приходят с окном и живут,
/// пока жива активность; без них службы отвечают «не умею».
class AndroidServices final : public Services {
public:
    void reset(ANativeActivity* activity, AConfiguration* config) {
        activity_ = activity;
        config_ = config;
    }

    std::string dataDir() const override;
    std::string sharedDir() const override;
    i32  densityDpi() const override;
    bool copyToClipboard(const char* text) override;
    bool openFilePicker() override;
    std::string takePickedFile() override;
    bool filePickerPending() const override;

private:
    ANativeActivity* activity_ = nullptr;
    AConfiguration*  config_ = nullptr;
};

} // namespace platform
