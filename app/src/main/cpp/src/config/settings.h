/**
 * @file settings.h
 * @brief Настройки, локализация, счётчик игрового времени.
 */
#pragma once
#include "../core/types.h"
#include "engine_settings.h"
#include <string>
#include <vector>

namespace config {

/// Языки, доступные в игре.
/// Экранные кнопки, положение которых игрок может менять.
/// Порядок обязан совпадать с порядком регистрации в Engine::setupButtons.
enum ButtonSlot : u8 {
    Btn_Attack = 0,
    Btn_Finisher,
    Btn_Jump,
    // Кнопки бега больше нет: бег включается двойным нажатием по
    // джойстику и живёт на том же пальце, что и направление. Слот
    // убран, а не оставлен пустым, — иначе в раскладке осталась бы
    // дырка, которую нечем занять.
    Btn_Break,
    Btn_Place,
    Btn_Interact,
    Btn_UseItem,
    Btn_Camera,
    Btn_Dash,
    // Новые слоты добавляются В КОНЕЦ, а не по смыслу. Порядок здесь
    // — это порядок ХРАНЕНИЯ: раскладка пишется в settings.cfg
    // строками `button_<N>_offset`, и вставка в середину сдвинула бы
    // все сохранённые сдвиги на один. У игрока, который двигал
    // кнопки, разъехался бы весь экран.
    Btn_Block,
    Btn_SlotCount,
};
static_assert((u32)Btn_SlotCount == 10, "BUTTON_SLOTS должен совпадать с Btn_SlotCount");

enum class Language : u8 {
    English = 0,
    Russian,
    Count
};

/// Двухбуквенный код языка ("en", "ru") — то, что пишется в settings.cfg.
const char* languageCode(Language l);
/// Название языка на нём самом — для списка в настройках.
const char* languageName(Language l);

/// Настройки игрока. Живут вне ECS — сохраняются отдельно
/// в файле settings.cfg, чтобы не зависеть от слота.

/// Настройки движка — графика и отладка кадра — лежат в базе
/// EngineSettings (engine_settings.h): их читает рендер движка, а
/// файл settings.cfg со всем вместе пишет и читает игра.
struct Settings : EngineSettings {
    /// --- Управление (ТЗ 5.2) ---
    f32  cameraSensitivity  = 1.2f;    // 0.1 .. 5.0
    /// Дальность камеры от третьего лица, блоков: её двигает щипок в
    /// середине экрана, и она переживает перезапуск.
    f32  cameraDistance     = 5.5f;    // 1 .. 10
    bool invertX            = false;
    bool invertY            = false;
    bool joystickLeftHanded = true;
    f32  joystickRadius     = 140.f;   // 80 .. 220
    f32  joystickDeadzone   = 0.15f;   // 0.05 .. 0.40
    f32  joystickOpacity    = 0.6f;    // 0.2 .. 1.0

    /// Общий масштаб экранных кнопок, 0.6 .. 1.6.
    f32  buttonScale        = 1.f;
    /// Прозрачность экранных кнопок, 0.2 .. 1.0.
    f32  buttonOpacity      = 0.85f;

    /// Пользовательские сдвиги кнопок в NDC. Индекс — ButtonSlot,
    /// см. ниже; позволяет свободно раскладывать кнопки по экрану.
    static constexpr u32 BUTTON_SLOTS = 10;
    f32  buttonOffsetX[BUTTON_SLOTS] = {};
    f32  buttonOffsetY[BUTTON_SLOTS] = {};
    /// Размер каждой кнопки поверх общего масштаба, 0.6 .. 1.6.
    /// Меняется в редакторе раскладки вместе с положением.
    f32  buttonSize[BUTTON_SLOTS] = { 1.f, 1.f, 1.f, 1.f, 1.f,
                                      1.f, 1.f, 1.f, 1.f, 1.f };

    /// --- UI ---
    f32 uiScale             = 1.0f;    // 0.85 .. 1.30
    f32 uiOpacity           = 1.0f;    // 0.4 .. 1.0
    bool showFps            = true;
    /// Координаты игрока строкой на HUD: X/Y/Z мира, чанк и блок в
    /// чанке. Отдельно от окна отладки: короткая строка нужна и без
    /// полного окна.
    bool showCoordinates    = false;

    /// --- Аудио (используется Phase 14) ---
    f32 masterVolume        = 1.0f;
    f32 musicVolume         = 0.7f;
    f32 sfxVolume           = 0.9f;

    /// --- Игровой процесс ---
    Language language       = Language::English;
    bool     autosaveEnabled = true;
    f32      autosaveInterval = 300.f;    // сек, 60 .. 900

    /// Вести ли журнал.
    ///
    /// Журнал пишется двумя системными вызовами на строку — в logcat
    /// и в файл — и растёт всю сессию. Тому, кто просто играет, он не
    /// нужен; тому, кто разбирает падение, нужен обязательно. Отсюда
    /// настройка, а не выбор за игрока.
    ///
    /// По умолчанию ВЫКЛЮЧЕН: журнал нужен тому, кто разбирает
    /// падение, и он включает его сам. Следы падения при этом не
    /// теряются: отчёт о падении пишется независимо от этого флага, а
    /// строки запуска до чтения настроек копятся в памяти и уходят в
    /// файл вместе с отчётом (см. core/crashlog.h).
    bool     logEnabled     = false;

    /// Слот мира, в котором играли в прошлый раз; -1 — ни одного.
    ///
    /// Игра начиналась новым случайным миром КАЖДЫЙ запуск: прошлый
    /// оставался в списке, но добраться до него можно было только
    /// вспомнив, в каком он слоте, и открыв его руками. Теперь мир
    /// продолжается сам, а случайный создаётся только если
    /// продолжать нечего.
    i32      lastProfile = -1;
    i32      lastSlot    = -1;

    /// ---- Валидация/нормализация ----
    void clamp();
    bool isValid() const;

    /// ---- Сериализация в файл ----
    bool save(const std::string& path) const;
    bool load(const std::string& path);
};

/// Глобальный доступ к настройкам.
Settings&       settings();
/// Настройки только для чтения. Используйте там, где менять их не нужно:
/// сигнатура сама не даст случайно записать.
const Settings& settingsConst();

/// Список поддерживаемых разрешений UI (для отладки).
struct ResolutionHint {
    u32 width;
    u32 height;
    const char* name;
};
/// Справочник типовых разрешений и соотношений сторон.
/// Нужен, чтобы проверять раскладку UI на 16:9, 18:9 и 20:9.
const std::vector<ResolutionHint>& knownResolutions();

} // namespace config
