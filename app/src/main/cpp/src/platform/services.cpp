/**
 * @file services.cpp
 * @brief Платформа: службы системы — то, что строится поверх них.
 */
#include "services.h"
#include "../core/clipboard.h"
#include "../core/log.h"
#include <string>

namespace platform {

bool copyFileToClipboard(Services& services, const char* path) {
    const std::string text = sys::clipboardTextFromFile(path);
    if (text.empty()) {
        LOGW("буфер обмена: нечего копировать из %s", path ? path : "(нет пути)");
        return false;
    }
    if (!services.copyToClipboard(text.c_str())) return false;

    LOGI("Журнал скопирован в буфер обмена: %zu байт (%s)", text.size(), path);
    return true;
}

} // namespace platform
