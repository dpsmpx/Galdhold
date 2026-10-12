/**
 * @file services.h
 * @brief Платформа: службы системы — каталоги, экран, буфер обмена, выбор
 * файла, память устройства.
 */
#pragma once
#include "../core/types.h"
#include "system_info.h"
#include <string>

namespace platform {

/// То, что игре даёт система, помимо окна, ввода, звука и ассетов.
/// На Android — активность и JNI, на компьютере — SDL и файловая
/// система. Чего платформа не умеет, то возвращает false или пусто.
class Services {
public:
    virtual ~Services() = default;

    /// Каталог данных приложения: настройки, сохранения, журнал.
    virtual std::string dataDir() const = 0;
    /// Общий каталог, откуда файлы видят другие программы; пусто — его
    /// нет (хранилище не смонтировано или платформа такого не знает).
    virtual std::string sharedDir() const = 0;
    /// Плотность экрана, точек на дюйм; 0 — неизвестна.
    virtual i32 densityDpi() const = 0;
    /// Компьютер с монитором: экран дальше от глаз, чем телефон в руке,
    /// и тот же физический размер интерфейса на нём мелок.
    virtual bool desktop() const { return false; }

    /// Положить текст в буфер обмена. false — не вышло (причина — в
    /// журнале); ронять из-за этого ничего нельзя.
    virtual bool copyToClipboard(const char* text) = 0;

    /// Открыть системный выбор файла. Ответ приходит позже:
    /// takePickedFile(). false — позвать диалог не вышло вовсе.
    virtual bool openFilePicker() = 0;
    /// Забрать выбранный путь ОДИН раз; пусто — ещё не выбран или выбор
    /// отменён.
    virtual std::string takePickedFile() = 0;
    /// Ждём ли сейчас ответа от диалога.
    virtual bool filePickerPending() const = 0;

    /// Сказать игроку об ошибке, после которой приложению не жить (нет
    /// видеокарты с Vulkan), — системным окном, поверх всего; ждёт, пока
    /// его закроют. false — показать нечем: тогда остаётся журнал.
    virtual bool showFatalError(const char* title, const char* text) = 0;

    /// Память устройства и процесса — для окна отладки. Зовётся из
    /// фоновой задачи (SystemSampler), не чаще раза в секунду: на
    /// Android это вызов системной службы. По умолчанию — средствами ОС
    /// (/proc, Windows API); Android добавляет ActivityManager.
    virtual void sampleMemory(MemoryInfo& out) { readOsMemory(out); }
    /// Модель, ОС и ядра — для шапки окна отладки.
    virtual DeviceInfo deviceInfo() const { return readDeviceInfo(); }
};

/// Положить в буфер обмена файл журнала.
///
/// Транзакция Binder ограничена примерно мегабайтом на весь процесс,
/// а журнал длинной сессии перерастает его легко. Поэтому большой
/// файл берётся не целиком: начало (там условия запуска — устройство,
/// разрешение, режим показа) плюс хвост (там то, на чём всё
/// кончилось), а между ними отметка о пропуске
/// (sys::clipboardTextFromFile). Первой строкой — версия и сборка
/// (sys::logClipboardText).
bool copyFileToClipboard(Services& services, const char* path);

} // namespace platform
