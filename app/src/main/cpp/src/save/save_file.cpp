/**
 * @file save_file.cpp
 * @brief Файл сохранения: заголовок, сжатое тело, контрольная сумма.
 */
#include "save_file.h"
#include "save_format.h"
#include "zlib_util.h"
#include "../core/file_io.h"
#include "../core/log.h"
#include <cstdio>
#include <string>
#include <vector>

namespace save {

const char* statusString(SaveStatus s) {
    switch (s) {
        case SaveStatus::Ok:                 return "OK";
        case SaveStatus::FileNotFound:       return "File not found";
        case SaveStatus::ReadError:          return "Read error";
        case SaveStatus::WriteError:         return "Write error";
        case SaveStatus::BadMagic:           return "Bad magic";
        case SaveStatus::UnsupportedVersion: return "Unsupported version";
        case SaveStatus::CorruptedData:      return "Corrupted data";
        case SaveStatus::ChecksumMismatch:   return "Checksum mismatch";
    }
    return "?";
}

SaveStatus writeSaveFile(const std::string& path, const SaveFileHeader& h,
                         const std::vector<u8>& body, u32* outChecksum)
{
    // Предел части — тот же, что у чтения (readSaveFile): записанное
    // сверх него загрузчик отверг бы, и мир, сохранённый с «Ok», при
    // следующем открытии был бы «повреждён». Отказ здесь оставляет
    // прежний файл целым.
    if (body.size() > SAVE_PART_MAX_BYTES) {
        LOGE("Save: %s — тело %zu байт больше предела части", path.c_str(), body.size());
        return SaveStatus::WriteError;
    }
    std::vector<u8> compressed = zcompress(body, 6);
    if (compressed.empty() && !body.empty()) return SaveStatus::WriteError;
    if (compressed.size() > SAVE_PART_MAX_BYTES) {
        LOGE("Save: %s — сжатое тело %zu байт больше предела части", path.c_str(),
             compressed.size());
        return SaveStatus::WriteError;
    }
    const u32 checksum = crc32_compute(compressed.data(), compressed.size());

    ByteWriter header;
    header.writeU32(SAVE_MAGIC);
    header.writeU32(h.version);
    header.writeU32(h.profile);
    header.writeU32(h.slot);
    header.writeU64(h.seed);
    header.writeU64(h.timestampMs);
    header.writeU32(h.playtimeSec);
    header.writeU32((u32)body.size());
    header.writeU32((u32)compressed.size());
    header.writeU32(checksum);

    // Заголовок обязан быть ровно той длины, которую ждёт загрузчик:
    // разойдясь на четыре байта, они уже однажды сделали все сейвы
    // нечитаемыми.
    if (header.size() != SAVE_HEADER_SIZE) {
        LOGE("Save: заголовок %zu байт вместо %u", header.size(),
             (unsigned)SAVE_HEADER_SIZE);
        return SaveStatus::WriteError;
    }

    const std::string tmpPath = path + ".tmp";
    FILE* f = sys::openFile(tmpPath.c_str(), "wb");
    if (!f) {
        LOGE("Save: не удалось открыть %s", tmpPath.c_str());
        return SaveStatus::WriteError;
    }
    bool ok = true;
    ok = ok && std::fwrite(header.data().data(), 1, header.size(), f) == header.size();
    ok = ok && std::fwrite(compressed.data(), 1, compressed.size(), f) == compressed.size();
    if (!sys::flushToDisk(f)) ok = false;
    std::fclose(f);
    if (!ok || !sys::replaceFile(tmpPath.c_str(), path.c_str())) {
        LOGE("Save: %s — %s", path.c_str(), ok ? "подмена не удалась" : "запись не удалась");
        sys::removeFile(tmpPath.c_str());
        return SaveStatus::WriteError;
    }
    if (outChecksum) *outChecksum = checksum;
    return SaveStatus::Ok;
}

bool saveFileVersion(const std::string& path, u32& version) {
    FILE* f = sys::openFile(path.c_str(), "rb");
    if (!f) return false;
    u8 head[8];
    const bool read = std::fread(head, 1, sizeof(head), f) == sizeof(head);
    std::fclose(f);
    if (!read) return false;
    ByteReader hr(head, sizeof(head));
    u32 magic = 0;
    return hr.u32v(magic) && magic == SAVE_MAGIC && hr.u32v(version);
}

SaveStatus readSaveFile(const std::string& path, u32 expectedVersion,
                        SaveFileHeader& h, std::vector<u8>& body)
{
    body.clear();
    FILE* f = sys::openFile(path.c_str(), "rb");
    if (!f) {
        LOGE("Load: не найден %s", path.c_str());
        return SaveStatus::FileNotFound;
    }

    u8 headBuf[SAVE_HEADER_SIZE];
    if (std::fread(headBuf, 1, SAVE_HEADER_SIZE, f) != SAVE_HEADER_SIZE) {
        std::fclose(f);
        return SaveStatus::ReadError;
    }
    ByteReader hr(headBuf, SAVE_HEADER_SIZE);

    u32 magic = 0, origSize = 0, compSize = 0, checksum = 0;
    if (!hr.u32v(magic))     { std::fclose(f); return SaveStatus::ReadError; }
    if (magic != SAVE_MAGIC) { std::fclose(f); return SaveStatus::BadMagic; }
    if (!hr.u32v(h.version)) { std::fclose(f); return SaveStatus::ReadError; }
    if (h.version != expectedVersion) { std::fclose(f); return SaveStatus::UnsupportedVersion; }

    // Результат каждого чтения проверяем. Раньше он отбрасывался, и
    // не дочитанная контрольная сумма молча оставалась нулём —
    // ошибка выглядела как «файл битый», а бит был загрузчик.
    bool head = true;
    head = head && hr.u32v(h.profile);
    head = head && hr.u32v(h.slot);
    head = head && hr.u64v(h.seed);
    head = head && hr.u64v(h.timestampMs);
    head = head && hr.u32v(h.playtimeSec);
    head = head && hr.u32v(origSize);
    head = head && hr.u32v(compSize);
    head = head && hr.u32v(checksum);
    if (!head) {
        LOGE("Load: заголовок не дочитан");
        std::fclose(f);
        return SaveStatus::ReadError;
    }

    // Размеры из заголовка — до выделения памяти: испорченный или
    // подобранный файл (выгрузка из общей папки) просил бы гигабайты, и
    // на телефоне загрузка кончалась бы вылетом (нашёл фаззинг,
    // tools/fuzz). Сжатое тело — ровно остаток файла, развёрнутое — не
    // больше предела части.
    const long bodyAt = std::ftell(f);
    std::fseek(f, 0, SEEK_END);
    const long fileEnd = std::ftell(f);
    std::fseek(f, bodyAt, SEEK_SET);
    if (bodyAt < 0 || fileEnd < bodyAt || (u64)(fileEnd - bodyAt) != compSize ||
        compSize > SAVE_PART_MAX_BYTES || origSize > SAVE_PART_MAX_BYTES) {
        LOGE("Load: %s — размеры в заголовке не сходятся с файлом (тело %u, развёрнутое %u)",
             path.c_str(), compSize, origSize);
        std::fclose(f);
        return SaveStatus::CorruptedData;
    }

    std::vector<u8> compressed(compSize);
    const usize read = std::fread(compressed.data(), 1, compSize, f);
    std::fclose(f);
    if (read != compSize) return SaveStatus::ReadError;

    const u32 actualCrc = crc32_compute(compressed.data(), compressed.size());
    if (actualCrc != checksum) {
        LOGE("Save: CRC mismatch (expected=%u actual=%u)", checksum, actualCrc);
        return SaveStatus::ChecksumMismatch;
    }

    body = zdecompress(compressed, SAVE_PART_MAX_BYTES);
    if (body.size() != origSize) {
        LOGE("Save: decompressed size mismatch (%zu vs %u)", body.size(), origSize);
        body.clear();
        return SaveStatus::CorruptedData;
    }
    return SaveStatus::Ok;
}

} // namespace save
