/**
 * @file world_catalog.h
 * @brief Сохранение — каталог мира (DECISIONS Р10).
 *
 * Слот — каталог, а не один файл: манифест и части. Что лежит в
 * частях — участник, регион с правками, общее состояние мира, — решает
 * игра; движок отвечает за то, чтобы каталог писался частями и
 * читался целым:
 *
 *   - часть, тело которой не изменилось с прошлой записи, не
 *     переписывается: автосохранение мира, где игрок копает в одном
 *     месте, трогает один регион, а не весь мир;
 *   - изменённая часть пишется НОВЫМ файлом (`имя.поколение.vxp`,
 *     файл сохранения движка, save_file.h), прежний остаётся на месте;
 *   - манифест перечисляет, какой файл какой части принадлежит этой
 *     записи, и заменяется атомарно ПОСЛЕ того, как все части на
 *     диске. Оборванная запись оставляет прежний манифест с прежними
 *     файлами: участник одной версии и регион другой не соберутся;
 *   - файлы, на которые новый манифест не ссылается, убираются.
 *
 * При чтении каждая часть сверяется с манифестом по хешу тела: чужой
 * или подменённый файл не пройдёт, даже если он сам по себе цел.
 */
#pragma once
#include "save_file.h"
#include "save_slot.h"
#include "../core/types.h"
#include <string>
#include <vector>

namespace save {

/// Часть каталога: имя и тело. Имя — латиница в нижнем регистре,
/// цифры, `_` и `-`, до CATALOG_NAME_MAX символов: оно становится
/// именем файла, и при загрузке чужого каталога проверяется.
struct CatalogPart {
    std::string     name;
    std::vector<u8> body;
};

constexpr usize CATALOG_NAME_MAX = 48;
bool validPartName(const std::string& name);

/// Имя файла манифеста в каталоге.
constexpr const char* CATALOG_MANIFEST = "manifest.vxm";

/// Что сделала запись.
struct CatalogWriteStats {
    u32   written = 0;    ///< частей записано заново
    u32   kept    = 0;    ///< не изменились, файл прежний
    u32   removed = 0;    ///< файлов убрано
    usize bytes   = 0;    ///< тел записано, байт
};

/// Записать каталог `dir` (создаётся). meta — то, что показывает
/// список слотов, и версия формата тел (meta.version). `commit` —
/// false только в проверках: части пишутся, манифест — нет, как при
/// обрыве записи.
SaveStatus writeCatalog(const std::string& dir, const SlotMeta& meta,
                        const std::vector<CatalogPart>& parts,
                        CatalogWriteStats* stats = nullptr, bool commit = true);

/// Разметка манифеста этой версии движка (SlotMeta::layout).
u32 catalogLayout();

/// Прочитать только манифест — для списка слотов. true и манифест
/// другой разметки (out.layout != catalogLayout()) — мир другой версии
/// движка: известны только версия формата и генератора — из
/// постоянного начала манифеста, которое не меняется ни в одной
/// разметке.
bool readCatalogMeta(const std::string& dir, SlotMeta& out);

/// Прочитать каталог: манифест и все части, каждая сверена с ним.
/// Версия тел — ровно expectedVersion: старше — TooOld, новее —
/// TooNew (и по разметке манифеста). expectedGenerator — версия
/// генератора мира: другая — OtherGenerator; 0 — любая. При отказе
/// meta заполнена тем, что известно, части не читаются.
SaveStatus readCatalog(const std::string& dir, u32 expectedVersion,
                       SlotMeta& meta, std::vector<CatalogPart>& parts,
                       u32 expectedGenerator = 0);

/// Мир в каталоге целиком: манифест читается и все его части на месте.
bool catalogComplete(const std::string& dir);

/// В каталоге хоть что-то лежит — пусть и повреждённый мир.
bool catalogPresent(const std::string& dir);

/// Файлы каталога, на которые ссылается манифест, и сам манифест —
/// имена внутри каталога. Пусто — манифеста нет или он битый.
std::vector<std::string> catalogFiles(const std::string& dir);

/// Удалить каталог со всем содержимым.
void removeCatalog(const std::string& dir);

} // namespace save
