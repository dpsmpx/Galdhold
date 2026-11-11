/**
 * @file world_session.h
 * @brief Сеанс мира игры: его состояние и один конвейер такта.
 *
 * Мир игры — реестр, чанки, спавнеры, правки, сутки, погода, тайники и
 * участники — собран здесь, а не в полях окна и рендера. Такт идёт
 * одним конвейером, `tick`: его зовёт игра (main.cpp, Engine), его же
 * собирают проверки без окна и без Vulkan (tools/hostcheck), и мир в
 * проверке идёт ровно тем порядком систем, что в игре (аудит
 * AA-готовности, RC-01: TEST-001, ARCH-004).
 *
 * Тело участника живёт каждый такт — и без команды (ARCH-001; решение
 * автора 30 октября 2026 «мир не стоит никогда», DECISIONS.md,
 * история): открытый экран у участника — пустая команда, а не
 * остановка его физики, дыхания и смерти. Команда несёт только
 * действия (Р3).
 *
 * Интерфейса сеанс не знает: что такт сказал участнику (добыча,
 * ловушка, тайник, подобранное, итог действия экрана), возвращается
 * отчётом, а показывает его игра.
 */
#pragma once
#include "../core/types.h"
#include "../config/playtime.h"
#include "../combat/spatial_hash.h"
#include "../ecs/registry.h"
#include "../items/item_pickup.h"
#include "../mobs/mob_def.h"
#include "../player/player.h"
#include "../player/player_command.h"
#include "../player/screen_action.h"
#include "../quests/quest.h"
#include "../save/save_manager.h"
#include "../save/world_delta.h"
#include "../sim/participants.h"
#include "../world/chunk_manager.h"
#include "../world/cues.h"
#include "../world/day_cycle.h"
#include "../world/fire.h"
#include "../world/hazards.h"
#include "../world/start_marker.h"
#include "../world/world_spec.h"
#include "../world/weather.h"
#include <memory>
#include <string>
#include <vector>

namespace mobs { class Spawner; }
namespace npc  { class NpcSpawner; }

namespace game {

/// Участник на этот такт: его тело, команда и действия из экранов.
/// Пустая команда — тело живёт без действий (экран открыт, команда
/// не пришла).
struct TickParticipant {
    player::Player*                   body = nullptr;
    player::PlayerCommand             command{};
    std::vector<player::ScreenAction> actions;
    /// Участник без тела — место, где мир живёт, хотя телу там быть не
    /// нужно (ролик: место кадра сценария, present::Presentation). Твари,
    /// жители и ловушки появляются и живут вокруг него, как вокруг
    /// участника; ни команды, ни действий, ни своего — заданий и карты — у
    /// места нет, ловушки его не задевают, клада оно не открывает. Только
    /// при body == nullptr.
    bool                              place = false;
    glm::vec3                         at{ 0.f };
};

/// Что такт сказал участнику: показывает игра, мир не ждёт.
struct ParticipantReport {
    ecs::Entity                         who{};
    /// Тело обновилось в этом такте: чанк под ним построен. Пока нет —
    /// флаги тела (смерть, уровень, деревня) прошлые, и говорить о них
    /// нечего.
    bool                                bodyUpdated = false;
    player::MineEvents                  mine{};
    /// Поставленный в этом такте блок; 0 — не ставил.
    u16                                 placed = 0;
    std::vector<player::ScreenOutcome>  outcomes;
    /// Урон ловушки за такт; 0 — не наступил.
    f32                                 trapHurt = 0.f;
    /// Докопался до тайника.
    bool                                treasure = false;
    std::vector<items::PickedUp>        pickups;
    /// Лежит рядом, а в сумке нет места (UXF-009): первый такой предмет
    /// такта; 0 — нет.
    u16                                 bagFullItem = 0;
    /// Поручения, ушедшие из журнала без сдачи: проваленные — погиб
    /// раздатчик (INTEG-001), получатель или работник; засчитанные сами
    /// — раздатчик погиб, а дело сделано (LostWhy::DoneForTheDead).
    std::vector<quests::LostQuest>      questsLost;
};

/// Что такт дал услышать и увидеть (аудит AA-готовности, RC-01): звук и
/// осколки — представлению, а не миру. Системы такта их не пускают, а
/// отдают событием (world/cues.h) — оно ложится в отчёт; игра
/// (Engine::simTick) и ролик проигрывают их после такта (game::playCues),
/// а мир без окна — проверки, soak — не пускает вовсе.
using Cue = world::Cue;

struct TickReport {
    /// По участнику — в порядке TickParticipant.
    std::vector<ParticipantReport> participants;
    bool                           dayChanged = false;
    /// Звук и осколки этого такта — по порядку, как случились.
    std::vector<Cue>               cues;
};

/// Проиграть звук и осколки отчёта такта: звук — audio::events(), осколки
/// — world::particles(). Зовут те, у кого есть окно: игра и ролик.
/// `listener` — устойчивый номер участника у этого окна: чужие личные
/// звуки (world::Cue::who) он не слышит; 0 — слышно всё (ролик).
void playCues(const TickReport& report, u64 listener = 0);

class WorldSession {
public:
    WorldSession();
    ~WorldSession();
    WorldSession(const WorldSession&) = delete;
    WorldSession& operator=(const WorldSession&) = delete;

    /// Один такт мира: ключи случайности, часы, отрастание и погода,
    /// тела участников с их командами, действия экранов, затем мир
    /// вокруг участников. tick — номер такта, dt — его длина. Первый
    /// участник — хозяин мира: вокруг него погода и первая цель.
    void tick(u64 tick, f32 dt, std::vector<TickParticipant>& who, TickReport& out);

    /// Участники глазами систем мира — из тел (sim/participants.h).
    void refreshParticipants(const std::vector<TickParticipant>& who);

    /// Построить мир этого сеанса с зерном `seed` — одна дорога для игры
    /// (Engine::makeWorld) и проверок (аудит AA-готовности, RC-01): чанки
    /// с дальностью `viewDistance` и потолком памяти `memoryBudget` (0 —
    /// без потолка), правки, спавнеры и их службы, злость босса по
    /// деревням, точка появления и знак начала пути, погода, имя мира по
    /// умолчанию. Зовётся один раз на свежем сеансе; участника заводит
    /// зовущий — в playerSpawn. Ответ — сколько чанков построила проба
    /// места появления (журнал).
    u32 build(u64 seed, i32 viewDistance, usize memoryBudget = 0);

    /// Завести участника этого мира — одна дорога для игры (первый запуск
    /// и Engine::makeWorld) и проверок: в точке появления (playerSpawn), с
    /// Записками путника в сумке (ROADMAP 3.3.5). Загрузка потом заменит
    /// сумку и полку целиком (applyLoaded).
    /// `participant` — номер участника (sim::ParticipantId; 0 — хозяин).
    void enter(player::Player& who, u32 participant = 0);

    /// Жизнь мира — общая часть build и мира ролика (present::Presentation):
    /// спавнеры тварей, ловушек и жителей, их службы в реестре и злость
    /// босса по деревням. Мир (`world`) и зерно (`worldSeed`) уже стоят.
    void populate();

    /// Записать мир сеанса с участником `who` в слот — одна дорога для
    /// игры (Engine::doSave) и проверок (RC-01).
    save::SaveStatus saveTo(save::SaveManager& mgr, const save::SaveSlot& slot,
                            const player::Player& who);

    /// Положить прочитанное сохранение на этот сеанс и участника `who` —
    /// одна дорога для игры (Engine::doLoad) и проверок (RC-01): правки,
    /// сущности, сутки, жители и тайники, затем зерно, время игры, имя из
    /// слота, место героя, снятая пауза смерти (SAVE-006), погода по
    /// месту героя и сброс того, что прошлой жизни не событие (боль,
    /// смена тира репутации). Сеанс — построенный с зерном сохранения
    /// (build); наложенное — уже не свежий мир, даже без такта: второе
    /// наложение на тот же сеанс не ложится поверх первого — его ведёт
    /// новый сеанс.
    save::SaveStatus applyLoaded(const save::SaveManager& mgr, const save::LoadedSave& loaded,
                                 player::Player& who);

    // ---- состояние одного мира ----
    //
    // Игра держит сеанс одним указателем (Engine::session_): новый мир
    // и загрузка — новый сеанс, прежний уходит целиком (ARCH-004).
    ecs::Registry                          registry;
    std::unique_ptr<world::ChunkManager>   world;
    std::unique_ptr<mobs::Spawner>         spawner;
    std::unique_ptr<hazards::TrapSpawner>  trapSpawner;
    /// Вскрытые тайники живут рядом с сохранением, а не в спавнере:
    /// это то, что в мире УЖЕ случилось.
    hazards::TreasureKeeper                treasures;
    std::unique_ptr<npc::NpcSpawner>       npcSpawner;
    save::WorldDeltaStore                  worldDelta;
    u64                                    worldSeed = 0;
    world::DayCycle                        dayCycle;
    /// Погода у мира своя; кадр её показывает (осадки, свет).
    world::Weather                         weather;
    /// Огонь мира — у сеанса, а не общий на процесс (RC-01): два сеанса
    /// (игра, ролик, проверки) не делят одно пламя. Системы берут его
    /// сервисом реестра (ecs::Registry::service<world::FireField>).
    world::FireField                       fire;
    config::PlaytimeTracker                playtime;
    combat::SpatialHash                    spatialHash;
    /// Участники глазами систем мира: чья сущность и где.
    std::vector<sim::ParticipantView>      participants_;
    f32                                    locCheckTimer_ = 0.f;   ///< цели «дойти до места»
    /// Первой цели в этом мире нет — выключатель сеанса: его ставит ролик,
    /// его герою цель ни к чему. Сам признак «выдана» — у каждого участника
    /// и едет в сохранении (quests::StoryProgress::firstSteps, INTEG-008).
    bool                                   firstStepsDone_ = false;
    /// Где встаёт новый участник этого мира (world::startPointOf).
    glm::vec3                              playerSpawn{ 4.5f, 60.f, 4.5f };
    /// Знак начала пути у точки появления (world/start_marker.h) — факт
    /// мира: лежит сервисом реестра, полевой колодец из него берёт
    /// каждый участник (Player::noticeWell).
    world::StartMarker                     startMarker;
    /// Начало пути для силы тварей по месту (mobs::DangerOrigin, LOOP-006):
    /// точка появления; лежит сервисом реестра.
    mobs::DangerOrigin                     dangerOrigin;
    /// Как игрок назвал этот мир: метаданные слота и имя выгруженного
    /// файла.
    char                                   worldName[world::WORLD_NAME_CAP] = {};
    /// Осадки, заданные извне, 0..1 (ролик: дождь сценария, Р22); меньше
    /// нуля — своя погода мира. Заданные гасят огонь вместо погоды, и
    /// своя погода тогда не считается.
    f32                                    rainOverride = -1.f;
    /// Мир построен и ещё не прожил ни такта и не принял сохранения:
    /// загрузка того же зерна не строит его второй раз (SAVE-001). Такт
    /// снимает сам; наложение сохранения снимает тот, кто накладывает.
    bool                                   fresh = true;

private:
    /// Тело участника и его команда: движение и бой, предмет из пояса,
    /// установка блока, добыча.
    void stepBody(player::Player& p, const player::PlayerCommand& c, f32 dt,
                  ParticipantReport& rep, std::vector<Cue>& cues);
    /// Мир вокруг участников: твари, жители, ловушки, тайники,
    /// подбор, бой, огонь, развитие, задания.
    void tickAround(f32 dt, std::vector<TickParticipant>& who, TickReport& out);

    std::vector<save::FloraRegrowth>    regrown_;
    /// Участники с телом — для того, что делают руки (клады).
    std::vector<sim::ParticipantView>   bodies_;
    std::vector<hazards::TreasureFind>  treasureFinds_;
    std::vector<items::PickedUp>        pickedUp_;
    std::vector<items::PickedUp>        blockedPickups_;
    std::vector<hazards::WebTear>       webTears_;
};

} // namespace game
