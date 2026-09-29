/**
 * @file android_services.cpp
 * @brief Платформа Android: службы системы через активность и JNI.
 */
#include "android_services.h"
#include "android_clipboard.h"
#include "android_file_picker.h"
#include <android/configuration.h>
#include <android/native_activity.h>
#include <string>

namespace platform {

std::string AndroidServices::dataDir() const {
    return activity_ && activity_->internalDataPath ? activity_->internalDataPath : "/tmp";
}

std::string AndroidServices::sharedDir() const {
    return activity_ && activity_->externalDataPath ? activity_->externalDataPath : "";
}

i32 AndroidServices::densityDpi() const {
    return config_ ? AConfiguration_getDensity(config_) : 0;
}

bool AndroidServices::copyToClipboard(const char* text) {
    return sys::copyToClipboard(activity_, text);
}

bool AndroidServices::openFilePicker() {
    return sys::openWorldPicker(activity_);
}

std::string AndroidServices::takePickedFile() {
    return sys::takePickedFile();
}

bool AndroidServices::filePickerPending() const {
    return sys::pickerPending();
}

} // namespace platform
