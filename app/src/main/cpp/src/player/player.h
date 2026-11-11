/**
 * @file player.h
 * @brief Игрок: ввод, движение, взаимодействие с миром и NPC.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/registry.h"
#include "death_count.h"
#include "../physics/character_controller.h"
#include "../physics/raycast.h"
#include "../world/chunk_manager.h"
#include "../world/features.h"
#include "../world/start_marker.h"
#include "../combat/components.h"
#include "../combat/weapon.h"
#include "../combat/resonance.h"
#include "../combat/combat_controller.h"
#include "../combat/guard.h"
#include "../combat/spatial_hash.h"
#include "../progression/progression.h"
#include <string>
#include "../progression/skill_tree.h"
#include "../progression/abilities.h"
#include "../quests/quest.h"
#include "../factions/faction.h"
#include "../npc/dialogue.h"
#include "../items/inventory.h"
#include "../items/currency.h"
#include "../items/item_use.h"
#include "../items/tools.h"
#include <glm/glm.hpp>
#include <vector>

namespace player {

enum class CameraMode : u8 {
    ThirdPerson,
    FirstPerson,
};

struct PlayerInput {
    glm::vec2 moveAxis{0};
    bool jumpPressed = false;
    bool jumpHeld    = false;
    bool sprint      = false;
    bool crouch      = false;

    bool attackPressed = false;
    bool attackHeld    = false;
    bool finisherInput = false;
    bool dashPressed   = false;
    /// Защита — УДЕРЖАНИЕ, а не нажатие: поднял и держишь, пока
    /// нужно. Момент подъёма при этом решает всё (см. PARRY_WINDOW),
    /// поэтому важно именно удержание, а не переключатель.
    bool blockHeld     = false;

    bool interactPressed = false;

    /// Где стоит камера участника от третьего лица, метров от опорной
    /// точки (PlayerCommand::cameraBoom). Меньше нуля — не знаем: стрела
    /// считается по стене, как у камеры без сглаживания.
    f32 cameraBoom = -1.f;
};

/// Сколько секунд игрок лежит мёртвым, прежде чем вернуться.
///
/// Не ноль: мгновенный возврат не даёт понять, что случилось, —
/// экран просто прыгает. И не десять: это наказание временем, а не
/// игра.
constexpr f32 DEATH_DELAY = 2.5f;

/// ---- Цена смерти ----
///
/// Смерть стоит трёх вещей, и все три — разного рода:
///  * половина носимого золота остаётся на месте гибели и ждёт: её
///    можно вернуть, пройдя обратно через то, что убило;
///  * узелок, оставшийся с прошлой смерти и так и не поднятый,
///    пропадает — вторая смерть по дороге за ним стоит его целиком;
///  * пятая часть опыта, набранного на текущем уровне, теряется
///    насовсем. Уровень при этом не падает: отнимать выученное —
///    наказание уже не за смерть, а за игру.
///
/// Полосы у колодца полные: мёртвый и так заплатил, и заставлять его
/// ещё и стоять, пока отрастёт здоровье, — наказание ожиданием.
struct DeathCost {
    u64 gold = 0;   ///< остаётся на месте гибели
    u64 xp   = 0;   ///< теряется насовсем
};
DeathCost deathCostFor(u64 carriedGold, u64 xpIntoLevel);

/// Что сказать на кадре смерти (аудит AA-готовности, UXF-002): отчего
/// умер, чего стоило и куда вернёт. Пишет тело на такте смерти; читает
/// интерфейс, пока тело мёртвое. Только слова — игровая логика смерти
/// та же.
struct DeathNote {
    enum class Cause : u8 { Unknown = 0, Creature, Fall, Drowning, Fire, Frost, Lightning, Poison, Arcane };
    Cause cause = Cause::Unknown;
    std::string who;         ///< кто убил (Cause::Creature), на языке игрока
    u64 gold = 0;            ///< золото на месте гибели
    u64 xp = 0;              ///< опыт, унесённый смертью
    u64 burned = 0;          ///< золото прошлого узелка, пропавшее
    world::ReturnPlace back = world::ReturnPlace::Well;
};

/// На каком расстоянии от колодца он становится точкой возрождения.
///
/// Колодец — пять блоков в поперечнике, поэтому четыре: подойти надо
/// вплотную, но не выцеливать центральную клетку.
constexpr f32 WELL_TOUCH_DIST = 4.f;

/// То же для полевого колодца у точки появления: он в три блока, на
/// блок уже с каждой стороны, и подойти к нему надо на блок ближе.
constexpr f32 FIELD_WELL_TOUCH_DIST = WELL_TOUCH_DIST - 1.f;

/// Через сколько секунд мира говорить подсказку у знака начала пути:
/// первые мгновения заняты появлением мира, и слово в них теряется.
constexpr f32 START_HINT_DELAY_S = 3.f;

/// ---- Прицел от третьего лица ----
///
/// Прицел стоит выше середины экрана, на CROSSHAIR_RAISE половины его
/// высоты (поручение автора 8 октября 2026): посередине его закрывал
/// сам персонаж, и целиться приходилось в собственную спину. Луч
/// удара, добычи и установки идёт через поднятый прицел — то, что под
/// ним, то и берут. От первого лица прицел — в середине.
constexpr f32 CROSSHAIR_RAISE = 0.16f;

/// Взгляд почти отвесно вниз от третьего лица целит под ноги (автор,
/// 13 октября 2026: блок под себя было не поставить): подъём прицела
/// сходит на нет от наклона камеры AIM_DOWN_FROM до AIM_DOWN_FULL
/// (радианы, предел камеры — −1,5), и луч — уже луч середины экрана из
/// точки над героем, а не из-за плеча мимо ног. Прицел на экране
/// опускается вместе с ним (Player::crosshairRaiseNow).
constexpr f32 AIM_DOWN_FROM = -1.10f;
constexpr f32 AIM_DOWN_FULL = -1.45f;

/// Угол между взглядом камеры и лучом через поднятый прицел при
/// вертикальном угле обзора fovDeg, радианы.
f32 crosshairRaiseAngle(f32 fovDeg);

/// Цвет всплеска — первого проявления Резонанса (RGBA): холодный, не
/// как золото финишера.
constexpr u32 RESONANCE_AWAKENING_COLOR = 0x7FD8FFFFu;

/// Сколько выносливости стоит рывок.
///
/// Двадцать пять из ста: четыре рывка подряд на полной шкале, дальше
/// придётся отдышаться. Без цены рывок заменил бы ходьбу.
constexpr f32 DASH_STAMINA = 25.f;

/// ---- Бег ----
///
/// Двенадцать в секунду из ста: восемь секунд бега на полной шкале,
/// а с учётом регена — около десяти. Достаточно, чтобы убежать от
/// стаи или догнать посыльного, и мало, чтобы пересечь бегом весь
/// мир, ни разу не сбавив шаг.
constexpr f32 SPRINT_STAMINA_PER_SEC = 12.f;

/// ---- Падение ----
///
/// Обрыва в игре не было, потому что падать было не больно: с любой
/// высоты игрок приземлялся целым, и пропасть работала лифтом вниз.
///
/// Четыре блока без вреда — это высота, с которой спрыгивают, не
/// задумываясь: выход из дома, уступ, край дорожки.
constexpr f32 FALL_SAFE_BLOCKS = 4.f;

/// Урона за каждый блок сверх безопасного.
///
/// Восемь: падение с десяти блоков снимает половину сотни, с
/// семнадцати — убивает. Ровно то, что делает обрыв обрывом.
constexpr f32 FALL_DAMAGE_PER_BLOCK = 8.f;

/// Цена падения с `drop` блоков — уже за вычетом того, что погасили
/// вода и мягкая опора (physics/impact.h).
inline f32 fallDamageFor(f32 drop) {
    return drop > FALL_SAFE_BLOCKS ? (drop - FALL_SAFE_BLOCKS) * FALL_DAMAGE_PER_BLOCK
                                   : 0.f;
}

/// ---- Дыхание ----
///
/// Двадцать секунд под водой: хватит доплыть до дна озера и обратно,
/// и не хватит жить там.
constexpr f32 BREATH_SECONDS = 20.f;

/// За сколько секунд на воздухе запас восстанавливается целиком.
/// Быстро: это не наказание, а то, ради чего выныривают.
constexpr f32 BREATH_REFILL_SECONDS = 4.f;

/// Урон за глоток воды и как часто он приходит.
constexpr f32 DROWN_DAMAGE   = 6.f;
constexpr f32 DROWN_INTERVAL = 1.f;

/// До какого запаса надо отдышаться, чтобы бег включился снова.
/// Без этого порога бег дрожал бы: выносливость капнула — кнопка
/// сработала — выносливость снова ноль, и так каждый кадр.
constexpr f32 SPRINT_RESUME = 25.f;

/// ---- Добыча ----
///
/// Блок не исчезает от касания: его бьют, пока держат кнопку, и
/// сколько бить — решают блок и инструмент (items::harvestSeconds).

/// Блоки легче этого ломаются с первого кадра: факел, стекло под
/// киркой. Держать кнопку ради них незачем.
constexpr f32 MINE_INSTANT = 0.15f;
/// Как часто стучит инструмент: звук удара и крошка из-под него.
constexpr f32 MINE_HIT_PERIOD = 0.28f;
/// Сколько отпущенный блок помнит набитое. Вернулся к нему раньше —
/// продолжаешь с того же места, а не с нуля: палец соскользнул с
/// кнопки — не повод начинать заново.
constexpr f32 MINE_FORGET = 1.5f;
/// Касание короче этого — не удар, а тычок: о нём стоит сказать, что
/// добывают удержанием.
constexpr f32 MINE_TAP = 0.25f;

/// Чем занята рука, бьющая блок.
struct Mining {
    bool       active    = false;   ///< бьём прямо сейчас
    glm::ivec3 block{0};            ///< какой блок
    u16        blockType = 0;
    f32        progress  = 0.f;     ///< 0..1
    f32        seconds   = 0.f;     ///< сколько нужно на весь блок
    u16        toolItem  = 0;       ///< чем бьём (0 — рукой)
    f32        idle      = 0.f;     ///< сколько его не били
    f32        hitTimer  = 0.f;     ///< до следующего стука
    f32        holdTime  = 0.f;     ///< сколько держат кнопку
};

/// Что случилось с добычей за кадр — для звука, крошки и слова.
struct MineEvents {
    bool       hit      = false;   ///< стук по блоку
    bool       broke    = false;   ///< блок добыт
    bool       refused  = false;   ///< нажали, но взять нечем
    bool       shortTap = false;   ///< ткнули и отпустили — надо держать
    /// Обломана ветка — с куста или с дерева, которое нечем рубить
    /// (решение автора 13 октября 2026); растение стоит. broke тоже
    /// выставлен: звук и крошка — листвы.
    bool       branch   = false;
    /// Ветка — с куста, а не с дерева: куст срезают лезвием.
    bool       fromBush = false;
    /// Куст срезан лезвием (ROADMAP 3.4.14): его нет, пока не отрастёт.
    /// broke тоже выставлен.
    bool       cut      = false;
    u16        needTool = 0;       ///< чего не хватает (ITEM_NONE — не берётся ничем)
    glm::ivec3 block{0};
    glm::ivec3 face{0};            ///< грань, по которой бьют (наружу)
    u16        blockType = 0;
};

class Player {
public:
    /// `participant` — номер участника: из него устойчивый номер
    /// сущности игрока (ecs/stable_id.h), тот же в каждом сеансе.
    void init(ecs::Registry& reg, const glm::vec3& spawnPos, u32 participant = 0);

    /// Базовый апдейт без spatial hash (fallback).
    void update(world::ChunkManager& world,
                const PlayerInput& input,
                f32 dt,
                f32 cameraYaw,
                f32 cameraPitch);

    /// Phase 15: апдейт с spatial hash — используется в main.
    /// hash может быть nullptr — тогда падаем на полный перебор.
    void updateWithHash(world::ChunkManager& world,
                        const combat::SpatialHash* hash,
                        const PlayerInput& input,
                        f32 dt,
                        f32 cameraYaw,
                        f32 cameraPitch);

    glm::vec3 eyePosition() const;

    /// Откуда идёт луч прицела — точка на луче из камеры через прицел
    /// на экране, на глубине игрока.
    ///
    /// От первого лица это глаза. От третьего — не глаза: камера
    /// висит за спиной и смотрит через точку на высоте
    /// thirdPersonHeight, прицел поднят над серединой экрана
    /// (CROSSHAIR_RAISE), и луч начинается над этой точкой — на
    /// столько, на сколько поднимается к ней луч прицела из камеры
    /// (aimLift_). Луч из глаз указывал бы не туда, куда смотрит
    /// экран: обводка вставала на другой блок, чем тот, что под
    /// прицелом, — и ломался тоже он.
    glm::vec3 aimOrigin() const;

    /// Блок под прицелом: первый, который можно выбрать, — твёрдый
    /// или факел, — не дальше `reach` от точки прицела.
    physics::RayHit targetBlock(world::ChunkManager& world, f32 reach = TARGET_REACH) const;
    static constexpr f32 TARGET_REACH = 5.5f;

    /// ---- Цель взгляда (решение автора 13 октября 2026) ----
    ///
    /// Что под прицелом: существо (житель, тварь) и блок — тем же лучом,
    /// что у добычи (aimOrigin, aimDir). Считается тактом. По нему —
    /// обводка существа, подсказка «использовать» и взаимодействие:
    /// разговор, станок и алтарь только под прицелом, поиска по радиусу
    /// вокруг игрока нет.
    struct LookTarget {
        ecs::Entity     entity{};       ///< существо под прицелом; невалидна — нет
        f32             entityDist = 0.f;
        physics::RayHit block{};        ///< блок под прицелом (TARGET_REACH)
        /// Растение под прицелом, которое рвут рукой (items::plantPickable):
        /// ягоды, цветок, трава, папоротник — в INTERACT_REACH.
        bool            hasPlant = false;
        world::ChunkManager::PlantHit plant{};
    };
    const LookTarget& lookTarget() const { return look_; }
    /// Дальше — существо под прицелом не обводится.
    static constexpr f32 LOOK_RANGE = 24.f;
    /// Говорить, открыть станок или алтарь — не дальше этого по лучу.
    static constexpr f32 INTERACT_REACH = 4.f;
    /// Что из цели взгляда берёт взаимодействие: ближайшее в
    /// досягаемости из существа, растения, которое рвут рукой, и блока;
    /// существо и растение — не дальше блока под прицелом. Одно правило
    /// для такта (tryInteract) и подсказки.
    enum class InteractWith : u8 { None, Being, Block, Plant };
    static InteractWith interactWith(const LookTarget& t, f32 reach = INTERACT_REACH);
    /// Пересчитать цель взгляда — после того, как тактом посчитан прицел.
    void updateLook(world::ChunkManager& world);

    /// Что открыть интерфейсу после взаимодействия: станок или алтарь
    /// под прицелом. Симуляция отмечает, представление забирает
    /// (takeUse) — как способности и тряску камеры.
    enum class UseKind : u8 { None, Craft, Altar };
    struct PendingUse {
        UseKind kind = UseKind::None;
        u8      station = 0;   ///< crafting::StationType у ремесла
    };
    PendingUse takeUse() { const PendingUse u = pendingUse_; pendingUse_ = {}; return u; }
    /// Цель добычи: ближайшее из блока и куста на луче прицела. Куст —
    /// модель без блока (ChunkManager::bushOnRay): его клетка, грань
    /// навстречу лучу и тип LEAVES, `bush` — что это куст, `which` —
    /// какой (вид и вариант). Одна цель на добычу, рамку и выбор левой
    /// кнопки мыши.
    physics::RayHit mineTarget(world::ChunkManager& world, bool* bush = nullptr,
                               world::ChunkManager::PlantHit* which = nullptr) const;
    glm::vec3 aimDir() const { return aimDir_; }
    /// Куда смотрит камера. От первого лица — то же, что прицел; от
    /// третьего прицел выше взгляда на thirdPersonAimRaise.
    glm::vec3 lookDir() const { return lookDir_; }
    /// Где прицел на экране: доля половины высоты экрана выше середины.
    /// От первого лица — 0; от третьего — CROSSHAIR_RAISE, а при взгляде
    /// почти отвесно вниз меньше, до нуля (AIM_DOWN_FROM), и у зенита
    /// тоже меньше (луч не перевешивается за отвес): там же, куда идёт
    /// луч прицела этого такта.
    f32 crosshairRaiseNow() const;

    /// Бить блок под прицелом, пока держат кнопку.
    ///
    /// `pressed` — кнопку нажали в этом кадре, `held` — она зажата.
    /// Блок ломается, когда набито его время; тогда выпадает добыча
    /// и изнашивается инструмент.
    MineEvents mine(world::ChunkManager& world, bool pressed, bool held, f32 dt);
    /// Ставит блок и списывает его из активной ячейки пояса.
    bool tryPlaceBlock(world::ChunkManager& world, u16 blockType);

    ecs::Entity entity() const { return entity_; }

    /// Прямой доступ к реестру — нужен UI и другим системам.
    ecs::Registry* registryHandle() const { return reg_; }

    progression::Progression* progression();
    progression::SkillTree* skillTree();
    ecs::Attributes* attributes();
    quests::QuestLog* questLog();
    factions::Reputation* reputation();
    npc::ActiveDialogue* activeDialogue();

    items::Inventory* inventory();
    items::Wallet* wallet();

    const progression::DerivedStats& derived() const;

    /// Принять текущую репутацию за исходную, ничего не объявляя.
    ///
    /// Нужно после загрузки: там тиры меняются разом и не игроком, а
    /// экран «репутация у такой-то фракции теперь такая» сообщал бы о
    /// том, что случилось в прошлой жизни.
    void resyncReputationBaseline();

    /// Взаимодействие — с тем, что под прицелом и в досягаемости
    /// (INTERACT_REACH): житель — разговор, станок — ремесло, алтарь —
    /// зачарование (решение автора 13 октября 2026), растение — сорвать
    /// (ROADMAP 3.4.14).
    void tryInteract(ecs::Registry& reg, world::ChunkManager& world);

    /// Сорвано за такт (tryInteract): что за растение — для звука и
    /// движения руки. Симуляция отмечает, представление забирает, как
    /// takeUse. any = false — ничего.
    struct Gathered {
        bool              any = false;
        world::FloraKind  kind{};
        glm::vec3         at{ 0.f };
    };
    Gathered takeGathered() { const Gathered g = gathered_; gathered_ = {}; return g; }

    /// Применить предмет. Метательное бросается по направлению
    /// взгляда — для этого и нужен мир.
    items::UseResult useItem(world::ChunkManager& world, u32 slotIndex);
    /// Касание ячейки пояса прямо в игре (0..8).
    ///
    /// Ячейка становится выбранной: из неё ставятся блоки, её тратит
    /// кнопка USE. Оружие и руна надеваются сразу — в руке бывает
    /// только надетое, и выбирать его ради подсветки незачем: так пояс
    /// и становится сменой оружия на ходу. Касание уже выбранной
    /// ячейки — то же, что USE: выпить, съесть, бросить.
    /// @return что вышло; UseResult::Ok — ячейка просто выбрана
    items::UseResult tapHotbar(world::ChunkManager& world, u8 index);
    bool dropItem(u32 slotIndex);

    void setActiveHotbar(u8 idx);
    u16 selectedBlock() const;

    /// Камера
    CameraMode cameraMode = CameraMode::ThirdPerson;
    f32 thirdPersonDistance = 5.5f;
    /// Пределы дальности камеры от третьего лица, в блоках — они же
    /// метры: щипок двигает камеру между ними.
    static constexpr f32 CAM_DIST_MIN = 1.f;
    static constexpr f32 CAM_DIST_MAX = 10.f;
    /// Щипок: дальность умножается на factor и не выходит из пределов
    /// (раздвинули пальцы — factor меньше единицы, камера ближе:
    /// TouchInput::pinchZoom). Приближение на ближней дальности дальше
    /// ещё до FP_PINCH_IN — вид от первого лица (поручение автора
    /// 8 октября 2026); от первого лица отдаление (пальцы сводят)
    /// выводит в третье — на ближнюю дальность. Один щипок — одна смена вида: дрожь пальцев после
    /// смены вид не качает, следующая смена — после pinchEnded.
    void zoomCamera(f32 factor);
    /// Пальцы щипка сняты.
    void pinchEnded() { pinchPast_ = 1.f; pinchSwitched_ = false; }
    static constexpr f32 FP_PINCH_IN = 0.8f;
    /// Колесо мыши с левым Alt (решение автора 13 октября 2026): щелчок
    /// от себя — ближе в WHEEL_ZOOM раз, к себе — дальше, в тех же
    /// пределах, что щипок. Щелчок от себя на ближней дальности — вид от
    /// первого лица, щелчок к себе от первого лица — третье на ближней
    /// дальности. steps — как у controls::WheelSteps.
    void wheelCamera(i32 steps);
    static constexpr f32 WHEEL_ZOOM = 1.2f;
    /// Угол прицела над взглядом камеры от третьего лица, радианы
    /// (crosshairRaiseAngle угла обзора): ставит представление, оно
    /// знает угол обзора.
    f32 thirdPersonAimRaise = 0.f;
    f32 thirdPersonHeight   = 1.10f;
    f32 firstPersonEye      = 1.62f;

    f32 bobPhase  = 0.f;
    f32 bobAmount = 0.f;

    physics::CharacterController controller;

    combat::EquippedWeapon   equipped;
    combat::WeaponState      weaponState;
    combat::ResonanceState   resonance;
    combat::StatusEffects    statuses;
    combat::Combatant        combatant;
    combat::CombatAction     lastAction;

    /// Подсказку про парирование показываем один раз за сессию — и
    /// только после того, как игрок сам что-нибудь заблокировал.
    /// Объяснять механику до того, как она встретилась, некому.
    ///
    /// Копии самого GuardState здесь нет намеренно: рисует защиту
    /// рендер прямо по компоненту, а интерфейсу показывать нечего —
    /// поднятые руки видны на модели, а цену блока показывает полоса
    /// выносливости. Поле, в которое пишут и которое не читают, —
    /// ровно то, за чем в этом проекте следят.
    bool pendingParryHint = false;

    /// Подсказка у знака начала пути (world::startHintFor): поднимается
    /// один раз за жизнь объекта — мир создаётся с новым игроком, — а
    /// журнал её показывает и сбрасывает (main.cpp).
    world::StartHint pendingStartHint = world::StartHint::None;

    /// Финишер прозвучал — музыке пора «миг тишины» (ROADMAP 3.4.1,
    /// раздел 21). Поднимает такт, забирает представление (main.cpp):
    /// флаг такта пропал бы, если за кадр прошло два такта.
    bool pendingMusicDuck = false;

    /// Руна, которую только что положил в сумку выученный навык
    /// (0 — никакой). Без слова об этом заклинание выучено, а чем
    /// его колдовать — непонятно.
    u16 grantedRune = 0;

    /// Удар по блоку: что набито и чем.
    Mining mining;
    /// Только что ударили блок тем, чем его не взять: 1 и гаснет за
    /// полсекунды. Рамка блока в это время красная.
    f32 mineRefused = 0.f;

    /// Порванная на этом кадре паутина — рукой или инструментом
    /// (hazards::tearWebs — ногами): где, и есть ли. Тревогу поднимает
    /// main, твари — не дело игрока. Тихо срезать паутину нельзя.
    bool      webTorn = false;
    glm::vec3 webTornAt{ 0.f };

    /// Тело ждёт, пока под ним построится чанк (game::WorldSession):
    /// мир о непостроенном знает только «камень», и столкновения
    /// вытолкнули бы участника вверх.
    bool      waitingForGround = false;
    /// Последнее конечное положение — куда вернуть, если физика дала
    /// NaN (game::WorldSession, спасение из-под мира).
    glm::vec3 lastFinitePos{ 0.f };
    bool      haveFinitePos = false;

    /// Предмет, сломавшийся на этом кадре (0 — ничего). Поднимает его
    /// износ — удар, выстрел, добытый блок, — а говорит об этом main.
    u16 brokenItem = 0;
    /// Предмет, которому на этом кадре осталась десятая часть
    /// прочности: о поломке предупреждают заранее, а не после.
    u16 wornItem = 0;

    /// Броню тупят удары (combat::applyDamage), а слово о её износе
    /// говорит игрок: сверка надетого с прошлым кадром поднимает
    /// brokenItem и wornItem. Зовётся из update каждый кадр.
    void watchArmor();

    /// Новый уровень на этом такте — строкой журнала (main, 3.3.5):
    /// прежде — плашкой по центру на две секунды.
    bool justLeveledUp   = false;
    u32  lastLevelGained = 1;

    /// ---- Смерть и возвращение ----
    ///
    /// Смерти в игре не было вовсе: здоровье уходило в ноль, звучал
    /// звук, и на этом всё — игрок оставался стоять с нулём.
    bool newRespawnPoint = false; ///< поднят, когда колодец запомнен

    /// ---- Логова ----
    ///
    /// Игрок, вошедший в волчье логово, видит только волков. Без
    /// слова об этом происходящее читается как поломка спавна, а не
    /// как место со своим нравом.
    /// Выдохся ли: бег не включается, пока не отдышится. Спрашивают
    /// снаружи — интерфейсу надо гасить кнопку бега, а не оставлять
    /// её нажатой и бездействующей.
    bool winded() const { return winded_; }

    /// Захлебнулись на этом кадре: спрашивают снаружи, чтобы сказать
    /// игроку — иначе здоровье тает молча.
    bool justDrowned = false;

    /// Сколько урона снято последним падением. Ноль — обошлось.
    /// Спрашивают снаружи: об ударе о землю игроку надо сказать.
    f32 lastFallDamage = 0.f;

    /// Вошли в деревню нового уклада. Поднят на кадре входа.
    bool enteredVillage = false;
    world::VillageStyle villageStyle = world::VillageStyle::Count;

    bool enteredLair = false;             ///< поднят на кадре входа
    world::LairKind lairKind = world::LairKind::None; ///< где стоим
    bool justDied      = false;   ///< поднят на кадре смерти
    /// Сколько золота осталось на месте гибели. Нужно кадру
    /// смерти, чтобы сказать игроку цену вслух.
    u64  lostGold      = 0;
    /// Сколько опыта унесла смерть. Тоже для слова на кадре смерти.
    u64  lostXp        = 0;
    /// Сколько золота пропало с прошлым, так и не поднятым узелком.
    u64  burnedGold    = 0;
    bool justRespawned = false;   ///< поднят на кадре возвращения
    f32  deathTimer    = 0.f;     ///< сколько лежать осталось
    bool dead          = false;
    /// Кадр смерти: причина, цена, куда вернёт (UXF-002). Верен, пока
    /// dead; после возвращения — прошлой смерти.
    DeathNote deathNote;
    /// Житель отказался говорить (UXF-008): почему и при каком
    /// отношении — для строки журнала; main читает и снимает.
    npc::TalkRefusal pendingTalkRefusal = npc::TalkRefusal::None;
    factions::ReputationTier refusalTier = factions::ReputationTier::Neutral;

    /// Тир репутации сменился на этом такте — строкой журнала (main,
    /// 3.3.5): какая фракция, какой тир и в лучшую ли сторону.
    bool reputationChanged = false;
    bool reputationRose    = false;
    factions::FactionId lastRepFaction = factions::FactionId::None;
    factions::ReputationTier lastRepTier = factions::ReputationTier::Neutral;

    u16 legacySelectedBlock = world::STONE;

    /// ---- Отдача камеры ----
    ///
    /// Копится здесь, тратится камерой. Игрок — единственное место,
    /// которое уже знает и о своём попадании, и о своей боли, и о
    /// падении с обрыва; собирать эти три события в рендере значило
    /// бы дублировать их в третий раз.
    ///
    /// @return накопленную величину и обнуляет её.
    f32 takeCameraShake() {
        const f32 v = cameraShake_;
        cameraShake_ = 0.f;
        return v;
    }

    /// Принять текущее здоровье за исходное, не считая разницу
    /// уроном. Нужно после загрузки: здоровье из сейва — не событие
    /// этого кадра, и трясти камеру за урон прошлой жизни незачем.
    /// Ровно та же причина, что у resyncReputationBaseline().
    void resyncImpactBaseline();

    /// Загруженный мир — новая жизнь: павший в последнем такте перед
    /// загрузкой не остаётся павшим (combat::Slain), лежащим и ждущим
    /// возвращения; без этого метка смерти переживала загрузку, а с ней
    /// и неуязвимость (INTEG-004, проверяющий 31 октября 2026).
    /// Записанный в паузе смерти (player::DeathCount::fallen) встаёт
    /// вернувшимся — respawn, второй цены нет (SAVE-006).
    void clearDeathState(world::ChunkManager& world);
    /// Поставить тело в точку `to` сразу везде: контроллер, сущность
    /// (её место читает запись) и покой. Возвращение и спасение из-за
    /// пределов мира: запись между тактами не несёт прежнего места.
    void placeAt(const glm::vec3& to);

private:
    /// Насколько тряхнуть камеру в этом кадре, 0..1.
    f32 cameraShake_ = 0.f;

    /// Шкала Резонанса была полна на прошлом такте. Финишер даёт только
    /// новое наполнение (см. «Резонанс открывается в бою», update); до
    /// первого такта — «была»: полная шкала из сохранения ещё не новость.
    bool finisherFullSeen_ = true;
    /// Финишер в замахе: шкала уже потрачена, удар — когда left дойдёт
    /// до нуля; mult — множитель урона, form — combat::FinisherForm.
    struct PendingFinisher {
        f32  left   = 0.f;
        f32  mult   = 0.f;
        u8   form   = 0;
        bool active = false;
        bool first  = false;   ///< самый первый финишер участника (3.4.1, фаза 5)
    };
    PendingFinisher finisherPending_;
    /// Отменить замах и позу финишера: смерть, разговор. Шкала уже
    /// потрачена и не возвращается — как у сорванного удара.
    void cancelFinisher();
    /// Ступень шкалы на прошлом такте — звон новой ступени (3.4.1). До
    /// первого такта — «полная»: ступени из сохранения ещё не новость.
    u8 resonanceStackSeen_ = (u8)combat::RESONANCE_MAX_STACKS;

    /// Подсказку про парирование показывали. Живёт сессию и в сейв
    /// не идёт: вреда от второго показа в новой сессии нет, а место
    /// в формате сохранения он бы занял навсегда.
    bool parryHintShown_ = false;

    /// Подсказку у знака показывали; в сейв не идёт, как и подсказка
    /// про парирование. Ждём START_HINT_DELAY_S секунд мира.
    bool startHintShown_ = false;
    f32  startHintWait_  = START_HINT_DELAY_S;

    /// Здоровье на прошлом кадре. Иначе «сколько с меня сняли» не
    /// узнать: одним числом ecs::Health хранит только остаток.
    ///
    /// Одна точка на ВСЕ источники урона — тварь, яд, падение,
    /// утопление, лава. Ловить их поимённо значило бы завести пятое
    /// место, где перечислено, отчего игроку бывает больно.
    f32 prevHealth_ = -1.f;

    /// Где игрок в последний раз стоял на твёрдом, не в жидкости.
    /// Туда ложится узелок, если смерть пришла в лаве или за краем
    /// мира: золото, утонувшее в лаве, вернуть нельзя, и «ждёт там,
    /// где вы пали» было бы враньём.
    glm::vec3 lastFooting_{0.f};

    /// Накопить отдачу от того, что случилось за кадр.
    void noticeImpacts();

    /// Сломать блок `hit` тем, что выбрал plan, и уронить добычу.
    void harvest(world::ChunkManager& world, const physics::RayHit& hit,
                 const items::HarvestPlan& plan);
    /// Обломать ветку с куста или дерева в клетке `cell` и уронить её у
    /// грани удара `face`.
    void pullBranch(const glm::ivec3& cell, const glm::ivec3& face, bool bush);
    /// Срезать куст `bush` лезвием из plan: куста нет, пока не отрастёт,
    /// добыча — на земле, лезвие изнашивается. false — куста уже нет.
    bool cutBush(world::ChunkManager& world, const world::ChunkManager::PlantHit& bush,
                 const items::HarvestPlan& plan);
    /// Сорвать рукой растение под прицелом (look_.plant): ягоды, цветок,
    /// траву. Растение переспрашивается у мира — цель взгляда могла
    /// устареть. false — рвать уже нечего.
    bool pickPlant(world::ChunkManager& world);
    /// Ключ случайной добычи с места `cell`: добытчик, такт и место.
    u64 harvestKey(const glm::ivec3& cell) const;
    /// Ключ срока отрастания места `cell` (DECISIONS Р7): место и такт
    /// сбора — не добытчик: растению всё равно, кто его сорвал.
    u64 regrowKey(const glm::ivec3& cell) const;
    /// Уронить добычу из середины `centre`; `felled` > 1 — с кроны.
    void dropHarvest(const glm::vec3& centre, const std::vector<items::ItemStack>& drops,
                     u32 felled);

    /// Износить то, чем добыт блок или нанесён удар, и заметить
    /// поломку или близкий её край.
    void wearSlot(u32 slot, u16 amount);
    void wearWeapon(u16 amount);
    /// Запомнить износ для слова игроку: `left` — сколько осталось
    /// после, `was` — до, `maxD` — предел.
    void noticeWear(u16 itemId, u32 was, u32 left, u32 maxD);

    /// Надетое на прошлом кадре — для watchArmor.
    u16 armorItem_[items::INV_ARMOR_SLOTS]{};
    u32 armorLeft_[items::INV_ARMOR_SLOTS]{};

    /// Общая реализация для update / updateWithHash.
    void updateImpl(world::ChunkManager& world,
                    const combat::SpatialHash* hash,
                    const PlayerInput& input,
                    f32 dt,
                    f32 cameraYaw,
                    f32 cameraPitch);

    /// Списать один поставленный блок из активной ячейки пояса.
    void consumePlacedBlock(u16 blockType);

    /// Заметить смену тира репутации и поднять уведомление.
    void noticeReputationChange();

    /// Запомнить колодец под ногами как точку возвращения.
    void noticeWell(world::ChunkManager& world);

    /// Заметить, что стоим у знака начала пути, а точка возвращения —
    /// ещё он (ROADMAP 3.2.4, шаг 3).
    void noticeStartMarker();

    /// Заметить, что вошли в логово (или вышли из него).
    void noticeLair(world::ChunkManager& world);

    /// Заметить, в деревню какого уклада вошли.
    void noticeVillage(world::ChunkManager& world);

    /// Отсчитать воздух: под водой убывает, на воздухе прибывает.
    void tickBreath(f32 dt);

    /// Задохнулся: бег не включается, пока выносливость не поднимется
    /// до SPRINT_RESUME.
    bool winded_ = false;

    /// Отсчитать смерть и вернуть игрока, когда время вышло.
    void tickDeath(world::ChunkManager& world, f32 dt);
    /// Возвращение к точке возвращения с полными полосами — конец паузы
    /// смерти (tickDeath) и загрузка записи, сделанной в ней.
    void respawn(world::ChunkManager& world);
    /// Записать кадр смерти (deathNote) на такте смерти — после цены.
    void noteDeath();

    /// Как часто оглядываемся на колодцы: раз в кадр перебирать
    /// девять супер-чанков незачем, деревня на месте.
    f32 wellTimer_ = 0.f;

    /// Логово спрашиваем по тому же таймеру и по той же причине:
    /// девять супер-чанков каждый кадр — это девять запросов высоты
    /// рельефа, а логово никуда не денется за полсекунды.
    f32 lairTimer_ = 0.f;

    /// Тиры на прошлом кадре. Иначе заметить СМЕНУ нечем: сама
    /// Reputation хранит только текущее значение.
    factions::ReputationTier prevRepTiers_[(u8)factions::FactionId::Count]{};
    bool repTiersKnown_ = false;

    ecs::Registry* reg_ = nullptr;
    /// Свой устойчивый номер — хозяин личных звуков такта (world::soundFor);
    /// 0 — тело без мира.
    u64 selfId() const;
    ecs::Entity    entity_{};
    glm::vec3      aimDir_{0, 0, -1};
    LookTarget     look_{};
    PendingUse     pendingUse_{};
    Gathered       gathered_{};
    glm::vec3      lookDir_{0, 0, -1};
    /// Сдвиг точки прицела от третьего лица вверх по камере: луч через
    /// поднятый прицел проходит над головой, на дальности камеры выше
    /// неё на thirdPersonDistance · tg(угла).
    glm::vec3      aimLift_{0.f};
    /// Угол прицела над взглядом в этом такте: thirdPersonAimRaise, у
    /// отвеса вниз и вверх — меньше.
    f32            aimRaise_ = 0.f;
    f32            pinchPast_ = 1.f;
    bool           pinchSwitched_ = false;
};

} // namespace player
