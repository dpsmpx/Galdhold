/**
 * @file save_file.h
 * @brief Файл сохранения: заголовок, сжатое тело, контрольная сумма.
 *
 * Что лежит в теле, решает игра (save::SaveManager); движок отвечает
 * за то, чтобы тело дошло до диска и вернулось с него целым: сжатие,
 * контрольная сумма, атомарная запись через временный файл и fsync,
 * отказ читать файл чужой версии. Формат заголовка — save_format.h.
 */
#pragma once
#include "../core/types.h"
#include <string>
#include <vector>

namespace save {

enum class SaveStatus : u8 {
    Ok = 0,
    FileNotFound,
    ReadError,
    WriteError,
    BadMagic,
    /// Записан прошлой версией формата, которую эта версия не читает.
    TooOld,
    /// Записан более новой версией игры: эта его не понимает.
    TooNew,
    /// Формат тот, а мир построен другим генератором (DECISIONS Р19):
    /// правки игрока легли бы на другую землю.
    OtherGenerator,
    CorruptedData,
    ChecksumMismatch,
};

const char* statusString(SaveStatus s);

/// Версия записи got против версии expected, которую читает игра:
/// Ok — та же, TooOld — старше, TooNew — новее.
SaveStatus versionStatus(u32 got, u32 expected);

/// Поля заголовка, которые задаёт тот, кто сохраняет.
struct SaveFileHeader {
    u32 version     = 0;   ///< версия формата тела — её ведёт игра
    u32 profile     = 0;
    u32 slot        = 0;
    u64 seed        = 0;
    u64 timestampMs = 0;
    u32 playtimeSec = 0;
};

/// Записать файл: заголовок, тело сжатым, контрольная сумма сжатого.
/// Пишет во временный файл рядом и переименовывает — оборванная
/// запись не портит прежнее сохранение. `outChecksum` — сумма, как в
/// заголовке (для метаданных слота); может быть nullptr. Тело или
/// сжатое тело больше SAVE_PART_MAX_BYTES — WriteError, прежний файл цел.
SaveStatus writeSaveFile(const std::string& path, const SaveFileHeader& header,
                         const std::vector<u8>& body, u32* outChecksum = nullptr);

/// Прочитать файл: проверить магию, версию (ровно `expectedVersion` —
/// лучше честно отказать, чем прочитать со сдвигом; старше — TooOld,
/// новее — TooNew), контрольную
/// сумму и распаковать тело. `header` заполняется и при отказе по
/// версии.
SaveStatus readSaveFile(const std::string& path, u32 expectedVersion,
                        SaveFileHeader& header, std::vector<u8>& body);

} // namespace save
