/**
 * @file quest_def.cpp
 * @brief Квесты: шаблоны, процедурная генерация, журнал заданий.
 */
#include "quest_def.h"
#include "../core/log.h"
#include <cstring>

namespace quests {

QuestTemplateRegistry::QuestTemplateRegistry() {
    auto set = [&](QuestType t, QuestDifficulty d,
                   const char* title, const char* desc,
                   i32 minC, i32 maxC,
                   u64 xp, u32 gold, i32 rep)
    {
        auto& def = defs[(u8)t][(u8)d];
        def.type = t;
        def.difficulty = d;
        def.titlePattern = title;
        def.descPattern  = desc;
        def.minCount = minC;
        def.maxCount = maxC;
        def.baseXP = xp;
        def.baseGold = gold;
        def.baseRep = rep;
    };

    // ---------------- Kill ----------------
    //
    // Имя цели стоит ПЕРВЫМ и отделено двоеточием: «Wolf: slay 5
    // near the village.» Так у английского и русского текста
    // совпадает порядок подстановок, а имя не приходится склонять.
    // См. словарь содержимого, раздел про задания.
    set(QuestType::Kill, QuestDifficulty::Trivial,
        "Cull the %s",    "%s: slay %d near the village.",
        3, 5, 60, 10, 5);
    set(QuestType::Kill, QuestDifficulty::Easy,
        "Clear out %s",   "%s: cull %d from the surrounding lands.",
        5, 8, 150, 25, 10);
    set(QuestType::Kill, QuestDifficulty::Normal,
        "Hunt %s",        "%s: the village needs %d slain.",
        8, 12, 400, 60, 20);
    set(QuestType::Kill, QuestDifficulty::Hard,
        "Purge the %s",   "%s: eliminate %d. Beware their numbers.",
        12, 18, 900, 120, 35);
    set(QuestType::Kill, QuestDifficulty::Epic,
        "Extermination: %s", "%s: only the strongest dare face %d.",
        20, 30, 2200, 300, 60);

    // ---------------- Collect ----------------
    // Заголовок — одно «%s», без числа: форма у заголовков одна на
    // все квесты, и «Gather %d %s» её нарушал. Нарушение стоило бы
    // ровно того же, что и перепутанный порядок аргументов.
    set(QuestType::Collect, QuestDifficulty::Trivial,
        "Gather %s",      "%s: bring %d to the village elder.",
        5, 10, 80, 15, 5);
    set(QuestType::Collect, QuestDifficulty::Easy,
        "Supply %s",      "%s: the craftsmen need %d.",
        10, 20, 180, 30, 10);
    set(QuestType::Collect, QuestDifficulty::Normal,
        "Stockpile %s",   "%s: a bulk order, %d required.",
        20, 40, 450, 70, 20);
    set(QuestType::Collect, QuestDifficulty::Hard,
        "Bulk %s",        "%s: rare material, %d needed. Take care.",
        40, 70, 1000, 150, 35);
    set(QuestType::Collect, QuestDifficulty::Epic,
        "Tribute of %s",  "%s: an epic demand, %d for the cause.",
        80, 120, 2400, 320, 60);

    // ---------------- Explore ----------------
    //
    // Ни одной подстановки. В двух шаблонах из пяти здесь стояло
    // «%s», которому нечего было подставить: название копировалось
    // через snprintf(dst, "%s", pattern), подстановка не
    // происходила никогда — и процент с эс попадали игроку в
    // журнал как есть. Цель — настоящее место (башня, руина, логово,
    // вход подземелья, деревня; решение автора 21 октября 2026); что
    // это и где — словами, у места (map::questWay), поэтому шаблоны о
    // месте не говорят.
    set(QuestType::Explore, QuestDifficulty::Trivial,
        "Scout nearby",   "Go and see it with your own eyes, it is not far.",
        1, 1, 40, 8, 3);
    set(QuestType::Explore, QuestDifficulty::Easy,
        "Have a look",    "Someone saw it from afar; find it and look at it up close.",
        1, 1, 120, 20, 8);
    set(QuestType::Explore, QuestDifficulty::Normal,
        "Chart the way",  "Find the way there; it will stay on your map.",
        1, 1, 350, 55, 15);
    set(QuestType::Explore, QuestDifficulty::Hard,
        "Expedition",     "Travel far from safety to explore.",
        1, 1, 800, 110, 30);
    set(QuestType::Explore, QuestDifficulty::Epic,
        "Beyond the veil","A legendary journey awaits.",
        1, 1, 2000, 280, 55);

    // ---------------- Treasure ----------------
    //
    // Награда меньше, чем у Explore той же сложности: главная
    // награда тут в самой яме.
    set(QuestType::Treasure, QuestDifficulty::Trivial,
        "A rumour",       "Old folk speak of a cache beneath the ruins.",
        1, 1, 60, 10, 3);
    set(QuestType::Treasure, QuestDifficulty::Easy,
        "Buried under stone", "Dig down at the ruins and see what is there.",
        1, 1, 150, 24, 8);
    set(QuestType::Treasure, QuestDifficulty::Normal,
        "The sealed vault", "A walled chamber lies under the old ruins.",
        1, 1, 380, 60, 15);
    set(QuestType::Treasure, QuestDifficulty::Hard,
        "Far cache",      "The cache is far, and nobody has dug it out yet.",
        1, 1, 850, 120, 30);
    set(QuestType::Treasure, QuestDifficulty::Epic,
        "The last hoard", "A hoard nobody has reached in living memory.",
        1, 1, 2100, 300, 55);

    // ---------------- Release ----------------
    //
    // Испытание кузнеца (3.4.1, фаза 4): не раздаётся генератором — его
    // даёт объяснивший Резонанс кузнец (quests::offerResonanceTrial),
    // без награды (ответ автора 24 октября 2026); текст — этот шаблон.
    for (u8 d = 0; d < (u8)QuestDifficulty::Count; ++d)
        set(QuestType::Release, (QuestDifficulty)d,
            "The smith's trial", "Fill the steel with clean blows and turned ones, then let it go.",
            1, 1, 0, 0, 0);

    // ---------------- Defend ----------------
    //
    // Работник своей деревни на его месте (решение автора 22 октября
    // 2026): кто и где — первые две подстановки, сколько держаться —
    // третья. Число — секунды, когда стая уже вышла, а не срок от
    // взятия: до места ещё дойти, и днём, пока он работает.
    set(QuestType::Defend, QuestDifficulty::Trivial,
        "Hold the line",  "The worker is the %s, %s. When beasts come at them, hold out for %d seconds.",
        20, 30, 100, 15, 5);
    set(QuestType::Defend, QuestDifficulty::Easy,
        "Guard duty",     "The worker is the %s, %s. When beasts come at them, hold out for %d seconds.",
        30, 45, 200, 30, 10);
    set(QuestType::Defend, QuestDifficulty::Normal,
        "At the edge of the wilds", "The worker is the %s, %s. When beasts come at them, hold out for %d seconds.",
        45, 60, 500, 80, 20);
    set(QuestType::Defend, QuestDifficulty::Hard,
        "Last stand",     "The worker is the %s, %s. When beasts come at them, hold out for %d seconds.",
        60, 90, 1200, 180, 40);
    set(QuestType::Defend, QuestDifficulty::Epic,
        "Long watch",     "The worker is the %s, %s. When beasts come at them, hold out for %d seconds.",
        90, 150, 2600, 400, 70);

    // ---------------- Deliver ----------------
    //
    // Вещь со склада — жителю своей деревни, без дороги (решение автора
    // 22 октября 2026): что, сколько и кому — подстановки. Дорога
    // короткая при любой сложности, и награда ниже, чем у «принеси».
    set(QuestType::Deliver, QuestDifficulty::Trivial,
        "An errand",      "%s, %d, from the village store. It is for the %s.",
        1, 1, 40, 8, 3);
    set(QuestType::Deliver, QuestDifficulty::Easy,
        "An errand",      "%s, %d, from the village store. It is for the %s.",
        1, 1, 80, 14, 5);
    set(QuestType::Deliver, QuestDifficulty::Normal,
        "Village errand", "%s, %d, from the village store. It is for the %s.",
        1, 1, 160, 24, 8);
    set(QuestType::Deliver, QuestDifficulty::Hard,
        "Village errand", "%s, %d, from the village store. It is for the %s.",
        1, 1, 300, 40, 12);
    set(QuestType::Deliver, QuestDifficulty::Epic,
        "Village errand", "%s, %d, from the village store. It is for the %s.",
        1, 1, 500, 60, 16);

    LOGI("QuestTemplateRegistry: %u шаблонов",
         (unsigned)((u8)QuestType::Count * (u8)QuestDifficulty::Count));
}

const QuestTemplateRegistry& QuestTemplateRegistry::instance() {
    static QuestTemplateRegistry r;
    return r;
}

const QuestTemplateDef& QuestTemplateRegistry::get(QuestType t, QuestDifficulty d) const {
    u8 ti = (u8)t;
    u8 di = (u8)d;
    if (ti >= (u8)QuestType::Count) ti = 0;
    if (di >= (u8)QuestDifficulty::Count) di = 0;
    return defs[ti][di];
}

const char* questTypeName(QuestType t) {
    switch (t) {
        case QuestType::Kill:    return "Kill";
        case QuestType::Collect: return "Collect";
        case QuestType::Explore: return "Explore";
        case QuestType::Defend:  return "Defend";
        case QuestType::Deliver: return "Deliver";
        case QuestType::Treasure: return "Treasure";
        case QuestType::Release: return "Release";
        default:                 return "?";
    }
}

const char* questDifficultyName(QuestDifficulty d) {
    switch (d) {
        case QuestDifficulty::Trivial: return "Trivial";
        case QuestDifficulty::Easy:    return "Easy";
        case QuestDifficulty::Normal:  return "Normal";
        case QuestDifficulty::Hard:    return "Hard";
        case QuestDifficulty::Epic:    return "Epic";
        default:                       return "?";
    }
}

u32 questDifficultyValue(QuestDifficulty d) {
    switch (d) {
        case QuestDifficulty::Trivial: return 1;
        case QuestDifficulty::Easy:    return 2;
        case QuestDifficulty::Normal:  return 3;
        case QuestDifficulty::Hard:    return 4;
        case QuestDifficulty::Epic:    return 5;
        default:                       return 1;
    }
}

} // namespace quests
