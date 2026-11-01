/**
 * @file save_export.cpp
 * @brief Сохранения: выгрузка мира наружу и загрузка его обратно.
 */
#include "save_export.h"
#include "save_format.h"
#include "world_catalog.h"
#include "../core/file_io.h"
#include "../core/shared_dir.h"
#include "../core/log.h"
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <string>
#include <vector>

namespace save {

namespace {

/// Заголовок выгруженного файла.
///
/// Мир — каталог (world_catalog.h), а наружу он едет одним файлом:
/// манифест и файлы частей, каждый с именем и длиной. Проверять
/// версию сейва здесь нечем и не нужно: это делает загрузчик, и
/// делает лучше.
constexpr u32 EXPORT_MAGIC   = 0x584F5657u;   // "VWOX"
constexpr u32 EXPORT_VERSION = 2u;
/// Пределы на разбор: чужой файл не должен просить памяти без меры.
constexpr u32 EXPORT_MAX_FILES = 65537u;
constexpr u32 EXPORT_MAX_NAME  = 96u;

/// Имя файла внутри каталога: манифест или `часть.поколение.vxp`.
/// Выгруженный файл приходит снаружи, и имя из него становится путём.
bool validCatalogFile(const std::string& n) {
    if (n == CATALOG_MANIFEST) return true;
    const usize ext = n.size() >= 4 ? n.size() - 4 : 0;
    if (ext < 18 || n.compare(ext, 4, ".vxp") != 0 || n[ext - 17] != '.') return false;
    for (usize i = ext - 16; i < ext; ++i) {
        const char c = n[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return validPartName(n.substr(0, ext - 17));
}

/// Файл целиком — если он не больше `max`. Больше — `tooBig`, и память
/// под него не просится.
bool readWhole(const std::string& path, std::vector<u8>& out, u64 max = ~0ull,
               bool* tooBig = nullptr) {
    FILE* f = sys::openFile(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (sz < 0) { std::fclose(f); return false; }
    if ((u64)sz > max) {
        if (tooBig) *tooBig = true;
        std::fclose(f);
        return false;
    }
    out.resize((usize)sz);
    const usize got = out.empty() ? 0 : std::fread(out.data(), 1, out.size(), f);
    std::fclose(f);
    return got == out.size();
}

bool writeWhole(const std::string& path, const u8* data, usize size) {
    FILE* f = sys::openFile(path.c_str(), "wb");
    if (!f) return false;
    const usize put = size ? std::fwrite(data, 1, size, f) : 0;
    std::fclose(f);
    if (put != size) { sys::removeFile(path.c_str()); return false; }
    return true;
}

bool makeDir(const std::string& path) { return sys::makeDir(path.c_str()); }

void putU32(std::vector<u8>& v, u32 x) {
    v.push_back((u8)(x & 0xFF));
    v.push_back((u8)((x >> 8) & 0xFF));
    v.push_back((u8)((x >> 16) & 0xFF));
    v.push_back((u8)((x >> 24) & 0xFF));
}

u32 getU32(const u8* p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

} // namespace

const char* transferStatusString(TransferStatus s) {
    switch (s) {
        case TransferStatus::Ok:         return "ok";
        case TransferStatus::NoSource:   return "нечего выгружать";
        case TransferStatus::NoTarget:   return "некуда выгружать";
        case TransferStatus::ReadError:  return "файл не прочитан";
        case TransferStatus::WriteError: return "файл не записан";
        case TransferStatus::BadFile:    return "это не мир";
        case TransferStatus::TooLarge:   return "мир больше предела";
        case TransferStatus::TargetBusy: return "слот занят";
        case TransferStatus::OtherVersion: return "мир другой версии игры";
        default:                         return "?";
    }
}

std::string exportFileName(const SlotMeta& meta) {
    std::string safe;
    // Только то, что переживёт любую файловую систему и любую
    // пересылку. Настоящее имя мира едет внутри файла.
    for (usize i = 0; i < sizeof(meta.worldName) && meta.worldName[i]; ++i) {
        const char c = meta.worldName[i];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '-' || c == '_';
        if (ok) safe.push_back(c);
        else if (c == ' ' && !safe.empty() && safe.back() != '_') safe.push_back('_');
    }
    while (!safe.empty() && safe.back() == '_') safe.pop_back();

    char buf[128];
    // Зерно в имени — не украшение: два мира с одним названием
    // затирали бы друг друга, а зерно у них разное всегда.
    std::snprintf(buf, sizeof(buf), "%s%s%08llX%s",
                  safe.c_str(), safe.empty() ? "world_" : "_",
                  (unsigned long long)(meta.seed & 0xFFFFFFFFull),
                  EXPORT_EXT);
    return std::string(buf);
}

std::string exportDir(const char* internalDataPath,
                      const char* externalDataPath)
{
    char dirs[8][sys::SHARED_PATH_CAP];
    const u32 n = sys::sharedDirCandidates(internalDataPath, externalDataPath,
                                           dirs, 8);
    for (u32 i = 0; i < n; ++i) {
        if (!makeDir(dirs[i])) continue;
        std::string sub = std::string(dirs[i]) + "/" + EXPORT_SUBDIR;
        if (makeDir(sub)) return sub;
    }
    // Ни один общий каталог не открылся — пусть уж ляжет внутрь:
    // оттуда его достанет хотя бы резервное копирование системы.
    if (internalDataPath && *internalDataPath) {
        std::string sub = std::string(internalDataPath) + "/" + EXPORT_SUBDIR;
        if (makeDir(sub)) return sub;
    }
    return std::string();
}

TransferStatus exportSlot(const SaveSlot& slot, const std::string& dir,
                          std::string& outPath)
{
    outPath.clear();
    if (dir.empty()) return TransferStatus::NoTarget;
    SlotMeta meta{};
    if (!slot.exists() || !slot.readMeta(meta)) return TransferStatus::NoSource;
    const std::vector<std::string> names = catalogFiles(slot.path());
    if (names.empty()) return TransferStatus::NoSource;

    std::vector<u8> file;
    putU32(file, EXPORT_MAGIC);
    putU32(file, EXPORT_VERSION);
    putU32(file, (u32)names.size());
    for (const std::string& n : names) {
        std::vector<u8> bytes;
        if (!readWhole(slot.path() + "/" + n, bytes)) return TransferStatus::ReadError;
        // Больше предела — не выгружается: загрузка такой не примет.
        if ((u64)file.size() + 8u + n.size() + bytes.size() > EXPORT_MAX_BYTES)
            return TransferStatus::TooLarge;
        putU32(file, (u32)n.size());
        file.insert(file.end(), n.begin(), n.end());
        putU32(file, (u32)bytes.size());
        file.insert(file.end(), bytes.begin(), bytes.end());
    }

    outPath = dir + "/" + exportFileName(meta);
    if (!writeWhole(outPath, file.data(), file.size())) {
        outPath.clear();
        return TransferStatus::WriteError;
    }
    LOGI("мир выгружен: %s (%zu байт, файлов %zu)", outPath.c_str(), file.size(), names.size());
    return TransferStatus::Ok;
}

TransferStatus importSlot(const std::string& file, const SaveSlot& slot, u32 version) {
    // Только в пустой слот: в занятый загрузка стёрла бы мир без
    // вопроса (SAVE-014) — выбор слота мог устареть, пока шёл выбор
    // файла, а ответ системного диалога — прийти в другой запуск.
    if (slot.occupied()) return TransferStatus::TargetBusy;
    std::vector<u8> raw;
    bool tooBig = false;
    if (!readWhole(file, raw, EXPORT_MAX_BYTES, &tooBig))
        return tooBig ? TransferStatus::TooLarge : TransferStatus::ReadError;
    if (raw.size() < 12) return TransferStatus::BadFile;
    if (getU32(&raw[0]) != EXPORT_MAGIC) return TransferStatus::BadFile;
    if (getU32(&raw[4]) != EXPORT_VERSION) {
        LOGW("файл мира %s: контейнер версии %u, игра читает %u", file.c_str(), getU32(&raw[4]),
             EXPORT_VERSION);
        return TransferStatus::OtherVersion;
    }
    const u32 count = getU32(&raw[8]);
    if (count == 0 || count > EXPORT_MAX_FILES) return TransferStatus::BadFile;

    // Сначала разобрать целиком: слот трогаем, только если файл цел.
    struct Item { std::string name; usize at = 0, size = 0; };
    std::vector<Item> items;
    usize pos = 12;
    bool manifest = false;
    for (u32 i = 0; i < count; ++i) {
        if (raw.size() - pos < 4) return TransferStatus::BadFile;
        const u32 nameLen = getU32(&raw[pos]);
        pos += 4;
        if (nameLen == 0 || nameLen > EXPORT_MAX_NAME || raw.size() - pos < nameLen + 4u)
            return TransferStatus::BadFile;
        Item it;
        it.name.assign((const char*)&raw[pos], nameLen);
        pos += nameLen;
        it.size = getU32(&raw[pos]);
        pos += 4;
        if (raw.size() - pos < it.size || !validCatalogFile(it.name)) return TransferStatus::BadFile;
        for (const Item& o : items) if (o.name == it.name) return TransferStatus::BadFile;
        manifest = manifest || it.name == CATALOG_MANIFEST;
        it.at = pos;
        pos += it.size;
        items.push_back(std::move(it));
    }
    if (pos != raw.size() || !manifest) return TransferStatus::BadFile;

    // Слот перезаписывается целиком. Манифест — последним: без него
    // слот виден пустым, а не миром, который не открывается.
    slot.removeFiles();
    const std::string to = slot.path();
    if (!makeDir(to)) return TransferStatus::WriteError;
    for (int pass = 0; pass < 2; ++pass)
        for (const Item& it : items) {
            if ((it.name == CATALOG_MANIFEST) != (pass == 1)) continue;
            if (!writeWhole(to + "/" + it.name, raw.data() + it.at, it.size)) {
                slot.removeFiles();
                return TransferStatus::WriteError;
            }
        }
    // Манифест другой версии игры: мир не откроется — слот остаётся
    // пустым, и игрок слышит причину (SAVE-007).
    // Манифест той же раскладки, а тела — другой версии: «загружено»
    // было бы неправдой — слот показал бы «другая версия» и не открылся.
    SlotMeta arrived;
    if (catalogOtherFormat(to) || (version != 0 && readCatalogMeta(to, arrived) && arrived.version != version)) {
        slot.removeFiles();
        return TransferStatus::OtherVersion;
    }
    // Манифест ссылается ровно на то, что приехало.
    const std::vector<std::string> need = catalogFiles(to);
    bool complete = !need.empty();
    for (const std::string& n : need) {
        bool got = false;
        for (const Item& it : items) got = got || it.name == n;
        complete = complete && got;
    }
    if (!complete) {
        slot.removeFiles();
        return TransferStatus::BadFile;
    }
    LOGI("мир загружен: %s -> %s", file.c_str(), to.c_str());
    return TransferStatus::Ok;
}

std::vector<std::string> listExports(const std::string& dir) {
    std::vector<std::string> out;
    if (dir.empty()) return out;
    std::vector<std::string> names;
    if (!sys::listDir(dir.c_str(), names)) return out;
    const usize extLen = std::strlen(EXPORT_EXT);
    for (const std::string& name : names) {
        const usize n = name.size();
        if (n <= extLen) continue;
        if (std::strcmp(name.c_str() + (n - extLen), EXPORT_EXT) != 0) continue;
        std::string path = dir;
        path += '/';
        path += name;
        out.push_back(std::move(path));
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace save
