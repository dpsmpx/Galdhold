/**
 * @file save_slot.h
 * @brief Сохранения: бинарный формат, сжатие, дельты мира, слоты.
 */
#pragma once
#include "../core/types.h"
#include <string>
#include <vector>
#include <utility>

namespace save {

/// Можно ли открыть мир слота. Видно в списке заранее, до попытки
/// открыть: мир другой версии и повреждённый выглядели как обычный и
/// пустой, а ошибка всплывала только при загрузке (DECISIONS Р19,
/// docs/direction/SAVE_COMPATIBILITY.md, 1.1).
enum class SlotState : u8 {
    Empty,          ///< в слоте ничего нет
    Ready,          ///< мир цел и читается этой версией игры
    TooOld,         ///< мир цел, но записан прошлым форматом, которого эта версия не читает
    TooNew,         ///< мир цел, но записан более новой версией игры
    OtherGenerator, ///< формат тот, а мир построен другим генератором (Р19)
    Damaged,        ///< в слоте что-то лежит, а мир не собрать
};

/// Метаданные слота — то, что показывает список слотов. Лежат в
/// манифесте каталога (world_catalog.h), и список читается без частей.
struct SlotMeta {
    /// Манифест читается, и все его части на месте — мир на диске
    /// цел, пусть и другой версии (state).
    bool exists       = false;
    SlotState state   = SlotState::Empty;
    u32  version      = 0;   ///< версия формата тел (её ведёт игра)
    /// Версия генератора мира (DECISIONS Р19) — отдельно от формата:
    /// мир хранится правками поверх генерации по зерну, и другой
    /// генератор дал бы под ними другую землю. 0 — не задана.
    u32  generator    = 0;
    /// Разметка манифеста, которой мир записан (world_catalog.h). Не
    /// та, что у этой версии, — читаются только версия и генератор.
    u32  layout       = 0;
    u32  profileId    = 0;
    u32  slotId       = 0;
    u64  seed         = 0;
    u64  timestampMs  = 0;
    u32  playtimeSec  = 0;
    u32  playerLevel  = 1;
    u32  slotChecksum = 0;   ///< контрольная сумма манифеста

    char playerName[32] = {};
    char worldName[32]  = {};

    /// Мир записан не этой версией игры: другой формат или генератор.
    bool foreign() const {
        return state == SlotState::TooOld || state == SlotState::TooNew ||
               state == SlotState::OtherGenerator;
    }
    /// Мир открывается этой версией игры. state помечает беду (другая
    /// версия, повреждён); целый мир без пометки — открывается.
    bool openable() const { return exists && !foreign(); }
    /// В слоте ничего нет: ни мира, ни его обломков.
    bool empty() const { return !exists && state != SlotState::Damaged; }
};

/// SaveSlot — каталог мира слота (DECISIONS Р10, world_catalog.h):
/// `internalDataPath/saves/p<профиль>_s<слот>/` — манифест и части.
class SaveSlot {
public:
    SaveSlot() = default;
    SaveSlot(std::string dir, u32 profile, u32 slot)
        : dir_(std::move(dir)), profile_(profile), slot_(slot) {}

    u32 profile() const { return profile_; }
    u32 slot()    const { return slot_; }

    /// Каталог слота.
    std::string path() const;
    /// В слоте есть мир: манифест читается, и все его части на месте.
    bool exists() const;
    /// В слоте хоть что-то лежит — пусть и повреждённый мир. Такой
    /// слот новому миру не отдаётся.
    bool occupied() const;

    bool readMeta(SlotMeta& out) const;
    /// Удалить мир слота целиком.
    void removeFiles() const;

private:
    std::string dir_;
    u32 profile_ = 0;
    u32 slot_    = 0;
};

/// SaveSlotManager — знает директорию, перечисляет слоты.
class SaveSlotManager {
public:
    static constexpr u32 NUM_PROFILES = 3;
    static constexpr u32 NUM_SLOTS    = 3;

    /// baseDir — ANativeActivity::internalDataPath.
    /// Создаёт `baseDir/saves/` при необходимости. version — версия
    /// формата, которую читает игра: мир другой версии в списке —
    /// SlotState::TooOld или TooNew; generator — версия генератора
    /// мира: другой — SlotState::OtherGenerator. 0 — любая.
    void init(const char* baseDir, u32 version = 0, u32 generator = 0);
    /// Состояние целого мира с манифестом этой разметки: версия
    /// формата, потом генератор.
    SlotState stateOf(const SlotMeta& m) const;

    SaveSlot slot(u32 profile, u32 slot) const;

    /// Метаданные одного слота и его состояние.
    SlotMeta scan(u32 profile, u32 slot) const;
    /// Прочитать метаданные всех 9 слотов.
    void scanAll(SlotMeta outMeta[NUM_PROFILES][NUM_SLOTS]) const;

    const std::string& savesDir()   const { return savesDir_; }
    bool               initialized()const { return initialized_; }
    u32                version()    const { return version_; }
    u32                generator()  const { return generator_; }

private:
    std::string savesDir_;
    u32         version_     = 0;
    u32         generator_   = 0;
    bool        initialized_ = false;
};

/// Какой мир открыть при запуске.
///
/// Игра начиналась новым случайным миром КАЖДЫЙ запуск: прошлый
/// оставался в списке, но добраться до него можно было только
/// вспомнив, в каком он слоте.
///
/// Отдельной функцией, а не веткой в main: решение «продолжать или
/// начинать заново» имеет ровно пять исходов — слот не задан, слот
/// вне границ, файла нет, мир не открывается этой версией (другой
/// формат или повреждён), мир на месте, — и проверить их можно
/// только тогда, когда они не вплетены в инициализацию приложения.
///
/// @return true, если продолжать есть что; outSeed — зерно того мира.
bool continueWorld(const SaveSlotManager& slots,
                   i32 lastProfile, i32 lastSlot, u64& outSeed);

/// Первый свободный слот — профиль за профилем, слот за слотом.
///
/// Туда сохраняется мир, у которого своего слота ещё нет: новый, с
/// кнопки «создать», или первый мир первого запуска. Раньше любой мир
/// писался в слот автосохранения, и новый, в котором поиграли, затирал
/// там прежний. Свободный — пустой: даже повреждённый мир в слоте
/// новому не уступает.
///
/// @return false, если свободных нет.
bool firstFreeSlot(const SaveSlotManager& slots, u32& outProfile, u32& outSlot);

/// Превью мира: изометрический снимок области вокруг игрока,
/// снятый при выгрузке мира (выход в главное меню, выход из игры).
///
/// Файл назван по ЗЕРНУ, а не по слоту. Мир в игре — это зерно:
/// выход сохраняет его в слот автосохранения, а вручную его же
/// кладут и в другие слоты. Превью по слоту пришлось бы переносить
/// за каждым сохранением и чистить за каждым импортом, а превью по
/// зерну верно для любого слота, где лежит этот мир.
///
/// Рядом с сейвами: `<savesDir>/world_<зерно, 16 hex>.png`.
std::string worldPreviewPath(const std::string& savesDir, u64 seed);

/// Удалить превью миров, которых больше нет: ни в одном слоте из
/// `keepSeeds`. Возвращает, сколько файлов удалено.
///
/// Без этого удалённый мир оставлял бы свою картинку навсегда.
u32 prunePreviews(const std::string& savesDir, const std::vector<u64>& keepSeeds);

} // namespace save
