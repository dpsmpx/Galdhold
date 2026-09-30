/**
 * @file story.h
 * @brief Квесты: сюжетная цепочка — главы, идущие одна за другой.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/registry.h"
#include "../world/chunk_manager.h"
#include "quest_def.h"
#include <string>

namespace platform { class Assets; }
namespace data { class Errors; }

namespace quests {

/// Больше глав цепочка не держит: номер главы — u8 в сохранении, а
/// длинная цепочка — уже не путь по миру, а замена игры.
constexpr u8 STORY_CHAPTERS_MAX = 16;

/// Продвижение игрока по цепочке — компонент ECS.
///
/// Живёт на игроке, а не в глобальной переменной: сохранение пишет
/// игрока целиком, и глава едет вместе с ним. Глобальная переменная
/// пережила бы загрузку чужого сейва и соврала бы про чужой мир.
struct StoryProgress {
    u8   chapter   = 0;      ///< сколько глав ЗАВЕРШЕНО
    u32  activeId  = 0;      ///< id выданной главы, 0 — не выдана
};

/// Где цель главы. Ищет её код (генератор), а какая глава куда
/// ведёт — файл: вид задания следует из цели.
enum class StoryGoal : u8 {
    NextVillage,   ///< ближайшая деревня, кроме той, где стоят
    Blight,        ///< ближайший Чёрный лес
    Castle,        ///< ближайший замок
    Treasure,      ///< тайник под руинами
    Lair,          ///< логово: перебить тех, кто в нём водится
};

/// Глава: текст, цель и награда. Не зависит от мира — цель в мире
/// ищется при выдаче.
struct StoryChapter {
    const char*     title = "";
    const char*     text  = "";
    QuestType       type  = QuestType::Explore;
    StoryGoal       goal  = StoryGoal::NextVillage;
    QuestDifficulty difficulty = QuestDifficulty::Easy;
    QuestRewards    rewards{};
};

/// Главы из content/story.toml (DECISIONS Р8), в порядке файла.
/// Файл заменяет всё прежнее.
bool loadStory(const platform::Assets& assets, data::Errors& err);

/// Сколько глав в цепочке.
u8 storyChapterCount();

/// Глава по номеру. Номер за пределами цепочки — последняя.
const StoryChapter& storyChapter(u8 index);

/// Создать задание очередной главы.
///
/// Цель берётся ИЗ МИРА: деревня, Чёрный лес, замок, тайник и логово
/// ищутся вокруг игрока по-настоящему. Если искомого рядом нет, глава
/// не выдаётся вовсе — отправлять игрока туда, где ничего нет, хуже,
/// чем не дать задания.
///
/// @return сущность задания или недействительная, если выдавать нечего
ecs::Entity offerStoryChapter(ecs::Registry& reg,
                              world::ChunkManager& world,
                              ecs::Entity player,
                              const glm::ivec3& around);

/// Отметить главу сданной и подвинуть цепочку.
/// @return true, если это была именно сюжетная глава
bool completeStoryChapter(ecs::Registry& reg, ecs::Entity player, u32 questId);

/// Первая цель — та, ради которой игрок вообще куда-то идёт.
///
/// Без неё первые минуты выглядят так: лес, пустые руки, никого
/// вокруг и строка «текущее задание», которой нечего показать.
/// Сюжет при этом написан целиком — но его первая глава выдаётся
/// ТОЛЬКО через разговор с раздатчиком заданий, а узнать, что надо
/// искать людей, игроку было неоткуда.
///
/// Глава 0 на эту роль не годится: она ищет деревню «кроме той, в
/// которой стоим», то есть рассчитана на игрока, уже пришедшего к
/// людям. Здесь цель другая — найти людей ВООБЩЕ.
///
/// Если деревни рядом нет, целью становится дерево: топор начинается
/// с него, и это единственное, что можно сделать голыми руками.
/// Задание выдаётся сразу принятым — спрашивать разрешения не у кого.
///
/// @return сущность задания или недействительная, если журнал занят
ecs::Entity offerFirstSteps(ecs::Registry& reg,
                            world::ChunkManager& world,
                            ecs::Entity player,
                            const glm::ivec3& around);

/// Вся ли цепочка пройдена.
bool storyFinished(ecs::Registry& reg, ecs::Entity player);

} // namespace quests
