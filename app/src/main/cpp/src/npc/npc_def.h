/**
 * @file npc_def.h
 * @brief NPC: роли, диалоги с ветвлением, поведение жителей.
 */
#pragma once
#include "../core/types.h"
#include "../factions/faction.h"
#include "../settlement/event.h"
#include "../physics/creature_motion.h"
#include "../combat/swing.h"
#include "../world/ai/pathfinding.h"
#include <string>
#include <vector>
#include <glm/glm.hpp>

namespace platform { class Assets; }
namespace data { class Errors; }

namespace npc {

/// Роль NPC — определяет доступные взаимодействия.
enum class NpcRole : u8 {
    Villager = 0,   // простой житель, можно поговорить
    QuestGiver,     // выдаёт квесты
    Trader,         // торгует (Phase 12)
    Blacksmith,     // кузня (Phase 12)
    Guard,          // стражник, защищает деревню
    Healer,         // лечит игрока за золото (Phase 12)
    Courier,        // идёт по дороге из деревни в деревню
    Count
};

/// Определение типа NPC.
struct NpcDef {
    /// Английское имя, оно же ключ словаря перевода. Строку держит
    /// реестр: определения приходят из файла (content/npcs.toml).
    const char* name = "";
    NpcRole     role = NpcRole::Villager;
    factions::FactionId faction = factions::FactionId::None;

    f32 maxHealth    = 0.f;
    f32 moveSpeed    = 0.f;
    f32 attackDamage = 0.f;   // для стражи
    f32 attackRange  = 0.f;
    f32 aggroRange   = 0.f;
    f32 bodyRadius   = 0.f;
    f32 bodyHeight   = 0.f;

    bool hostile = false;     // атакует ли игрока без провокации

    /// Оружие в руках, combat::WeaponId. Ноль — безоружный.
    ///
    /// Настоящее оружие из общего реестра, а не число урона в
    /// определении NPC: у стражи оттуда же берутся длина замаха,
    /// отбрасывание и скорость ударов, и правится это в одном месте
    /// на всю игру. Оснастка по нему же вешает клинок в правую руку.
    u16 weaponId = 0;

    /// Бросается ли на угрозу деревне. Стража и кузнец — да, пекарь
    /// — нет: иначе «защитники» это вся деревня разом.
    bool defender = false;

    /// Внешний вид — параметры для воксельного рендера, 0xRRGGBBAA.
    u32 bodyColor   = 0xFFFFFFFFu;
    u32 headColor   = 0xFFFFFFFFu;
    u32 accentColor = 0xFFFFFFFFu;

    /// Диалоговые ключи (используются DialogueSystem). Строку держит
    /// реестр.
    const char* dialogueRoot = "";
};

enum NpcTypeId : u16 {
    NPC_NONE = 0,
    NPC_VILLAGER,
    NPC_QUEST_GIVER,
    NPC_TRADER,
    NPC_BLACKSMITH,
    NPC_GUARD,
    NPC_HEALER,
    NPC_COURIER,
    NPC_INNKEEPER,   ///< хозяин таверны (3.2.6)
    NPC_CRAFTSMAN,   ///< мастер, хозяин мастерской (3.2.6)
    NPC_COUNT
};

/// Виды жителей.
///
/// Кто такой каждый вид — роль, фракция, здоровье, бой, цвета, — описывает
/// файл content/npcs.toml (DECISIONS Р8). Список видов остаётся в коде
/// (NpcTypeId): генератор деревень и диалоги ссылаются на конкретных.
class NpcRegistry {
public:
    static const NpcRegistry& instance();
    const NpcDef& get(u16 id) const;

    /// Имя на языке игрока.
    ///
    /// Поле `name` в определении — английский текст, он же ключ
    /// словаря содержимого. Для показа читать его напрямую нельзя.
    const char* name(u16 id) const;

    /// Описания видов из content/npcs.toml — те же правила, что у
    /// mobs::MobRegistry::load.
    static bool load(const platform::Assets& assets, data::Errors& err);

    /// Запись вида — из файла или от генератора.
    static void define(u16 id, const NpcDef& def, std::string name, std::string dialogue);

private:
    NpcRegistry();
    static NpcRegistry& mutableInstance();
    NpcDef      defs_[NPC_COUNT];
    std::string names_[NPC_COUNT];
    std::string dialogues_[NPC_COUNT];
};

inline const NpcRegistry& npcRegistry() { return NpcRegistry::instance(); }

/// Компонент ECS — NPC-сущность.
struct NpcTag {
    u16 id = NPC_NONE;

    /// Постоянный ключ особи: (super-chunk X, Z, номер в деревне).
    ///
    /// Житель не хранится в мире — он создаётся и удаляется по мере
    /// приближения игрока. Всё, что должно его пережить, опирается на
    /// этот ключ, а не на номер сущности: номер у каждого нового
    /// вселения свой. По нему же спавнер узнаёт убитых.
    u64 persistKey = 0;

    /// Поселение, жителем которого он вселён (settlement::SettlementId);
    /// NO_SETTLEMENT — ничей (а не 0: 0 — стартовая деревня). Смерть
    /// пишется туда.
    u64 home = settlement::NO_SETTLEMENT;
};

/// Житель ли он поселения (NpcTag::home).
inline bool hasHome(const NpcTag& t) { return t.home != settlement::NO_SETTLEMENT; }

/// FSM-состояние NPC
struct NpcAI {
    enum State : u8 {
        Idle = 0,
        Wander,
        Talk,
        Follow,
        Flee,
        Combat,
        Travel,     ///< посыльный идёт по дороге
        Work,       ///< работник: на место, дело, домой, сдать на склад
        Rest,       ///< вечер: у колодца, на миру
        Sleep,      ///< ночь: дома
        Dead,
    };

    State state       = Idle;
    u32   interactTarget = 0;    // игрок или другой NPC
    f32   stateTime   = 0.f;
    f32   wanderTimer = 0.f;
    glm::vec3 homePos{0};
    glm::vec3 wanderTarget{0};

    f32   attackCooldown = 0.f;
    f32   damageFlash = 0.f;
    f32   deathTimer = 0.f;

    /// Замах. Та же структура, что у тварей: правило «удар
    /// начинается раньше, чем попадает» одно на всех, кто бьёт.
    ///
    /// Раньше у жителя не было ни замаха, ни позы удара вообще:
    /// стражник рубил волка, не шевельнув рукой, и урон приходил в
    /// тот кадр, когда истекал откат.
    combat::SwingState swing{};

    /// Ноги. Считает physics::stepCreature — тем же кодом, что ходит
    /// игрок. Своей копии «коллизии» у NPC больше нет: та проверяла
    /// один столбец в центре, не знала ни ширины тела, ни потолка, ни
    /// ступеней, и житель входил в стену дома по плечи.
    physics::CreatureMotion motion{};
    f32   jumpCooldown = 0.f;

    /// Навигация. Защитник бежал к волку по прямой и утыкался в угол
    /// собственного дома; вокруг дома нужно обходить.
    std::vector<glm::ivec3> path;
    i32   pathIndex = 0;
    f32   repathCooldown = 0.f;
    world::ai::MoveParams moveParams{};
    /// Свой ритм поиска пути (world::ai::PathRhythm): общего предела
    /// поисков на такт нет.
    world::ai::PathRhythm pathRhythm{};

    /// Кого бьём. Не только у стражи: кузнец тоже защитник.
    u32   guardTarget = 0;
    /// Участник, ударивший жителя у защитника на глазах (NPC-008):
    /// пока grudgeTimer не вышел, защитник видит в нём врага — как
    /// тварь, — и любая другая угроза его не отменяет. Не сохраняется:
    /// тревога — дело минут, а отметка «напал» живёт в журнале
    /// поселения.
    u32   grudge = 0;
    f32   grudgeTimer = 0.f;
    /// От кого бежит раненый житель (NPC-008); 0 — от ближайшей угрозы.
    u32   fleeFrom = 0;
    /// Когда в последний раз искали угрозу.
    f32   scanCooldown = 0.f;
    /// Сколько ещё держаться настороже после боя, прежде чем
    /// возвращаться к своим делам.
    f32   alertTimer = 0.f;

    /// Куда идёт по дороге (Travel): караванщик и переселенец — к колодцу
    /// получателя. Дошёл до цели, а она и есть дом (homePos), — ждёт там;
    /// иначе меняет цель с домом местами и идёт обратно.
    glm::vec3 travelTarget{0};
    /// Темп пути по записи, блоков в секунду (SIM-005): караван и
    /// переселенец идут, как идёт их запись, а не своей скоростью; 0 —
    /// своей (moveSpeed).
    f32 travelSpeed = 0.f;
    /// Изломы дороги между homePos и travelTarget (settlement::
    /// roadBends): где прямая ушла бы в широкую воду, дорога её
    /// обходит, и путник идёт от излома к излому, а не напрямик через
    /// озеро. roadNext — следующий излом; все пройдены — к цели.
    /// Повернул назад — изломы в обратном порядке.
    std::vector<glm::vec3> road;
    u32 roadNext = 0;

    /// Работа (шаг 3.8): куда идёт, в каком он шаге и сколько ещё
    /// работать. Приказ даёт поселение (settlement::Settlements::
    /// workOrder), сделанное принимает оно же (deliver).
    enum WorkPhase : u8 { ToSite = 0, AtWork, Homeward };
    WorkPhase workPhase = ToSite;
    glm::vec3 workSpot{0};
    f32   workTimer = 0.f;
    /// На работника вышла стая, его прикрывают («защити», quests/
    /// errands.h): с места он не уходит, пока бой не кончится. Ставит
    /// ход задания каждый такт; не хранится.
    bool  holdAtWork = false;
    /// Когда в последний раз спрашивали приказ.
    f32   workCheck = 0.f;
    /// Сбор у колодца (ROADMAP 3.4.14, шаг 8): работа — сорвать
    /// настоящие растения у колодца и сдать собранное на склад. Цель —
    /// растение из порядка суток (Settlements::gatherTarget): клетка,
    /// вид и вариант; gatherDay — сутки последнего выхода: второй раз
    /// за утро житель не идёт. Не хранится: после загрузки или
    /// вернувшись в мир житель утром может выйти ещё раз, но сорванное за
    /// сутки держит запись (Settlement::gathered), и сверх нормы суток
    /// поселение не даст (Settlements::gatherLeft).
    bool  gathering = false;
    glm::ivec3 plantCell{0};
    u8    plantKind = 0;
    u8    plantVariant = 0;
    u8    plantsLeft = 0;
    u64   gatherDay = 0;

    /// Своё место на вечернем сборе — в кольце у колодца деревни. Ноль
    /// по Y значит «ещё не спрашивали»: место у жителя всегда одно, от
    /// его постоянного ключа, и считается один раз, а не каждый вечер
    /// заново и тем более не каждый кадр.
    glm::vec3 restSpot{0};
    /// Дошёл до места сбора или до дома: дальше стои́т, а не топчется.
    /// Отдельно от stateTime, потому что состояние он не меняет — он в
    /// нём остаётся до смены времени суток.
    bool  settled = false;

    /// Только для QuestGiver — предложенное задание, своё у каждого
    /// участника (Р3): «Разведка» строится по карте того, кто спросил, и
    /// второму житель предложит место, которого не знает он. Участник —
    /// устойчивый номер его тела (Registry::stableId).
    struct QuestOffer {
        u64 who   = 0;
        u32 quest = 0;
    };
    std::vector<QuestOffer> offers;
    u32 offeredTo(u64 who) const {
        for (const QuestOffer& o : offers)
            if (o.who == who) return o.quest;
        return 0;
    }
    /// Предложить `quest` участнику `who`; 0 — снять предложение.
    void offerTo(u64 who, u32 quest) {
        std::erase_if(offers, [&](const QuestOffer& o) { return o.who == who; });
        if (quest != 0) offers.push_back({ who, quest });
    }
    /// Снять предложение этого задания у всех, кому оно сделано.
    void forgetOffer(u32 quest) {
        std::erase_if(offers, [&](const QuestOffer& o) { return o.quest == quest; });
    }
    f32   offerCooldown = 0.f;
    // «В разговоре» — не флаг жителя, а разговор участника
    // (ActiveDialogue: active и npcEntity — этот житель, npc::inDialogue).
    // Флаг ставился и не снимался нигде: житель, с которым поговорили,
    // застывал до ухода из мира, страж не защищал деревню (аудит
    // AA-готовности, NPC-001).
};

} // namespace npc
