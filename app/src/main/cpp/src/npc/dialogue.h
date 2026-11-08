/**
 * @file dialogue.h
 * @brief NPC: роли, диалоги с ветвлением, поведение жителей.
 */
#pragma once
#include "../core/types.h"
#include "../world/chunk_manager.h"
#include "../ecs/registry.h"
#include "../factions/faction.h"
#include "../quests/quest_def.h"
#include "../quests/quest_generator.h"
#include "../items/item_def.h"
#include <functional>
#include <vector>
#include <string>

namespace platform { class Assets; }
namespace settlement { struct Memory; struct Situation; }
namespace data { class Errors; }

namespace npc {

/// Действие, привязанное к варианту ответа.
enum class DialogueAction : u8 {
    None = 0,
    AcceptQuest,     // взять предложенный квест
    CompleteQuest,   // сдать выполненный квест
    OpenTrade,       // открыть торговлю (Phase 12)
    OpenCraft,       // открыть крафт (Phase 12)
    Heal,            // вылечить игрока за золото
    EndDialogue,
    GiftWeapon,      // страж отдаёт первое оружие — с ним защита
    TeachParry,      // страж учит парировать
    LearnResonance,  // кузнец объяснил Резонанс (3.4.1, фазы 2–4)
    AskAround,       // «Что тут поблизости?» — житель рассказывает о месте (3.3.9)
    Atone,           // загладить вину у старосты — отметка «напал» снята (NPC-008)
};

/// Вариант ответа игрока.
struct DialogueChoice {
    std::string    text;
    DialogueAction action = DialogueAction::None;
    u32            nextNodeId = 0;   // 0 = конец
    // Условий у варианта нет: узел собирают из того, что сейчас можно
    // (задание, сдача, урок), — недоступного варианта в нём не бывает.
};

/// Узел диалога — текст от NPC + варианты ответа.
struct DialogueNode {
    u32 id = 0;
    std::string text;
    std::vector<DialogueChoice> choices;

    /// Если true — автоматически перейти по завершении (без вариантов)
    bool autoAdvance = false;
    u32  autoNext    = 0;

    /// Опционально — реакция NPC (анимация, звук). Пока — флаг.
    u8   emote = 0;
};

/// Активный диалог — состояние на игрока.
struct ActiveDialogue {
    bool        active       = false;
    u32         npcEntity    = 0;
    u32         playerEntity = 0;
    u32         currentNodeId = 0;

    /// Список узлов этого диалога — копия из шаблона,
    /// чтобы UI мог обращаться по id.
    std::vector<DialogueNode> nodes;

    /// Quest, предложенный NPC в этом диалоге (если есть).
    u32         offeredQuestEntity = 0;
    u32         offeredQuestId     = 0;

    /// Индекс выбранной опции (для подсветки)
    i32         highlightedChoice = -1;

    /// Кузнец уже заговорил о Резонансе в этой игре (3.4.1, фазы 2–4).
    /// Отказался — дальше обычный разговор: ремесло и задания у кузнеца
    /// не ждут урока; в следующий раз кузнец напомнит. Не в сохранении:
    /// живёт, пока жив участник в этом запуске.
    bool        resonanceOffered = false;

    /// Торговля, открытая из разговора: с кем и сколько ещё её держать
    /// (TRADE_HOLD_S). Пока держится, торговец стоит у прилавка
    /// (npc::inDialogue): разговор закрылся, а сделка идёт — иначе
    /// торговец уходил по распорядку посреди неё, и покупка кончалась
    /// «Торговец далеко» (проверяющий 31 октября 2026). Срок продлевает
    /// каждая сделка; ушёл участник от прилавка — торговля отпущена.
    u32         tradeNpc  = 0;
    f32         tradeHold = 0.f;

    /// Действие, которое сам диалог выполнить не может: открыть экран
    /// торговли или крафта. О существовании интерфейса диалог не
    /// знает и знать не должен, поэтому он лишь помечает намерение —
    /// главный цикл его исполняет и сбрасывает.
    ///
    /// Раньше эти две ветки просто закрывали диалог с пометкой
    /// «Phase 12», и выбор «покажи товар» не приводил ни к чему.
    DialogueAction pendingAction = DialogueAction::None;

    /// Что игрок получил за только что сданный квест.
    ///
    /// Здесь, а не в журнале: сдача идёт через диалог, и сказать
    /// «+120 золота, x2 железная руда» должен тот, кто её провёл.
    /// Молча начислить — это ровно то, из-за чего пропажу золота
    /// никто и не заметил: награда была обещана в журнале, не выдана
    /// в коде и не объявлена на экране.
    quests::GrantedRewards lastRewards{};

    DialogueNode* findNode(u32 id) {
        for (auto& n : nodes) if (n.id == id) return &n;
        return nullptr;
    }
};

/// Шаблон диалога: узлы и тот, с которого разговор начинается.
struct DialogueTemplate {
    std::vector<DialogueNode> nodes;
    u32 rootNodeId = 0;
};

/// Реестр шаблонов диалогов, привязанных к роли NPC. Тексты — из
/// файла content/dialogues.toml (DECISIONS Р8), по ключу диалога.
class DialogueRegistry {
public:
    static const DialogueRegistry& instance();
    /// Шаблон по ключу; нет такого — пустой (узлов нет).
    const DialogueTemplate& get(const char* rootKey) const;

    /// Прочитать content/dialogues.toml. Файл заменяет всё прежнее.
    static bool load(const platform::Assets& assets, data::Errors& err);
    /// Задать диалог кодом — для генераторов.
    static void define(std::string key, DialogueTemplate tmpl);

private:
    DialogueRegistry() = default;
    static DialogueRegistry& mutableInstance();
    struct Entry {
        std::string key;
        DialogueTemplate tmpl;
    };
    std::vector<Entry> entries_;
};

/// Сколько берёт целитель за полное восстановление здоровья — плата
/// идёт в казну его деревни. Одно число на текст варианта ответа и на
/// списание — иначе они разъезжаются, что уже однажды и случилось.
inline constexpr u64 HEAL_COST = 50;

/// Сколько стоит загладить вину у старосты — снять отметку «напал»
/// (NPC-008; решение автора 31 октября 2026). Плата — в казну деревни.
/// Штраф репутации за удар и убийство откуп не возвращает: он снимает
/// только то, что деревня держит на участника эти сутки.
inline constexpr u64 ATONE_COST = 60;

/// Реплики памяти жителя — раздел content/dialogues.toml: номер узла —
/// вид воспоминания и связь (memoryNode). Приветствие жителя заменяет
/// реплика того, что он помнит (startDialogue).
inline constexpr const char* MEMORY_DIALOGUE = "memories";

/// Страж учит («Первые пять минут», решение автора 8 октября 2026):
/// разговор content/dialogues.toml — тому, у кого нет защиты, с первого
/// узла (первое оружие), тому, кто не умеет парировать, — с узла урока.
inline constexpr const char* GUARD_GIFT_DIALOGUE = "guard_gift";
constexpr u32 GUARD_LESSON_NODE = 2;
/// Кузнец объясняет Резонанс — после первого проявления, один раз
/// (ROADMAP 3.4.1, раздел 5, фазы 2–4; решение автора 18 октября 2026).
inline constexpr const char* BLACKSMITH_RESONANCE_DIALOGUE = "blacksmith_resonance";

/// Разговор раздатчика при «Враждебны» (SETL-001; решение автора
/// 30 октября 2026): не торгует и не лечит, но даёт задание-искупление
/// — у репутации есть путь вверх. Узел 2 — предложение, как у старосты.
inline constexpr const char* REDEMPTION_DIALOGUE = "redemption";

/// Раздаёт ли житель задания: староста — от «Жителей», торговец — от
/// «Торговцев», лекарь — от «Магов» (SETL-001): задания поднимают
/// репутацию фракции раздатчика.
bool givesQuests(u16 npcTypeId);
/// Первое оружие от стража.
constexpr u16 GUARD_GIFT_ITEM = items::ITEM_IRON_SWORD;

/// Сколько весит воспоминание, чтобы о нём заговорили: меньше —
/// здоровается, как обычно.
constexpr u32 MEMORY_SPEAK_WEIGHT = 20;

/// Узел реплики в MEMORY_DIALOGUE по воспоминанию; 0 — говорить не о
/// чем (не помнит или слишком мало весит).
u32 memoryNode(const settlement::Memory& m);
/// Наибольший номер узла реплик памяти — проверке, что раздел полон.
constexpr u32 MEMORY_NODES = 16;

/// Реплики обстоятельств поселения — раздел content/dialogues.toml:
/// житель, которому нечего вспомнить о себе, говорит о том, чем живёт
/// деревня сейчас (settlement::situationOf; ROADMAP, «Уникальность мест
/// и встреч», шаг 3).
inline constexpr const char* SITUATION_DIALOGUE = "situation";
constexpr u32 SITUATION_NODES = 10;

/// Узел реплики в SITUATION_DIALOGUE по обстоятельствам; 0 — говорить
/// не о чем. Торговец (`trader`) при нужде в еде или товаре говорит о
/// пустом прилавке. Сильное — угроза, потом нужда; слабое — так же;
/// потом рост или упадок; последним — полные закрома (3.2.9).
u32 situationNode(const settlement::Situation& s, bool trader);

/// Вещи с историей, которые житель узнаёт у собеседника (ROADMAP
/// 3.2.11): раздел реплик и номер узла.
inline constexpr const char* KEEPSAKE_DIALOGUE = "keepsakes";
/// Узел реплики о вещи, которую житель узнаёт у участника `player`
/// (в сумке или в руке); `homeIsSliceStart` — житель из стартовой
/// деревни среза. 1 — нож пропавшего охотника: он был из этой деревни.
/// 0 — узнавать нечего. Узнанная вещь сильнее любого приветствия.
u32 keepsakeNode(ecs::Registry& reg, u32 player, bool homeIsSliceStart);

/// Реплики освобождённой деревни — раздел content/dialogues.toml (С3,
/// решение автора 18 октября 2026): после главы, что её освобождает
/// (quests::StoryChapter::freesVillage), жители говорят о победе.
inline constexpr const char* VICTORY_DIALOGUE = "victory";
constexpr u32 VICTORY_NODES = 5;
enum class NpcRole : u8;
/// Узел реплики о победе: 2 — стража (ушла с околицы), 3 — торговец,
/// 4 — раздатчик заданий; прочие — 1 или 5 по ключу жителя: у соседей
/// разные слова, у одного — всегда те же.
u32 victoryNode(NpcRole role, u64 residentKey);

/// Ответ раздатчика на сданную главу сюжета (С3): узел, который
/// разговор добавляет к своим, — его слова о главе
/// (quests::StoryChapter::reply) и следующая глава, если она есть.
constexpr u32 STORY_REPLY_NODE = 900;

/// Рассказ жителя о месте поблизости (3.3.9, шаг 11; решение автора
/// 21 октября 2026): узел, который разговор добавляет к своим по
/// «Что тут поблизости?». Ближайшее место, о котором участник не знает
/// (map::nearestUntold), — на его карту областью, со слов жителя.
/// Даль — словами, а не числом (map::distanceWord).
constexpr u32 TALE_NODE = 901;

/// Сколько секунд торговец держится у прилавка после открытия торговли
/// или последней сделки (ActiveDialogue::tradeHold).
constexpr f32 TRADE_HOLD_S = 60.f;
/// Досягаемость сделки: две досягаемости касания (player::Player::
/// INTERACT_REACH) — торговлю открывают разговором, а вокруг прилавка
/// ходят. Дальше — «Торговец далеко», и торговля отпускается.
constexpr f32 TRADE_REACH = 8.f;

/// Ответ старосты на «загладить вину» (NPC-008): принято или золота
/// мало.
constexpr u32 ATONE_NODE = 902;

/// Чем житель здоровается. Случившееся с соседом весит больше
/// сделанного игроком, а сделанное игроком — больше того, чем деревня
/// живёт: иначе зверь у околицы (он у многих деревень всегда) заглушил
/// бы «деревня помнит, что ты сделал». Победа над тем, что грозило
/// деревне, — сильнее прочих дел игрока, но не горя соседа.
enum class Greeting : u8 { Plain = 0, Memory, Deeds, Situation, Victory };
/// `memoryLine` — memoryNode, `deeds` — деревня помнит помощь этого
/// участника (Settlements::remembersHelp, INTEG-003), `situationLine` —
/// situationNode, `freed` —
/// деревня освобождена (settlement::Settlement::freed).
Greeting greetingOf(u32 memoryLine, bool deeds, u32 situationLine, bool freed = false);

inline const DialogueRegistry& dialogues() {
    return DialogueRegistry::instance();
}

// ============================================================
// Логика: начать диалог с NPC. Заполняет ActiveDialogue
// у игрока, копируя шаблон и подставляя опции квестов.
// ============================================================
/// Почему житель не станет говорить с участником — одно правило для
/// разговора, подсказки у прицела и строки отказа (аудит AA-готовности,
/// UXF-008: подсказка «Поговорить» висела над тем, кто не станет
/// говорить, а отказ был только щелчком).
enum class TalkRefusal : u8 {
    None = 0,
    Relation,   ///< отношение его фракции ниже разговора («Враждебны»)
    Attacks,    ///< «Ненависть»: фракция нападает, говорить не с кем
    Assault,    ///< участник ударил жителя этой деревни в эти сутки (NPC-008)
};
/// `tier` — отношение фракции жителя к участнику (для слов); раздатчик
/// при «Враждебны» говорит ради искупления (SETL-001) — для него None.
TalkRefusal talkRefusal(ecs::Registry& reg, u32 playerEntity, u32 npcEntity,
                        factions::ReputationTier* tier = nullptr);

/// Начинает диалог. world нужен генератору квестов: элдер
/// подбирает цель задания по реальному содержимому мира.
bool startDialogue(ecs::Registry& reg,
                   world::ChunkManager& world,
                   u32 playerEntity,
                   u32 npcEntity,
                   const char* dialogueRoot);

/// Применить выбор. Возвращает true, если диалог продолжается.
/// Если choice.action == EndDialogue — закрывает диалог.
///
/// Мир нужен сдаче задания: за сделанное для деревни в ней
/// зажигается факел, и ставится он в мир. Раньше сдача меняла
/// только числа у игрока, и деревня после его работы оставалась
/// ровно такой же, какой была.
bool applyChoice(ecs::Registry& reg,
                 world::ChunkManager& world,
                 ActiveDialogue& dlg,
                 const DialogueChoice& choice);

/// Закрыть диалог.
void endDialogue(ecs::Registry& reg, u32 playerEntity);

} // namespace npc
