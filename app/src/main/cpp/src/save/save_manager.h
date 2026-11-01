/**
 * @file save_manager.h
 * @brief Сохранения: бинарный формат, сжатие, дельты мира, слоты.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/registry.h"
#include "../world/chunk_manager.h"
#include "../world/day_cycle.h"
#include "../mobs/spawner.h"
#include "../npc/npc_spawner.h"
#include "../sim/command_queue.h"
#include "../world/hazards.h"
#include "save_export.h"
#include "save_file.h"
#include "save_format.h"
#include "save_slot.h"
#include "world_catalog.h"
#include "world_delta.h"
#include <vector>

namespace config { enum class StrKey : u16; }

namespace save {

/// Версия формата сейва Galdhold — того, что лежит в теле файла.
/// Сам файл (заголовок, сжатие, сумма) — движковый, save_file.h.
///
/// История:
///   1 — первоначальный формат
///   2 — добавлено время суток в начало тела; слотов инвентаря
///       стало 42 вместо 41 (второй слот аксессуара)
///   3 — список убитых NPC пишется постоянными ключами по 8 байт
///       (был u32 из другого набора полей) и наконец применяется
///       при загрузке
///   4 — точка возвращения игрока (тронутый колодец)
///   5 — список вскрытых тайников. Без него клад наполнялся бы
///       заново при каждой загрузке: докопался, вышел, загрузился —
///       и копай то же место снова.
///   6 — глава сюжетной цепочки. Без неё загрузившийся начинал бы
///       цепочку заново, и первая глава вела бы его в деревню, из
///       которой он вышел десять глав назад.
///   7 — состав файла не менялся, а мир — менялся. В генерацию
///       пришли хребты: у того же зерна теперь другой рельеф. Сейв
///       хранит ИЗМЕНЁННЫЕ блоки, а не весь мир, и старый файл лёг
///       бы поверх новой земли: дом повис бы в воздухе, погреб
///       оказался бы в скале. Честный отказ лучше такой загрузки,
///       поэтому версия поднята, хотя формат прежний.
///   8..10 — подобранное золото и постоянные ключи раздатчиков
///       заданий.
///   11 — состав файла прежний, мир — нет, как и в седьмой: реки
///       стали гидросетью с озёрами, долинами и дельтами, и у того
///       же зерна другая земля вдоль воды. Правки игрока старого
///       файла легли бы на неё мимо. Заодно правка, вернувшая клетку
///       к сгенерированному, больше не пишется вовсе.
///   12 — побеждённые боссы (после вскрытых тайников). Заодно мир
///       снова другой: рельеф по масштабам и растения записями.
///   13 — счёт смертей игрока; атрибуты начинаются с нуля, и
///       свободные очки выводятся из уровня.
///   14 — износ предметов: у ячеек сумки, оружия в руке и лежащего
///       на земле.
///   15 — задание помнит квестодателя и владельца устойчивыми
///       номерами (ecs/stable_id.h), а не номерами сущностей.
///   16 — вместо списка убитых жителей — отклонения поселений
///       (settlement::Settlements): умершие, склад, время пересчёта.
///   17 — поселения живут по суткам: сохраняются только те, в
///       которые вмешались, — целиком, с местами добычи и голодом.
///   18 — у поселения журнал событий с причинами.
///   19 — слот — каталог мира (world_catalog.h, DECISIONS Р10): часть
///       «world» (время, тайники, боссы, предметы на земле), часть
///       участника «participant_<номер>» и регионы «region_<x>_<z>» —
///       правки вокселей и поселения, в которые вмешались.
///   20 — у поселения региона караваны в пути (шаг 4.4) и переселение
///       (шаг 4.7): кто из базы ушёл, кто пришёл, кто в пути.
///   21 — у участника полученные способности и первое проявление
///       Резонанса (progression::Abilities, «Первые пять минут»); у
///       мира — сработавшие засады и нападение на стартовую деревню.
///   22 — у участника библиотека прочитанных книг (books::Library,
///       ROADMAP 3.3.7).
///   23 — у правок региона правки растений: сорванное и срезанное со
///       временем мира, когда отрастёт (save::FloraMod, ROADMAP 3.4.14);
///       у задания «принеси» — цель-предмет (собранное).
///   24 — у жителя личный запас (settlement::Resident::own, ROADMAP
///       3.2.9): у жителей базы — в отклонениях поселения, у пришлых и
///       переселенцев в пути — вместе с ними.
///   25 — состав файла прежний, мир — нет, как в седьмой: подземелье
///       — раскладкой по зерну с комнатами, ветвями и залом с колоннами
///       (world::dungeonLayout, ROADMAP 3.2.10). Правки старого файла
///       легли бы на другие ходы.
///   26 — у сумки ячейка пояса (items::ACC_BELT, ROADMAP 3.2.11):
///       ячеек 43, старый файл прочитался бы со сдвигом.
///   27 — аудит связности (18 октября 2026): в части мира — вычищенные
///       гарнизоны (Spawner::clearedGarrisons), у предмета на земле —
///       зачарование и признаки; у участника очки навыков — от уровня
///       (progression::syncSkillPoints), в файле только ранги дерева.
///   28 — у поселения день освобождения (settlement::Settlement::freed,
///       С3): после главы, что освобождает деревню, угроз у неё нет.
///   29 — у участника карта (map::KnownMap, ROADMAP 3.3.9): открытые
///       места и исследованная земля.
///   30 — у открытого места — кто о нём рассказал (KnownPlace::toldBy,
///       рассказы жителей, 3.3.9, шаг 11).
///   31 — фракций три: разбойники и дикие убраны; у задания — дело к
///       жителю: деревня, житель, его ремесло, ход «защити»; у поселения
///       — сутки последнего «доставь» (3.2.8).
///   32 — у задания нет срока: его длина и остаток не пишутся; у
///       гарнизонов — павшие по местам (Spawner::slainGarrisonSeats).
///   33 — у задания причина и её ключ (quests::QuestCause, 3.2.1,
///       шаг 9); в журнале поселения — событие ответа (Answered).
///   34 — у поселения сорванное жителями у всех на глазах в
///       незакрытые сутки (Settlement::gatherDay, gathered; 3.4.14,
///       шаг 8).
///   35 — у карты участника свои метки (map::Marker, ROADMAP 3.3.11):
///       номер следующей и метки — номер, название, цвет, колонка.
///   36 — у предмета на земле — чей это узелок смерти (ItemPickup::
///       deathOf, INTEG-005): флаг 4 и устойчивый номер участника.
///   37 — у поселения — жители, принявшие дело погибшего (Deviation::
///       heirs, SETL-004): ключ и роль; у жителя целиком — флаг 4
///       «принял дело»; в журнале — события Assaulted, Atoned
///       (NPC-008) и Inherited.
///
/// Загрузчик отвергает файлы другой версии: лучше честно сказать
/// «не поддерживается», чем прочитать данные со сдвигом.
constexpr u32 SAVE_VERSION = 37;

/// Что сказать игроку, если мир не открылся (`writing` = false) или
/// не записался (true): строка из таблиц (config::T) с тем, что
/// случилось и что делать. statusString — для журнала.
config::StrKey problemText(SaveStatus st, bool writing);

/// Почему мир не выгрузился в файл или не загрузился из него — строка
/// из таблиц: transferStatusString движка — для журнала, по-русски.
config::StrKey transferText(TransferStatus st);

/// Регион каталога мира — квадрат из стольких чанков: 1024 × 1024
/// блока, шестнадцать поселений. Правки в одном месте переписывают
/// при сохранении один регион, а не все.
constexpr i32 REGION_CHUNKS = 32;

/// Сохранение, прочитанное с диска целиком и разобранное в черновик:
/// каталог сверен с манифестом, каждая часть прочиталась. Применить
/// его к живому миру — уже не ошибка формата (SaveManager::apply).
struct LoadedSave {
    SlotMeta                 meta;
    std::vector<CatalogPart> parts;
    /// Открыто прошлое поколение: текущее не читается или не
    /// разбирается (SAVE-004). Загрузке — сказать игроку и, открыв мир,
    /// сделать прошлое текущим (SaveManager::promotePrevious).
    bool                     previous = false;
};

/// Разобрать части сохранения в черновик — пустой реестр, свои правки,
/// поселения и тайники; живой мир не трогается. Это и есть проверка
/// SaveManager::read после сверки каталога, тем же кодом, что потом
/// применяет apply(); её же зовёт фаззинг (tools/fuzz), чтобы гонять
/// ровно тот разбор, что у загрузки.
SaveStatus checkParts(const std::vector<CatalogPart>& parts);

/// SaveManager — высокоуровневый API.
///
///   SaveManager mgr;
///   mgr.init(internalDataPath);
///   mgr.save(slot, world, registry, playerEntity, deltas, seed, playtime);
///   mgr.load(slot, world, registry, playerEntity, deltas, &seed, &playtime);
///
/// Загрузка в открытый мир — двумя шагами: read() читает и проверяет,
/// ничего не трогая, apply() кладёт прочитанное в мир. Между ними мир
/// перестраивается под зерно сохранения: неудачная загрузка не должна
/// успеть заменить открытый мир (DECISIONS Р19).
class SaveManager {
public:
    void init(const char* baseDir);

    SaveSlotManager&       slots()       { return slotMgr_; }
    const SaveSlotManager& slots() const { return slotMgr_; }

    // Сохранить всё состояние в слот.
    /// day — игровые сутки: сохраняются, чтобы загруженный мир
    /// продолжился в то же время суток, а не с рассвета.
    SaveStatus save(const SaveSlot& slot,
                    world::ChunkManager& world,
                    ecs::Registry& registry,
                    ecs::Entity playerEntity,
                    const WorldDeltaStore& deltas,
                    u64 worldSeed,
                    u32 playtimeSec,
                    const world::DayCycle& day,
                    const npc::NpcSpawner& npcSpawner,
                    const hazards::TreasureKeeper& treasures,
                    const char* worldName = nullptr,
                    const mobs::Spawner* mobSpawner = nullptr);

    /// Прочитать сохранение слота целиком и разобрать его в черновик
    /// — без мира, игрока и спавнеров. Не Ok — сохранение не
    /// открывается, и ничего живого при этом не тронуто. Единственное
    /// общее, что задевает разбор, — счётчик номеров заданий
    /// (quests::ensureQuestIdAbove): он только растёт, и номер выше
    /// нужного вреда не делает.
    /// Текущее поколение повреждено — не читается или не разбирается,
    /// — а прошлое цело: открывается прошлое, out.previous (SAVE-004).
    SaveStatus read(const SaveSlot& slot, LoadedSave& out) const;

    /// Сделать прошлое поколение слота текущим — после того как мир,
    /// открытый из прошлого (LoadedSave::previous), лёг в игру.
    bool promotePrevious(const SaveSlot& slot) const;

    /// Положить прочитанное read() в мир. world должен быть уже создан
    /// с зерном сохранения (in.meta.seed).
    SaveStatus apply(const LoadedSave& in,
                     world::ChunkManager& world,
                     ecs::Registry& registry,
                     ecs::Entity playerEntity,
                     WorldDeltaStore& deltas,
                     u64* outSeed,
                     u32* outPlaytimeSec,
                     world::DayCycle* outDay,
                     npc::NpcSpawner& npcSpawner,
                     hazards::TreasureKeeper& treasures,
                     mobs::Spawner* mobSpawner = nullptr) const;

    /// Загрузить состояние: read() и apply(). world должен быть уже
    /// создан с тем же seed.
    SaveStatus load(const SaveSlot& slot,
                    world::ChunkManager& world,
                    ecs::Registry& registry,
                    ecs::Entity playerEntity,
                    WorldDeltaStore& deltas,
                    u64* outSeed,
                    u32* outPlaytimeSec,
                    world::DayCycle* outDay,
                    npc::NpcSpawner& npcSpawner,
                    hazards::TreasureKeeper& treasures,
                    mobs::Spawner* mobSpawner = nullptr);

    /// ---- Автосейв — в служебный слот (profile=2, slot=2). ----
    static constexpr u32 AUTOSAVE_PROFILE = 2;
    static constexpr u32 AUTOSAVE_SLOT    = 2;

    SaveSlot autosaveSlot() const {
        return slotMgr_.slot(AUTOSAVE_PROFILE, AUTOSAVE_SLOT);
    }

    /// Прочитать только метаданные слота.
    SaveStatus peekMeta(const SaveSlot& slot, SlotMeta& out) const;

private:
    SaveSlotManager slotMgr_;
    bool            initialized_ = false;
};

} // namespace save
