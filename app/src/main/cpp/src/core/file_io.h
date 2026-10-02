/**
 * @file file_io.h
 * @brief Файлы и каталоги одинаково на всех платформах: пути в UTF-8.
 *
 * Пути в движке и игре — строки UTF-8. POSIX понимает их как есть, а
 * узкие функции Windows (`fopen`, `mkdir`, `opendir`) читают путь в
 * кодировке системы: в русской Windows это CP1251, и каталог данных
 * пользователя «Борис» для них не существует. Поэтому всё, что
 * открывает, создаёт, заменяет и перечисляет файлы, идёт через эти
 * функции: на Windows они переводят путь в UTF-16 и зовут широкие
 * функции системы.
 *
 * Отдельно — замена файла. Запись сохранений и настроек идёт во
 * временный файл, который потом подменяет старый. POSIX `rename` это
 * и делает, а на Windows `rename` на существующий файл отказывает:
 * сохранение записалось бы ровно один раз.
 *
 * Журнал и отчёт о падении (crashlog) сюда не ходят: им нужны
 * функции, безопасные в обработчике сигнала.
 */
#pragma once
#include "types.h"
#include <cstdio>
#include <string>
#include <vector>

namespace sys {

/// Открыть файл, как `std::fopen`. nullptr — не открылся.
std::FILE* openFile(const char* path, const char* mode);

/// Создать каталог. true — создан или уже есть именно каталог.
bool makeDir(const char* path);

/// Создать каталог со всеми недостающими родителями (`mkdir -p`).
bool makeDirs(const char* path);

bool isDir(const char* path);
bool isFile(const char* path);

/// Дописать буфер `std::FILE` и сбросить файл на диск. Без сброса
/// подмена файла переживает убийство процесса, но не сбой питания.
bool flushToDisk(std::FILE* f);

/// Сбросить на диск сам каталог: переименование в нём переживает сбой
/// питания только после этого. Где так нельзя (Windows), — ничего не
/// делает: подмену там сбрасывает replaceFile.
void syncDir(const char* path);

/// Подменить `to` файлом `from`; `to` может не существовать. Ни при
/// каком исходе нет момента, когда `to` нет вовсе. false — не вышло,
/// `from` остался на месте.
bool replaceFile(const char* from, const char* to);

/// Удалить файл. true — удалён.
bool removeFile(const char* path);

/// Удалить пустой каталог. true — удалён.
bool removeDir(const char* path);

/// Имена в каталоге без «.» и «..», в порядке системы. false — каталог
/// не открылся (тогда `out` пуст).
bool listDir(const char* path, std::vector<std::string>& out);

} // namespace sys
