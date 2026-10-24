/**
 * @file quest_text.cpp
 * @brief Квесты: шаблоны, процедурная генерация, журнал заданий.
 */
#include "quest_def.h"
#include "story.h"
#include "../config/localization.h"
#include "../items/item_def.h"
#include "../mobs/mob_def.h"
#include "../settlement/profession.h"
#include <string>

namespace quests {

namespace {

/// Текст двух первых целей.
///
/// Здесь, а не в story.cpp, по той же причине, по какой здесь лежит
/// и всё остальное: текст задания собирается в одном месте, и чтобы
/// узнать, что увидит игрок, не нужно ходить по трём файлам.
constexpr const char* FIRST_VILLAGE_TITLE = "Find people";
constexpr const char* FIRST_VILLAGE_DESC  =
    "There is a village somewhere near. Reach it and talk to "
    "whoever lives there.";
constexpr const char* FIRST_WOOD_TITLE = "The first tree";
constexpr const char* FIRST_WOOD_DESC  =
    "Nobody is in sight. Break leaves for sticks and gravel for "
    "flint, make a flint hatchet and fell a tree: everything else "
    "starts with wood.";

/// На какой глубине замурован тайник. Одно число на генератор ям и
/// на строчку «закопано на N блоков вглубь».
constexpr i32 TREASURE_DEPTH = 6;

const char* firstStepTitle(QuestTextSource s) {
    return s == QuestTextSource::FirstStepVillage ? FIRST_VILLAGE_TITLE
                                                  : FIRST_WOOD_TITLE;
}
const char* firstStepDesc(QuestTextSource s) {
    return s == QuestTextSource::FirstStepVillage ? FIRST_VILLAGE_DESC
                                                  : FIRST_WOOD_DESC;
}

/// Ремесло жителя, к которому дело, — строчными: «для кузнеца», а не
/// «для Кузнеца».
std::string partnerName(const Quest& q) {
    const u8 job = q.partnerJob < (u8)settlement::Profession::Count ? q.partnerJob : 0;
    return config::lowercase(config::tr(settlement::professions().get((settlement::Profession)job).name));
}

/// Где работник работает — словами с предлогом.
const char* workPlaceWords(const Quest& q) {
    const u8 job = q.partnerJob < (u8)settlement::Profession::Count ? q.partnerJob : 0;
    switch (settlement::professions().get((settlement::Profession)job).site) {
        case settlement::SiteKind::Field:  return "at the field";
        case settlement::SiteKind::Forest: return "in the woods";
        case settlement::SiteKind::Mine:   return "at the mine";
        case settlement::SiteKind::Hunt:   return "in the hunting grounds";
        default:                           return "at the field";
    }
}

/// Причина поручения — первой фразой рассказа (ROADMAP 3.2.1, шаг 9):
/// что случилось в деревне, а потом — что сделать. Пусто — причины нет.
std::string causeWords(const Quest& q) {
    switch (q.cause) {
        case QuestCause::Need:
            return items::items().isFood(q.tmpl.targetItemId)
                 ? std::string(config::tr("The storehouse is short of food."))
                 : config::trf("The village is running out of %s.",
                               items::items().name(q.tmpl.targetItemId));
        case QuestCause::Beasts:
            return config::tr("Beasts from a den nearby come to the fence at night.");
        case QuestCause::Violence:
            return config::tr("One of the villagers was killed, and people are afraid to go out to work alone.");
        case QuestCause::Roads:
            return config::tr("A caravan to the neighbours never arrived: the road is not safe.");
        default:
            return {};
    }
}

/// Описание обычного поручения по шаблону.
std::string generatedDescription(const Quest& q);

} // namespace

const char* blockTargetName(u16 blockId) {
    const u16 itemId = items::items().blockToItem(blockId);
    if (itemId == items::ITEM_NONE) return config::tr("materials");
    return items::items().name(itemId);
}

const char* collectTargetName(const Quest& q) {
    if (q.tmpl.targetItemId != items::ITEM_NONE) return items::items().name(q.tmpl.targetItemId);
    return blockTargetName(q.tmpl.targetBlockId);
}

std::string questTitle(const Quest& q) {
    switch (q.textSource) {
        case QuestTextSource::Story:
            return config::tr(storyTitleOf(q));
        case QuestTextSource::FirstStepVillage:
        case QuestTextSource::FirstStepWood:
            return config::tr(firstStepTitle(q.textSource));
        default: break;
    }

    const auto& def = questTemplates().get(q.tmpl.type, q.tmpl.difficulty);

    // Имя подставляется только туда, где шаблон его ждёт. У «дойти»,
    // «докопаться», «защитить» и «отнести» цель — место или срок, а
    // не имя, и названия у них без подстановок вовсе.
    switch (q.tmpl.type) {
        case QuestType::Kill:
            return config::trf(def.titlePattern,
                               mobs::mobRegistry().name(q.tmpl.targetMobId));
        case QuestType::Collect:
            return config::trf(def.titlePattern, collectTargetName(q));
        default:
            return config::tr(def.titlePattern);
    }
}

std::string questShortTitle(const Quest& q) {
    if (q.textSource != QuestTextSource::Generated) return questTitle(q);
    switch (q.tmpl.type) {
        case QuestType::Kill:    return mobs::mobRegistry().name(q.tmpl.targetMobId);
        case QuestType::Collect: return collectTargetName(q);
        default:                 return questTitle(q);
    }
}

std::string questDescription(const Quest& q) {
    switch (q.textSource) {
        case QuestTextSource::Story: {
            // К рассказу главы дописывается то, что от игрока
            // требуется на деле: сколько бить или что принести. Текст
            // главы — это история, а не задание, и без этой строки
            // игрок читает красивое и не понимает, что ему делать.
            // Куда идти — не здесь: словами, у места (map::questWay;
            // решение автора 21 октября 2026 — без координат).
            std::string s = config::tr(storyTextOf(q));
            if (q.tmpl.type == QuestType::Kill) {
                s += ' ';
                s += config::trf("Need %d.", q.tmpl.requiredCount);
            } else if (q.tmpl.type == QuestType::Collect) {
                s += ' ';
                s += config::trf("Bring: %s, %d.", collectTargetName(q), q.tmpl.requiredCount);
            }
            return s;
        }
        case QuestTextSource::FirstStepVillage:
        case QuestTextSource::FirstStepWood:
            return config::tr(firstStepDesc(q.textSource));
        default: break;
    }

    // Причина — первой фразой, потом что сделать.
    const std::string why = causeWords(q);
    return why.empty() ? generatedDescription(q) : why + ' ' + generatedDescription(q);
}

namespace {

std::string generatedDescription(const Quest& q) {
    const auto& def = questTemplates().get(q.tmpl.type, q.tmpl.difficulty);
    const i32 count = q.tmpl.requiredCount;

    switch (q.tmpl.type) {
        case QuestType::Kill:
            return config::trf(def.descPattern,
                               mobs::mobRegistry().name(q.tmpl.targetMobId),
                               count);
        case QuestType::Collect:
            return config::trf(def.descPattern, collectTargetName(q), count);
        case QuestType::Defend: {
            std::string s = config::trf(def.descPattern, partnerName(q).c_str(),
                                        config::tr(workPlaceWords(q)), count);
            s += ' ';
            s += config::tr("Come by day: with you there, they will go out to work.");
            return s;
        }
        case QuestType::Deliver:
            return config::trf(def.descPattern, items::items().name(q.tmpl.targetItemId), count,
                               partnerName(q).c_str());

        case QuestType::Treasure: {
            // Глубину называем отдельно: без неё игрок стоит на
            // нужном месте и не понимает, что копать надо вниз. Где
            // руина — словами, у места (map::questWay).
            std::string s = config::tr(def.descPattern);
            s += ' ';
            s += config::trf("Buried %d blocks under the ruin.", TREASURE_DEPTH);
            return s;
        }
        default:
            return config::tr(def.descPattern);
    }
}

} // namespace

} // namespace quests
