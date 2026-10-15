/**
 * @file clipboard.cpp
 * @brief Текст для буфера обмена: журнал целиком или начало с хвостом.
 */
#include "clipboard.h"
#include "crashlog.h"
#include "file_io.h"

#include <cstdio>
#include <string>
#include <vector>

namespace sys {

std::string clipboardTextFromFile(const char* path) {
    if (!path || !path[0]) return {};

    std::FILE* f = openFile(path, "rb");
    if (!f) return {};
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    if (size <= 0) { std::fclose(f); return {}; }
    const usize total = (usize)size;

    std::string text;
    if (total <= CLIPBOARD_MAX_BYTES) {
        text.resize(total);
        std::fseek(f, 0, SEEK_SET);
        text.resize(std::fread(text.data(), 1, total, f));
    } else {
        // Начало плюс хвост: в начале условия запуска, в хвосте то, на
        // чём всё кончилось. Середина длинной сессии — это повторы
        // одной и той же сводки, и она не стоит транзакции.
        const usize tail = CLIPBOARD_MAX_BYTES - CLIPBOARD_HEAD_BYTES;
        std::string head(CLIPBOARD_HEAD_BYTES, '\0');
        std::fseek(f, 0, SEEK_SET);
        head.resize(std::fread(head.data(), 1, CLIPBOARD_HEAD_BYTES, f));

        std::string tailBuf(tail, '\0');
        std::fseek(f, (long)(total - tail), SEEK_SET);
        tailBuf.resize(std::fread(tailBuf.data(), 1, tail, f));

        char note[192];
        std::snprintf(note, sizeof(note),
                      "\n\n... пропущено %zu байт середины журнала "
                      "(всего %zu, в буфер вошло %zu) ...\n\n",
                      total - head.size() - tailBuf.size(), total,
                      head.size() + tailBuf.size());
        text = head + note + tailBuf;
    }
    std::fclose(f);
    return text;
}

std::string logClipboardText(const char* logPath, const std::vector<crash::LogEntry>& ring) {
    std::string text = clipboardTextFromFile(logPath);
    if (text.empty()) text = crash::ringText(ring, CLIPBOARD_MAX_BYTES, CLIPBOARD_HEAD_BYTES);
    if (text.empty()) return text;
    // Первая строка — чья это сборка: журнал в буфере обмена читают
    // уже без игры, а заголовок запуска в нём бывает не всегда (журнал
    // включили посреди игры, начало срезано).
    char who[160];
    crash::identity(who, sizeof(who));
    return std::string(LOG_IDENTITY_PREFIX) + who + "\n" + text;
}

} // namespace sys
