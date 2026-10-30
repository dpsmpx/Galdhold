// ============================================================
// src/main.cpp — точка входа Galdhold. Фазы 1–15.
// ============================================================

#if defined(__ANDROID__)
#include <android_native_app_glue.h>
#endif

#include <array>
#include <chrono>
#include <memory>
#include <vector>
#include <cmath>
#include <cstdio>
#include <functional>
#include <thread>
#include <ctime>
#include <string>
#include <algorithm>
#include <atomic>

#include "core/clipboard.h"
#include "core/debug_metrics.h"
#include "core/log_ring.h"
#include "core/file_io.h"
#include "core/fixed_step.h"
#include "core/frame_pacer.h"
#include "core/log.h"
#include "core/job_system.h"
#include "core/math.h"
#include "core/orientation.h"
#include "debug/game_metrics.h"
#include "debug/debug_report.h"
#include "ui/hud_resources.h"
#include "platform/system_info.h"
#include "entity/locomotion.h"
#include "entity/motion.h"

#include "config/settings.h"
#include "config/settings_sweep.h"
#include "config/localization.h"
#include "config/playtime.h"

#include "input/touch.h"
#include "input/touch_layout.h"

#include "vk/vk_context.h"

#include "world/chunk_manager.h"
#include "world/block_types.h"
#include "content/content.h"
#include "platform/app.h"
#if defined(__ANDROID__)
#include "platform/android/android_file_picker.h"
#include "platform/android/android_runner.h"
#include <jni.h>
#else
#include "platform/headless/headless_runner.h"
#include <cstdlib>
#include <cstring>
#if !defined(VOXEL_NO_SDL)
#include "platform/sdl/sdl_platform.h"
#endif
#endif
#include "world/enchant_altar.h"
#include "world/gen_layers.h"
#include "world/day_cycle.h"

#include "render/render_system.h"
#include "render/mesh_builder.h"
#include "render/entity_layer.h"
#include "render/iso_snapshot.h"
#include "render/iso_png.h"
#include "ui/preview_atlas.h"
#include "ui/control_icons.h"
#include "ui/logo_icon.h"
#include "render/iso_save.h"

#include "books/book.h"
#include "map/known_map.h"
#include "map/place_words.h"
#include "player/player.h"
#include "player/player_command.h"
#include "player/screen_action.h"
#include "present/presentation.h"
#include "physics/raycast.h"
#include "physics/collision.h"

#include "mobs/spawner.h"
#include "world/hazards.h"
#include "settlement/situation.h"
#include "world/fire.h"
#include "world/spawn.h"
#include "world/start_marker.h"
#include "world/slice.h"
#include "world/weather.h"
#include "world/precipitation.h"
#include "world/particles.h"
#include "combat/focus.h"
#include "combat/hurt_marks.h"
#include "world/world_spec.h"
#include "save/save_export.h"
#include "mobs/mob_ai.h"
#include "mobs/boss_profile.h"

#include "combat/projectile.h"
#include "combat/status_effects.h"
#include "combat/weapon.h"
#include "combat/hit_detection.h"
#include "controls/desktop_controls.h"
#include "controls/bindings.h"
#include "combat/spatial_hash.h"

#include "progression/progression.h"

#include "quests/quest.h"
#include "quests/story.h"
#include "quests/errands.h"
#include "factions/faction.h"
#include "npc/npc_spawner.h"
#include "npc/npc_ai.h"
#include "npc/dialogue.h"

#include "items/gathering.h"
#include "items/item_pickup.h"
#include "items/throwable.h"
#include "items/item_use.h"
#include "items/item_def.h"
#include "items/inventory.h"
#include "items/currency.h"

#include "crafting/crafting.h"
#include "crafting/recipe.h"

#include "trade/trade.h"

#include "audio/audio_engine.h"
#include "audio/music.h"
#include "audio/audio_events.h"

#include "save/save_manager.h"
#include "save/save_inventory.h"

#include "ui/ui_system.h"

#include "ecs/registry.h"
#include "ecs/components.h"
#include "ecs/interpolation.h"
#include "sim/command_queue.h"
#include "sim/participants.h"

// Музыкальный трек места вычисляется сложением: номер биома или
// уклада прибавляется к номеру первого трека блока. Значит, порядок
// в audio::SoundId обязан совпадать с порядком в мире — и это
// единственное место, где о такой связи вообще можно узнать.
static_assert((u32)world::BIOME_COUNT == audio::MUSIC_BIOME_COUNT,
              "у каждого биома должен быть свой трек");
static_assert((u32)world::VillageStyle::Count == audio::MUSIC_VILLAGE_COUNT,
              "у каждого уклада деревни должен быть свой трек");
static_assert((u32)world::Ocean  == 0u && (u32)world::Blight  == 11u,
              "порядок биомов в BiomeId сменился — переберите таблицу музыки");
static_assert((u32)world::VillageStyle::Farmstead == 0u &&
              (u32)world::VillageStyle::Woodland  == 3u,
              "порядок укладов сменился — переберите таблицу музыки");

// Отпечаток сборки: заголовок пишется на КАЖДУЮ сборку (см.
// cmake/build_sha.cmake). Через __has_include — чтобы хостовые
// инструменты, собирающие этот файл без CMake, не падали.
#if defined(__has_include)
#  if __has_include("build_sha.h")
#    include "build_sha.h"
#  endif
#endif
#ifdef VOXEL_BUILD_SHA
static constexpr const char* BUILD_STAMP = VOXEL_BUILD_SHA;
#else
static constexpr const char* BUILD_STAMP = nullptr;   // собрано без CMake
#endif
// Версия ГГГГ.ММ.ДД.N (CLAUDE.md, «Версия игры») — тем же заголовком:
// главное меню пишет её мелко внизу полосы.
#ifdef VOXEL_BUILD_VERSION
static constexpr const char* BUILD_VERSION = VOXEL_BUILD_VERSION;
#else
static constexpr const char* BUILD_VERSION = "";      // собрано без CMake
#endif

using namespace ecs;
namespace cfg = config;

/// Без видеокарты с Vulkan 1.1 игре нечем рисовать. Прежде окно так и
/// оставалось чёрным, а без драйвера на Windows программа не
/// запускалась вовсе — с системным окном про vulkan-1.dll и советом
/// переустановить её. Теперь — словами, на языке игрока. true —
/// сказали; показать нечем (Android) — остаётся журнал.
static bool tellNoVulkan(platform::Services& services) {
    const char* text = cfg::T(cfg::StrKey::Start_NoVulkan);
    LOGE("игроку: %s", text);
    return services.showFatalError("Galdhold", text);
}


/// Разрешение снимка: предпросмотр и итог.
///
/// Разведены намеренно. Предпросмотр обязан быть быстрым — его
/// пересобирают на каждое нажатие; итог обязан быть подробным — его
/// потом рассматривают. Двенадцать пикселей на блок дают для сотни
/// блоков картинку около 1700x1900: воксель читается, а файл не
/// разрастается до десятков мегабайт.
constexpr f32 ISO_PREVIEW_PX_PER_BLOCK = 3.f;
constexpr u32 ISO_PREVIEW_MAX_SIDE     = 512;
constexpr f32 ISO_FINAL_PX_PER_BLOCK   = 12.f;
/// Потолок стороны итоговой картинки. Больше 8192 не даёт ни один
/// разумный телефон (maxImageDimension2D), да и PNG такого размера
/// уже неудобен; при превышении уменьшается масштаб, а не область.
constexpr u32 ISO_FINAL_MAX_SIDE       = 8192;

// ---- Превью мира ----
//
// Снимается тем же IsoSnapshot при выгрузке мира: выход в главное
// меню и выход из игры. Область — 64x64 блока вокруг игрока; четыре
// пикселя на блок дают картинку около 360 точек в ширину: на
// карточке мира больше не нужно, а файл выходит в сотню килобайт.
constexpr i32 WORLD_PREVIEW_BLOCKS       = 64;
constexpr f32 WORLD_PREVIEW_PX_PER_BLOCK = 4.f;
constexpr u32 WORLD_PREVIEW_MAX_SIDE     = 512;
/// Сколько можно ждать снимок при выгрузке. Система даёт закрытию
/// окна считанные секунды, и часть из них уже съело сохранение:
/// превью, не успевшее за это время, не стоит зависшего закрытия.
constexpr f32 WORLD_PREVIEW_MAX_SEC      = 2.0f;

// ---- Облёт камеры в главном меню ----
//
// Камера третьего лица, только ведёт её не палец, а время: медленный
// круг около игрока, чуть сверху. Та же камера и то же столкновение с
// миром, что в игре, — в скалу она не заходит, а в тесноте
// подходит ближе.
constexpr f32 MENU_ORBIT_RAD_PER_SEC = 0.045f;  ///< круг за ~2,3 минуты
constexpr f32 MENU_ORBIT_DIST        = 12.f;
constexpr f32 MENU_ORBIT_HEIGHT      = 2.5f;
constexpr f32 MENU_ORBIT_PITCH       = -0.30f;
/// Ночью меню показывает утро того же мира: тёмный фон под меню —
/// это пустой экран, а не атмосфера.
constexpr f32 MENU_NIGHT_SHOW_TIME   = 0.30f;

struct Engine final : platform::App {
    /// Платформа даёт окно, службы, ассеты и звуковой вывод; живут они
    /// дольше игры.
    explicit Engine(const platform::Host& host)
        : window_(host.window), services_(host.services),
          assets_(host.assets), audioOut_(host.audio) {}

    vk::Context                            vk;
    /// Программный предел частоты кадров (config::framePacing).
    core::FramePacer                       pacer;
    /// Как идёт кадр сейчас и при какой частоте экрана это посчитано:
    /// экран сменился (окно на другом мониторе, другой режим экрана) —
    /// посчитать заново.
    cfg::FramePacing                       pacing_{};
    /// pacing_ уже настраивался в этом запуске (applyFrameRate): смена
    /// синхронизации после этого — действие игрока.
    bool                                   pacingKnown_ = false;
    f32                                    pacingRefreshHz_ = -1.f;
    /// Часы такта симуляции (DECISIONS Р7): физика, ИИ, бой и мир
    /// идут ровными тактами, кадр — как получится.
    core::FixedStep                        simClock_;
    /// Доля между прошлым и текущим тактом, на которую рисуются
    /// существа, предметы и камера (ecs/interpolation.h). Вне игры — 1.
    f32                                    drawAlpha_ = 1.f;
    /// Где был игрок до последнего такта: камера идёт за ним между
    /// тактами так же, как его модель.
    glm::vec3                              prevPlayerPos_{ 0.f };
    /// Такты идут и прошлые положения что-то значат. Сбрасывается
    /// меню, роликом и стендом: пока тактов нет, мир может смениться.
    bool                                   simSettled_ = false;
    /// Команды участников на такты (sim/command_queue.h). Пока
    /// участник один — хозяин мира с вводом этого устройства.
    sim::CommandQueue<player::PlayerCommand> commands_;
    /// Действия из экранов (player/screen_action.h): экран кладёт их
    /// сюда в кадре, такт ставит в очередь и исполняет.
    std::vector<player::ScreenAction>        pendingActions_;
    sim::CommandQueue<player::ScreenAction>  screenActions_;
    /// Участники глазами систем мира (sim/participants.h): чья
    /// сущность и где. Пока — один хозяин мира, `player`; гости
    /// появятся на этапе кооператива, а мир уже живёт вокруг всех из
    /// списка.
    std::vector<sim::ParticipantView>      participants_;
    std::vector<glm::vec3>                 participantCenters_;
    /// Окно, в которое рисуем, — его даёт платформа.
    platform::Window&                      window_;
    input::TouchInput                      touch;
    ecs::Registry                          registry;
    std::unique_ptr<world::ChunkManager>   world;
    std::unique_ptr<render::RenderSystem>  render;
    /// Galdhold в кадре движка: существа, предметы, снаряды, свечение
    /// (render/entity_layer.h). Кадр движка зовёт его в своих местах.
    render::EntityLayer                    entityLayer_;
    /// Кого и в каком мире показывает интерфейс поверх кадра: игрока в
    /// игре и меню, героя в ролике.
    player::Player*                        overlayPlayer_ = nullptr;
    world::ChunkManager*                   overlayWorld_ = nullptr;
    /// Свет, который знает только игра: факел в руке, огонь.
    std::vector<render::PointLight>        gameLights_;
    std::unique_ptr<player::Player>        player;
    std::unique_ptr<ui::UiSystem>          ui;
    std::unique_ptr<mobs::Spawner>         spawner;
    std::unique_ptr<hazards::TrapSpawner>  trapSpawner;
    /// Вскрытые тайники живут рядом с сохранением, а не в спавнере:
    /// это то, что в мире УЖЕ случилось.
    hazards::TreasureKeeper                treasures;
    std::vector<hazards::TreasureFind>     treasureFinds_;   ///< кто что нашёл за такт
    std::unique_ptr<npc::NpcSpawner>       npcSpawner;

    save::SaveManager                      saveMgr;
    save::WorldDeltaStore                  worldDelta;
    /// Отросшее за такт (WorldDeltaStore::regrow) — буфер, чтобы не
    /// заводить вектор каждый такт.
    std::vector<save::FloraRegrowth>       regrown_;

    // Phase 14/15: audio
    audio::MusicDirector                   musicDirector;
    audio::MusicContext                    musicCtx;
    /// Биом под игроком, обновляется вместе с остальной обстановкой.
    u32                                    cachedBiome_ = (u32)world::Plains;
    f32                                    footstepTimer = 0.f;

    // Phase 15: spatial hash
    combat::SpatialHash                    spatialHash;

    // ---- Изометрический снимок мира ----
    //
    // Живёт рядом с рендером, но не внутри него: у снимка своя цель,
    // свой командный буфер и своя очередь работ, и в кадровый путь
    // он не встраивается (см. render/iso_snapshot.h).
    render::IsoSnapshot                    isoSnap;
    bool                                   isoReady_ = false;
    /// Текстура предпросмотра: картинка снимка, показанная в
    /// интерфейсе. Пересоздаётся при каждом новом предпросмотре —
    /// она маленькая, и держать под неё отдельный путь обновления
    /// дороже, чем создать заново.
    vk::Texture2D                          isoPreviewTex;
    /// Что заказано сейчас: предпросмотр или итоговый снимок.
    bool                                   isoCapturing_ = false;

    // ---- Слои генерации мира (экран ui::Screen::GenLayers) ----
    /// Расчёт карты слоёв. Идёт задачей в фоне со СВОИМ генератором по
    /// зерну мира: чужой генератор мира мог бы уйти из-под задачи
    /// (выход в меню, новый мир), а свой живёт, пока жива задача, —
    /// её держит shared_ptr. Плитки гидросети он считает заново: это
    /// секунда-другая, для отладочного вида приемлемо.
    struct GenLayerJob {
        std::atomic<bool> cancel{false};
        std::atomic<bool> done{false};
        std::atomic<i32>  rows{0};
        bool ok = false;
        u64 seed = 0;
        i32 cx = 0, cz = 0, px = 0, scale = 1;
        std::unique_ptr<world::TerrainGenerator> gen;
        world::GenLayerGrid grid;
    };
    std::shared_ptr<GenLayerJob>           genJob_;     ///< считается
    std::shared_ptr<GenLayerJob>           genDone_;    ///< посчитана, показана
    u32                                    genShownLayer_ = ~0u;
    u32                                    genRecenterSeen_ = ~0u;
    /// Картинка слоя в интерфейсе. Как у снимка: пересоздаётся на
    /// каждую перекраску.
    vk::Texture2D                          genLayerTex;
    /// Сторона карты слоёв, пиксели: 256 при 2..16 блоках на пиксель —
    /// от 512 до 4096 блоков вокруг игрока.
    static constexpr i32                   GEN_LAYER_PX = 256;

    // ---- Главное меню ----
    /// Сутки, которые видит меню: копия игровых, идущая сама по себе.
    /// Игровые в меню стоят — сидение в меню не должно сдвигать время
    /// мира, которое потом уйдёт в сохранение.
    world::DayCycle                        menuDay_;
    /// Угол облёта камеры меню.
    f32                                    menuYaw_ = 0.f;
    /// Окно пересоздано посреди игры (приложение сворачивали): после
    /// него возвращаемся в игру, а не в меню.
    bool                                   resumeInGame_ = false;
    /// Окно ушло, а движок остался: устройство, мир, звук ждут
    /// onWindowInit (см. «Жизненный цикл окна»).
    bool                                   suspended_ = false;

    // ---- Презентация ----
    /// Ролик по отдельному миру: живёт, пока открыт его экран (см.
    /// updatePresentation). Мир игрока на это время выгружен из памяти
    /// и видеопамяти и строится заново, когда ролик закрыт.
    std::unique_ptr<present::Presentation> presentation_;
    /// Атлас превью миров (ui/preview_atlas.h) и надо ли его
    /// пересобрать. Собирается, только когда открыт экран миров: это
    /// чтение PNG и ожидание GPU, в игре им делать нечего.
    vk::Texture2D                          worldPreviewTex;
    bool                                   previewsDirty_ = true;

    /// Зерно текущего мира. Настоящее значение берётся при входе в
    /// мир: до него мира нет, а ноль — честное «никакого».
    u64  worldSeed      = 0;

    /// Игровые сутки: спавн мобов, солнце, цвет неба, ассортимент
    /// торговцев. Сохраняются вместе с миром.
    world::DayCycle                        dayCycle;

    /// Погода: циклоны, тучи, осадки, радуга.
    ///
    /// Отдельно сохранять её нечего: она выводится из зерна мира и
    /// времени, а то и другое сейв уже помнит.
    world::Weather                         weather;

    /// Капли и снежинки вокруг игрока.
    world::Precipitation                   precip;
    /// Их же в виде инстансов — буфер живёт между кадрами, чтобы не
    /// выделять память шестьдесят раз в секунду.
    std::vector<render::BoxInstance>       precipInstances;
    std::vector<render::BoxInstance>       particleInstances;

    cfg::PlaytimeTracker playtime;
    f32  autosaveTimer  = 0.f;

    u32  lastSaveProfile = 0;
    u32  lastSaveSlot    = 0;

    /// Слот, в котором живёт открытый мир: туда пишут выход в меню,
    /// закрытие окна, автосейв и быстрое сохранение. Нет — мир ещё ни
    /// разу не сохраняли, и первое сохранение займёт первый свободный
    /// слот (saveWorld).
    ///
    /// Раньше всё это писалось в слот автосохранения: новый мир, в
    /// котором поиграли, затирал там прежний, если того не сохранили
    /// вручную.
    struct WorldHome { bool valid = false; u32 profile = 0, slot = 0; };
    WorldHome home_;
    /// Мир переехал в другой слот (или остался без своего). Интерфейс
    /// должен знать, какой слот — его: экран сохранения не затирает
    /// чужой мир молча и знает, где откат (docs/audits/UI_UX_AUDIT_V1.md,
    /// И1).
    void setHome(WorldHome h) {
        home_ = h;
        if (ui) {
            ui->homeProfile = h.valid ? (i32)h.profile : -1;
            ui->homeSlot    = h.valid ? (i32)h.slot    : -1;
        }
    }

    std::string settingsPath;
    /// Службы системы: каталоги, плотность экрана, буфер обмена и
    /// выбор файла. На Android — через активность и JNI.
    platform::Services& services_;
    /// Ассеты APK (шейдеры): через них рендер и интерфейс грузят SPIR-V.
    const platform::Assets& assets_;
    /// Звуковой вывод AAudio: в него микширует audio::engine().
    platform::AudioOutput& audioOut_;
    std::string internalDataPath;
    /// Общее хранилище: оттуда выгруженный мир видят другие
    /// программы. Система оставляет путь пустым, если хранилище на
    /// момент запуска не смонтировано, — это нормально, каталог
    /// подбирается и без него.
    std::string externalDataPath;

    /// Как игрок назвал текущий мир. Попадает в метаданные слота и
    /// в имя выгруженного файла.
    char worldName[world::WORLD_NAME_CAP] = {};

    /// Какой из выгруженных файлов возьмёт запасной путь загрузки.
    ///
    /// Нужен только там, где системного диалога нет вовсе.
    u32 importPick = 0;

    /// В какой слот ляжет мир, который сейчас выбирают.
    struct ImportTarget { u32 profile = 0; u32 slot = 0; };
    ImportTarget importInto{};

    /// Профиль слота, который продолжаем при запуске; -1 — начинаем
    /// новый мир. Сам слот берётся из настроек — здесь только
    /// признак, что продолжать есть что.
    i32 continueSlot = -1;

    glm::vec2 cameraYawPitch{ 0.f, -0.35f };
    glm::vec3 playerSpawn{ 4.5f, 60.f, 4.5f };
    /// Знак начала пути у точки появления (world/start_marker.h) — факт
    /// мира: лежит сервисом реестра, полевой колодец из него берёт
    /// каждый участник (Player::noticeWell).
    world::StartMarker startMarker;

    u32 btnJump_    = 0;
    u32 btnDash_    = 0;
    u32 btnBreak_   = 0;
    u32 btnPlace_   = 0;
    u32 btnCamera_  = 0;
    u32 btnAttack_  = 0;
    u32 btnBlock_   = 0;
    u32 btnFinisher_= 0;
    u32 btnInteract_= 0;
    u32 btnUseItem_ = 0;

    /// id кнопок по слотам настроек — для применения раскладки.
    u32 buttonIds_[cfg::Settings::BUTTON_SLOTS] = {};
    /// Версия раскладки HUD, по которой стоят кнопки (placeButtons).
    u32 placedHudLayout_ = 0;

    // ---- Мышь на компьютере (К5, W3) ----
    //
    // Мышь нажимает те же экранные кнопки, что палец и геймпад
    // (TouchInput::injectGamepadButton): новые устройства — новые
    // источники команд, а не новая логика (Р3).
    /// Последний указатель — мышь, а не палец: только тогда курсор
    /// захватывается.
    bool mouseLast_ = false;
    /// Что держит кнопка мыши: действие раскладки, а у удара — и
    /// экранную кнопку, которую он нажал (удар или добыча — по месту).
    /// Отпускание — туда же, куда нажатие, как бы ни сменилась раскладка
    /// и цель под прицелом.
    controls::MouseHolds mouseHolds_;
    controls::WheelSteps wheel_{};

    // ---- Клавиши и кнопки по раскладке игрока (К5, W4) ----
    controls::Bindings binds_ = controls::Bindings::defaults();
    /// Какие действия сейчас держат (клавишей или кнопкой геймпада).
    std::array<bool, controls::ACTION_COUNT> held_{};
    /// Стики геймпада после мёртвой зоны: складываются с клавишами
    /// движения и взгляда каждый кадр (injectSticks).
    glm::vec2 padMove_{ 0.f }, padLook_{ 0.f };
    /// Select в игре (3.5.6): держат ли его и вели ли при этом стиком —
    /// тогда отпускание не меняет вид.
    bool padCameraHeld_ = false, padCameraZoomed_ = false;
    /// Дальность камеры стиком: во столько e раз за секунду при полном
    /// наклоне — от метра до десяти за пару секунд.
    static constexpr f32 PAD_CAMERA_ZOOM_RATE = 1.2f;

    // ---- Меню клавиатурой и геймпадом (К5, W6) ----
    /// Сторона, которую держат стрелкой или крестовиной; стик — сам.
    i32  navKey_ = controls::NAV_NONE;
    controls::MenuNavRepeat navRepeat_{};
    bool shiftHeld_ = false;
    /// Левый Alt зажат: колесо двигает камеру, а не пояс.
    bool altHeld_ = false;

    bool evJump_    = false;
    bool evBreak_   = false;
    bool evPlace_   = false;
    bool evAttack_  = false;
    bool evFinish_  = false;
    bool evInteract_= false;
    bool evUseItem_ = false;
    bool evDash_    = false;
    bool evBlock_   = false;

    /// Подсказку «добывают удержанием» показывали: один раз за сессию.
    bool mineHoldHintShown_ = false;
    /// Первая ветка рукой: сказать, что ствол валит топор.
    bool branchHintShown_ = false;
    /// Первая ветка с куста: сказать, что куст срезают лезвием.
    bool bushHintShown_ = false;
    /// Подобранное за кадр — для строки «+3 Камень».
    std::vector<items::PickedUp> pickedUp_;

    bool running     = false;
    bool initialized = false;

    /// Мир под игроком ещё генерируется — физику держим выключенной.
    bool waitingForGround = false;

    // ------------------------------------------------------------
    // Счётчики редких задач.
    //
    // Не всё в кадре нужно считать каждый кадр. Выбор музыкального
    // трека, индикатор загрузки и отметка «дошёл до места» меняются
    // единицы раз в минуту, а стоят обхода пулов ECS, десятков чтений
    // вокселей и восьми десятков поисков чанка под общим замком —
    // шестьдесят раз в секунду.
    //
    // Полями, а не статическими переменными внутри функции: те
    // переживали смену мира, и первый кадр нового отсчитывал время от
    // чужого значения.
    // ------------------------------------------------------------
    f32  ambienceTimer_    = 1e9f;   ///< музыкальный контекст, 4 раза в секунду
    f32  loadProgressTimer_= 1e9f;   ///< индикатор загрузки, 4 раза в секунду
    f32  locCheckTimer_    = 0.f;    ///< цели квестов «дойти до места»
    /// Первая цель выдана. Без неё первые минуты — лес, пустые руки
    /// и строка «текущее задание», которой нечего показать.
    bool firstStepsDone_   = false;
    /// Последнее конечное положение игрока: к нему возвращаем, если
    /// физика (или испорченное сохранение) даст NaN/бесконечность.
    glm::vec3 lastFinitePlayerPos_{ 0.f };
    bool      haveFinitePlayerPos_ = false;
    i32  cachedHostiles_   = 0;
    i32  cachedAttacking_  = 0;   ///< из них бьют — «бой» для музыки
    bool cachedBossFight_ = false;
    /// Порванная за такт паутина (hazards::tearWebs и рука игрока) —
    /// тревога тварям рядом.
    std::vector<hazards::WebTear> webTears_;
    bool cachedUnderground_= false;

    /// Последний известный размер окна. В нём приходят касания и в
    /// нём же интерфейс считает свои прямоугольники.
    i32 winW_ = 0, winH_ = 0;

    /// Окно готово и приложение на переднем плане — можно рисовать.
    /// Два состояния держим раздельно: Android присылает фокус раньше,
    /// чем создаёт поверхность, и одного события мало, чтобы понять,
    /// можно ли рисовать.
    ///
    /// Начальное значение true: событие GAINED_FOCUS до инициализации
    /// окна пропадало впустую, второго не приходило, и цикл кадров не
    /// запускался вовсе — звук играл, экран оставался пустым.
    bool hasFocus = true;

    void updateRunning() {
        const bool want = initialized && hasFocus;
        if (want != running) {
            LOGI("цикл кадров: %s (окно=%d, фокус=%d)",
                 want ? "запущен" : "остановлен", (int)initialized, (int)hasFocus);
            if (want) restartFrameStats();
        }
        running = want;
    }

    /// Цикл кадров снова пошёл (запуск, окно или фокус вернулись): счёт
    /// кадров в секунду и окна сводки — с этого мгновения. Иначе первое
    /// окно после фона делит кадры на всё время в фоне: в журнале с
    /// Redmi Note 13 после возвращения окна стояло «FPS=0» и «показано
    /// 2272 (1.1/с)» при шестидесяти кадрах в секунду.
    void restartFrameStats() {
        const auto now = std::chrono::steady_clock::now();
        fpsTime = now;
        frameCount = 0;
        statWall = now;
        lastPresented = vk.framesPresented();
        // Окна сборщика, слитые в сводку до фона, в неё не идут; окно,
        // открытое до фона, закрывается сейчас, а пропускная
        // способность планировщика и показанные кадры окна отладки
        // считаются со следующего окна.
        statAcc_.fill(dbg::Accum{});
        statWindows_ = 0;
        jobSampleAt_ = -1.0;
        dbg::metrics().snapshotNow(dbg::now());
    }
    bool wantQuit    = false;

    f32 unloadTimer = 0.f;
    f32 fps         = 0.f;
    u32 frameCount  = 0;
    std::chrono::steady_clock::time_point fpsTime;

    // ============================================================
    /// Вертикальная синхронизация из настроек и частота экрана
    /// (config::framePacing, Р15) — в четыре места сразу: режим показа,
    /// программный предел (ожидание в конце кадра; у игры — 0, предела
    /// нет), просьба к экрану о частоте (90 и 120 без неё не бывает) и
    /// цель — бюджет кадра автонастройки и динамического разрешения.
    void applyFrameRate() {
        pacingRefreshHz_ = window_.refreshRate();
        const cfg::FramePacing p = cfg::framePacing(cfg::settingsConst().graphics.vsync,
                                                    pacingRefreshHz_,
                                                    cfg::settingsConst().graphics.fpsLimit);
        if (p.vsync != pacing_.vsync || p.capFps != pacing_.capFps ||
            p.targetFps != pacing_.targetFps)
            LOGI("Кадры: синхронизация %s, экран %.0f Гц%s — цель %.0f кадров%s",
                 p.vsync ? "включена" : "выключена", (double)pacingRefreshHz_,
                 pacingRefreshHz_ > 0.f ? "" : " (неизвестно, считаем 60)",
                 (double)p.targetFps,
                 p.capFps ? ", программный предел" : p.vsync ? ", держит экран" : ", без предела");
        // Игрок включил синхронизацию на частом экране — автонастройка
        // будет держать его частоту ценой графики, и он должен это знать
        // (решение автора 12 октября 2026, Р15). Первая настройка запуска
        // — не включение: синхронизация была включена и раньше.
        if (pacingKnown_ && ui && cfg::vsyncLowersGraphics(pacing_, p, cfg::settingsConst().graphics)) {
            LOGI("Кадры: синхронизация на экране %.0f Гц — графика снизится ради частоты экрана",
                 (double)pacingRefreshHz_);
            ui->noteVsyncHighRate();
        }
        pacing_ = p;
        pacingKnown_ = true;
        vk.setVsync(p.vsync);
        pacer.setCap(p.capFps);
        window_.requestFrameRate(p.hintHz);
        if (render) render->setTargetFps(p.targetFps);
    }

    /// Значок окна и панели задач — монограмма из вектора логотипа,
    /// нарисованная сейчас (решение автора 12 октября 2026): растра нет
    /// ни в программе, ни в репозитории, `.ico` в ресурсах тоже. 32 —
    /// обычный масштаб, крупнее — для высокой плотности.
    void setWindowIcon() {
        static constexpr i32 SIZES[] = { 32, 64, 128, 256 };
        std::vector<u8> pix[std::size(SIZES)];
        platform::Window::IconImage images[std::size(SIZES)];
        for (usize i = 0; i < std::size(SIZES); ++i) {
            ui::drawLogoIcon(SIZES[i], pix[i]);
            images[i] = { pix[i].data(), SIZES[i], SIZES[i] };
        }
        window_.setIcon(images, (u32)std::size(SIZES));
    }

    /// APP_CMD_INIT_WINDOW: окно появилось (платформа уже взяла его).
    void onWindowInit() override {
        // Окно вернулось после сворачивания — на то же устройство, в ту
        // же игру. Не вышло — разбираем прежнее и строим всё заново.
        if (suspended_) {
            if (resumeWindow()) return;
            LOGW("окно: вернуться на прежнее устройство не вышло — полная сборка");
            shutdownAll();
        }
        const platform::Window& w = window_;
        windowAt_ = std::chrono::steady_clock::now();

        LOGI("=== Galdhold: инициализация окна (Phase 15) ===");

        internalDataPath = services_.dataDir();
        externalDataPath = services_.sharedDir();
        settingsPath = internalDataPath + "/settings.cfg";

        crash::step("чтение настроек");
        cfg::settings().load(settingsPath);
        cfg::L().setLanguage(cfg::settingsConst().language);
        // Толща воды в мешере — с первого чанка, а не с первого кадра:
        // иначе всё, что успело построиться, мешалось бы дважды
        // (RenderSystem сверяет её с живой водой каждый кадр).
        world::setMeshWaterDepth(cfg::settingsConst().graphics.liveWater());
        // Окно — каким его оставили: размер и полный экран (К5, W5). Один
        // раз за запуск: полная сборка заново (потеря устройства, окно, не
        // вернувшееся на прежнее устройство) окно с места не двигает.
        if (services_.desktop() && !windowPlaced_) {
            window_.setWindowedSize(cfg::settingsConst().windowW, cfg::settingsConst().windowH);
            window_.setFullscreen(cfg::settingsConst().fullscreen);
            setWindowIcon();
            windowPlaced_ = true;
        }
        // Выключатель журнала применяется ПЕРВЫМ после чтения: всё,
        // что случится дальше, уже подчиняется настройке. Раньше
        // этой строки журнал ведётся всегда — иначе незачем было бы
        // и заводить отметки этапов запуска.
        crash::setEnabled(cfg::settingsConst().logEnabled);

        crash::step("Vulkan: создание контекста");
        // Режим показа надо выбрать ДО создания цепочки: это её
        // свойство. Иначе первая цепочка родится с ограничением по
        // экрану, а снялось бы оно только после первой смены тумблера.
        vk.setVsync(cfg::settingsConst().graphics.vsync);
        // Слой проверки на компьютере игрока — только по просьбе: он
        // есть у любого с Vulkan SDK, и игра шла бы с ним в разы
        // медленнее (Н7). Телефон и прогон без окна — как прежде.
        vk.setValidation(services_.desktop() ? vk::Validation::OnRequest
                                             : vk::Validation::IfPresent);
        if (!vk.init(w)) {
            LOGE("Vulkan init failed");
            // Сказали игроку — выходим; на Android окна ошибки нет, и
            // всё остаётся как было: туда без Vulkan 1.1 не пускает
            // магазин.
            if (tellNoVulkan(services_)) {
                vk.shutdown();
                wantQuit = true;
            }
            return;
        }
        applyFrameRate();

        const i32 ww = w.width();
        const i32 wh = w.height();
        winW_ = ww; winH_ = wh;

        crash::step("менеджер сохранений");
        saveMgr.init(internalDataPath.c_str());

        touch.setViewport(ww, wh);

        // Кнопки ещё не созданы — настройки ввода применятся в
        // setupButtons(), вместе с их раскладкой.

        // Продолжаем прошлый мир, а если продолжать нечего —
        // создаём случайный.
        //
        // Зерно берётся из метаданных слота ЗАРАНЕЕ: иначе мир
        // строился бы дважды — сперва случайный, потом настоящий, —
        // и первый бросался бы тут же. Решается до первого кадра:
        // от него зависит, есть ли на экране загрузки этап
        // «Сохранение».
        {
            const auto& st = cfg::settingsConst();
            u64 seed = 0;
            // Заметность ступеней лестницы снимает каждый раз одну и ту же
            // сцену — деревню у реки (render::LadderLook): прогоны
            // сравнимы, только если мир тот же. И мир игрока она не
            // трогает — переносит героя и ставит часы (applyLadderLookScene):
            // сеанс замера идёт в своём мире и ничего не сохраняет
            // (lookSession_; проверяющий 24 октября 2026).
            lookSession_ = st.graphicsLadderLook;
            const bool continuing = !lookSession_ && save::continueWorld(
                saveMgr.slots(), st.lastProfile, st.lastSlot, seed);
            bootSeed_ = continuing          ? seed
                      : st.graphicsLadderLook ? LADDER_LOOK_SEED
                                              : world::randomWorldSeed();
            continueSlot = continuing ? (i32)st.lastProfile : -1;
            // Прошлый мир есть, но эта версия его не открывает (другая
            // версия формата или повреждён): новый мир — не молча
            // (DECISIONS Р19). Игрок узнаёт это в главном меню; мир
            // остался в списке с пометкой, файлы не тронуты.
            bootNotice_ = cfg::StrKey::None;
            if (!continuing && st.lastProfile >= 0 && st.lastSlot >= 0 &&
                (u32)st.lastProfile < save::SaveSlotManager::NUM_PROFILES &&
                (u32)st.lastSlot < save::SaveSlotManager::NUM_SLOTS) {
                const save::SlotMeta last =
                    saveMgr.slots().scan((u32)st.lastProfile, (u32)st.lastSlot);
                if (!last.empty() && !last.openable())
                    bootNotice_ = last.state == save::SlotState::OtherVersion
                                      ? cfg::StrKey::Save_LastOtherVersion
                                      : cfg::StrKey::Save_LastDamaged;
            }
        }

        crash::step("интерфейс");
        ui = std::make_unique<ui::UiSystem>();
        ui->gameVersion = BUILD_VERSION;
        if (!ui->init(vk, &assets_)) {
            LOGE("UI init failed");
            return;
        }
        // Плотность экрана. Без неё размеры считались от числа
        // пикселей, и цель касания выходила 20..36 dp при норме 48:
        // кнопка меню HUD была 3.2 мм при подушечке пальца 8..10 мм.
        densityDpi_ = services_.densityDpi();
        ui->setDensityDpi(densityDpi_);
        // Монитор — интерфейс крупнее, чем по плотности (К5, W5).
        ui->setDesktop(services_.desktop());
        ui->setScreenSize(ww, wh);
        ui->attachTouch(&touch);
        ui->setSurfaceRotation(vk.surfaceRotationDegrees());
        ui->showFps = cfg::settingsConst().showFps;
        setHome(home_);   // слот мира мог стать известен до интерфейса

        ui->onQuit = [this]() { wantQuit = true; };
        ui->onCopyLogs = [this]() { copyLogsToClipboard(); };
        ui->onContinue   = [this]() { enterGameFromMenu(); };
        ui->onExitToMenu = [this]() { exitToMenu(); };
        // Подсказка «Говорить» под прицелом — то же нажатие, что кнопка
        // взаимодействия: команда участника на такт (Р3).
        ui->onInteract = [this]() { evInteract_ = true; };
        ui->onSave = [this]() { saveWorld(); };
        ui->onSaveRequested = [this](u32 p, u32 s) { doSave(p, s); };
        ui->onLoadRequested = [this](u32 p, u32 s) { doLoad(p, s); };
        ui->onDeleteRequested = [this](u32 p, u32 s) {
            auto slot = saveMgr.slots().slot(p, s);
            slot.removeFiles();

            // Удалённый мир перестаёт быть тем, который продолжают.
            // Без этого запуск честно попробовал бы его открыть,
            // не нашёл бы файла и создал случайный — но в настройках
            // так и осталась бы ссылка на пустоту.
            auto& st = cfg::settings();
            if (st.lastProfile == (i32)p && st.lastSlot == (i32)s) {
                st.lastProfile = -1;
                st.lastSlot    = -1;
                st.save(settingsPath);
            }
            // Удалили слот открытого мира — у мира больше нет дома:
            // следующее сохранение найдёт ему свободный.
            if (home_.valid && home_.profile == p && home_.slot == s) setHome({});

            refreshSlots();
            ui->notify(cfg::T(cfg::StrKey::Notif_Deleted),
                       ui::theme::NoticeKind::Info);
        };

        ui->onCreateWorld = [this](const char* name, const char* seedText) {
            // Новый мир занимает первый свободный слот. Свободных нет —
            // спросить: займёт слот автосохранения, и то, что там
            // лежало, пропадёт.
            u32 p = 0, s = 0;
            const bool free = save::firstFreeSlot(saveMgr.slots(), p, s);
            if (!free) {
                p = save::SaveManager::AUTOSAVE_PROFILE;
                s = save::SaveManager::AUTOSAVE_SLOT;
            }
            // Строки полей — копией: подтверждение приходит кадром позже.
            const std::string nm = name ? name : "";
            const std::string sd = seedText ? seedText : "";
            auto create = [this, nm, sd, p, s]() { createWorld(nm, sd, p, s); };
            if (free || !ui) create();
            else ui->askConfirm(cfg::T(cfg::StrKey::World_SlotsFull),
                                cfg::T(cfg::StrKey::World_Replace), create);
        };

        ui->onExportRequested = [this](u32 p, u32 s) {
            const std::string dir = save::exportDir(internalDataPath.c_str(),
                                                    externalDataPath.c_str());
            std::string outPath;
            const auto st = save::exportSlot(saveMgr.slots().slot(p, s),
                                             dir, outPath);
            if (!ui) return;
            if (st == save::TransferStatus::Ok) {
                // Путь в уведомлении не для красоты: без него игрок не
                // знает, где искать файл, и выгрузка бесполезна.
                ui->notify(std::string(cfg::T(cfg::StrKey::Notif_Exported)) +
                           ": " + outPath, ui::theme::NoticeKind::Good);
            } else {
                ui->notify(std::string(cfg::T(cfg::StrKey::Notif_ExportFailed)) +
                           ": " + cfg::T(save::transferText(st)),
                           ui::theme::NoticeKind::Danger);
            }
        };

        ui->onImportRequested = [this](u32 p, u32 s) {
            if (!ui) return;

            // Системный выбор файла. Раньше его было нечем позвать —
            // диалог открывается через Activity, а Java в проекте не
            // было вовсе, — и файлы перебирались по кругу: игрок
            // клал мир в единственную известную игре папку и жал
            // кнопку, пока не попадётся нужный.
            importInto = { p, s };
            if (services_.openFilePicker()) return;

            // Диалога нет (активность без выбора файла) —
            // берём первый файл из общего каталога. Не изящно, зато
            // игра не остаётся вовсе без загрузки миров.
            importFromFolder(p, s);
        };

        // ---- Действия из экранов — командами участника (DECISIONS Р3) ----
        //
        // Экран говорит, что сделать: съесть, надеть, сковать, продать,
        // ответить жителю. Делает такт (simTick) — за того участника, от
        // чьего имени действие пришло, — а итог уходит в интерфейс этого
        // участника (UiSystem::showOutcome).
        ui->onAction = [this](const player::ScreenAction& a) {
            pendingActions_.push_back(a);
        };

        // ---- Изометрический снимок мира ----
        //
        // Интерфейс задаёт ЧТО снять, здесь решается КАК. Обе стороны
        // не знают друг о друге ничего лишнего: экран не видит
        // Vulkan, снимок не видит интерфейса.
        ui->onIsoParamsChanged = [this]() {
            if (!isoReady_ || !ui || !player) return;
            isoCapturing_ = false;
            ui->iso.capturing = false;
            ui->iso.savedPath.clear();
            startIsoJob(false);
        };
        ui->onIsoCapture = [this]() {
            if (!isoReady_ || !ui || !player) return;
            isoCapturing_ = true;
            ui->iso.capturing = true;
            ui->iso.savedPath.clear();
            startIsoJob(true);
        };
        ui->onIsoCancel = [this]() {
            if (!isoReady_) return;
            isoCapturing_ = false;
            isoSnap.cancel();
            if (ui) {
                ui->iso.capturing = false;
                ui->iso.stage = 0;
                ui->iso.progress = 0.f;
            }
        };

        ui->onSettingsChanged = [this]() {
            auto& s = cfg::settings();
            s.clamp();

            // Журнал — первым: если игрок его только что выключил,
            // строки самой этой перенастройки писать уже не надо.
            crash::setEnabled(s.logEnabled);

            applyInputSettings();
            // Окно или полный экран (компьютер, К5: W5).
            if (services_.desktop()) window_.setFullscreen(s.fullscreen);

            if (ui) ui->showFps = s.showFps;
            if (world) world->setViewDistance(s.graphics.viewDistance);
            // Потолок памяти мира — вместе с дальностью: «Дальше предела»
            // поднимает его до предела по памяти устройства, выключил —
            // лишнее уходит выгрузкой по потолку, как всегда.
            if (const i32 mb = s.graphics.worldMemoryMbNow(); world && mb > 0)
                world->setMemoryBudget((usize)mb << 20);

            // Режим показа — свойство цепочки, поэтому смена тумблера
            // пересоздаёт её. Context сам решит, когда: он поднимет
            // признак, beginFrame вернёт false, и главный цикл позовёт
            // onResize тем же путём, что и при повороте экрана.
            applyFrameRate();

            cfg::L().setLanguage(s.language);

            // Audio volumes
            audio::engine().setMasterVolume(s.masterVolume);
            audio::engine().setMusicVolume(s.musicVolume);
            audio::engine().setSfxVolume(s.sfxVolume);

            s.save(settingsPath);
        };

        touch.setUiRouter([this](i32 id, float px, float py, int phase) -> bool {
            if (!ui) return false;
            return ui->routeTouch(id, px, py, phase);
        });


        // ---- Дальше — этапами между кадрами экрана загрузки ----
        //
        // Всё, что ниже, строилось здесь же одним вызовом, а первый
        // кадр рисовался только после него: на телефоне это секунды
        // чёрного экрана, и игра казалась зависшей. Теперь до первого
        // кадра — только устройство и интерфейс: без них рисовать
        // нечем. Остальное — bootStep(), по этапу между кадрами экрана
        // загрузки (ui/loading_screen.h).
        startBoot();
    }

    // ============================================================
    // Запуск по этапам и экран загрузки
    // ============================================================
    //
    // onWindowInit поднимает устройство и интерфейс и зовёт startBoot;
    // дальше каждый кадр — экран загрузки (bootFrame) и после него
    // один этап (bootStep): мир, шейдеры, звуки, сохранение. Потом
    // кадры уже обычные — меню живёт, — но экран загрузки закрывает
    // его, пока вокруг не догрузятся ближние чанки (tickBootCover), и
    // растворяется.

    enum class Boot : u8 { Off, World, Probe, Shaders, Sounds, SavedGame, Finish };
    Boot boot_ = Boot::Off;
    /// Частота звукового потока, которую игра просит у вывода; под неё
    /// синтезируется банк.
    static constexpr u32 AUDIO_RATE = 48000;
    /// Когда появилось окно: от него считается, сколько игрок ждал.
    std::chrono::steady_clock::time_point windowAt_{};
    u64  bootSeed_ = 0;
    /// Что сказать в главном меню после запуска: прошлый мир не открылся.
    cfg::StrKey bootNotice_ = cfg::StrKey::None;
    std::chrono::steady_clock::time_point bootStart_{};
    /// Банк звуков синтезируется в фоне с первого кадра: от графики он
    /// не зависит, а на телефоне это заметная доля запуска.
    jobs::Counter soundBankDone_;
    bool soundBankJob_ = false;
    std::atomic<f32> soundBankMs_{ 0.f };
    /// Этап «Окрестности»: сколько он идёт и когда спрашивать чанки.
    f32 surroundSec_ = 0.f;
    f32 surroundPoll_ = 0.f;

    /// Дольше экран загрузки меню не держит: без ближних чанков оно
    /// тоже работает, мир дорастёт на глазах.
    static constexpr f32 BOOT_SURROUND_MAX_S = 8.f;

    static f32 msSince(std::chrono::steady_clock::time_point t) {
        return std::chrono::duration<f32, std::milli>(
            std::chrono::steady_clock::now() - t).count();
    }

    void startBoot() {
        bootStart_ = std::chrono::steady_clock::now();
        // Синтез — только если звуку есть куда идти (как в
        // AudioEngine::init: на Android 7 вывода нет, и секунды синтеза
        // ушли бы впустую) и если планировщик крутится.
        //
        // Прежний запуск оборвался посреди синтеза — второй не
        // посылаем: два синтеза разом писали бы в один реестр звуков.
        // Ждём тот же.
        const bool pending = !soundBankDone_.isZero();
        soundBankJob_ = pending || (audioOut_.available() && jobs::gJobs.running() &&
                                    audio::soundBank().prepare);
        if (soundBankJob_ && !pending) {
            jobs::gJobs.submit(&soundBankDone_, [](void* self) {
                const auto t0 = std::chrono::steady_clock::now();
                audio::soundBank().prepare(AUDIO_RATE);
                static_cast<Engine*>(self)->soundBankMs_.store(msSince(t0));
            }, this);
        }
        ui->bootScreen.start(continueSlot >= 0, (u32)std::time(nullptr));
        ui->bootScreen.finish(ui::BootStage::Graphics);
        surroundSec_ = 0.f;
        surroundPoll_ = 1e9f;
        boot_ = Boot::World;
        LOGI("запуск: устройство и интерфейс — %.0f мс от окна, дальше этапами",
             (double)msSince(windowAt_));
    }

    /// Кадр запуска: только экран загрузки, мира и меню ещё нет.
    void bootFrame() {
        const auto now = std::chrono::steady_clock::now();
        f32 dt = std::chrono::duration<f32>(now - lastTime).count();
        lastTime = now;
        if (dt > 0.1f) dt = 0.1f;
        if (dt < 0.f)  dt = 0.f;
        ui->bootScreen.tick(dt);

        if (vk.beginFrame()) {
            // Проход кадра экрана начинается без очистки — экран
            // загрузки закрашивает его целиком.
            vk.beginFinalPass();
            ui->renderBoot(vk);
            vk.endFrame();
        } else {
            vk.onResize();
            ui->setScreenSize(winW_, winH_);
            ui->setSurfaceRotation(vk.surfaceRotationDegrees());
            applySurfaceGeometry();
        }
        pacer.wait();

        // Этап — после кадра: на экране уже его имя, пока он идёт.
        bootStep();
    }

    void bootStep() {
        const auto t0 = std::chrono::steady_clock::now();
        auto& ls = ui->bootScreen;
        auto done = [&](ui::BootStage st, const char* name) {
            ls.finish(st);
            LOGI("запуск: %s — %.0f мс", name, (double)msSince(t0));
        };
        switch (boot_) {
        case Boot::Off:
            return;

        case Boot::World:
            crash::step("менеджер чанков");
            makeWorld(bootSeed_);
            LOGI(continueSlot >= 0 ? "запуск: продолжаем прошлый мир"
                                   : "запуск: прошлого мира нет, создан случайный");
            // Первый запуск — мини-замер дальности, тем же этапом «Мир»:
            // игроку это та же подготовка мира.
            if (cfg::settingsConst().graphics.viewDistanceLimit <= 0 ||
                cfg::settingsConst().graphics.viewDistanceFarLimit <= 0) {
                probe_ = std::make_unique<RangeProbeRun>();
                boot_ = Boot::Probe;
                return;
            }
            done(ui::BootStage::World, "мир");
            boot_ = Boot::Shaders;
            return;

        case Boot::Probe:
            crash::step("замер дальности");
            if (!probeStep()) {
                ls.setProgress(ui::BootStage::World, probe_->progress());
                return;
            }
            probeFinish();
            probe_.reset();
            done(ui::BootStage::World, "мир и замер дальности");
            boot_ = Boot::Shaders;
            return;

        case Boot::Shaders:
            crash::step("система рендера");
            render = std::make_unique<render::RenderSystem>();
            if (!render->init(vk, &assets_, cfg::settings(), &entityLayer_)) {
                LOGE("RenderSystem init failed");
                boot_ = Boot::Off;   // кадров больше нет — как и прежде
                return;
            }
            render->setTargetFps(pacing_.targetFps);
            applySurfaceGeometry();
            render->camera().setFog(140.f, 380.f);
            render->camera().setSunDir(dayCycle.sunDirection());
            render->camera().setSky(dayCycle.skyColor(), dayCycle.skyLight(),
                                    dayCycle.timeOfDay());

            crash::step("снимок мира");
            // Подсистема снимка. Не встаёт — игра работает дальше: это
            // возможность, а не условие запуска.
            isoReady_ = isoSnap.init(vk.device(), vk.physicalDevice(),
                                     vk.gfxQueue(), vk.gfxFamily(),
                                     vk.depthFormat(),
                                     &assets_);
            if (!isoReady_) LOGW("снимок мира недоступен");

            // Интерфейс — поверх кадра движка, последним.
            render->setOverlay([this](vk::Context& c) -> u32 {
                if (!ui || !overlayPlayer_ || !overlayWorld_) return 0u;
                dbg::Scope uiScope(dbg::UiMs);
                ui->render(c, *overlayPlayer_, *overlayWorld_, fps);
                return ui->lastDrawCalls();
            });

            player = std::make_unique<player::Player>();
            player->init(registry, playerSpawn);
            // Записки путника — книга-гайд, она же справка (ROADMAP 3.3.5):
            // в сумке каждого нового участника. Загруженное сохранение
            // заменит сумку и полку целиком (save_inventory, save_player).
            books::giveGuide(registry, player->entity());
            // Дальность камеры — та, до которой игрок довёл щипком в
            // прошлый раз: это привычка руки, а не состояние мира.
            player->thirdPersonDistance =
                std::clamp(cfg::settingsConst().cameraDistance,
                           player::Player::CAM_DIST_MIN, player::Player::CAM_DIST_MAX);

            // В сумке — только Записки путника: игра начинается с нуля.
            // Всё нужное добывается в мире — палки с кроны, кремень из
            // щебня, дальше по цепочке (crafting/recipe.cpp).

            spawner        = std::make_unique<mobs::Spawner>();
            // Спавнер помнит побеждённых боссов — сюжет спрашивает его,
            // жив ли ещё босс подземелья, куда он посылает (quests/story.cpp).
            registry.setService<mobs::Spawner>(spawner.get());
            wireBossWrath();
            trapSpawner    = std::make_unique<hazards::TrapSpawner>();
            registry.setService<settlement::Settlements>(nullptr);
            npcSpawner     = std::make_unique<npc::NpcSpawner>();

            done(ui::BootStage::Shaders, "шейдеры, игрок, спавнеры");
            boot_ = Boot::Sounds;
            return;

        case Boot::Sounds:
            // Банк синтезируется в фоне — ждём его, не останавливая
            // кадров: экран загрузки живёт.
            if (soundBankJob_ && !soundBankDone_.isZero()) return;
            if (soundBankJob_)
                LOGI("запуск: банк звуков в фоне — %.0f мс",
                     (double)soundBankMs_.load());
            crash::step("звук");
            // ---- Phase 14: audio init ----
            audio::engine().setOutput(&audioOut_);
            if (audio::engine().init(AUDIO_RATE)) {
                auto& s = cfg::settingsConst();
                audio::engine().setMasterVolume(s.masterVolume);
                audio::engine().setMusicVolume(s.musicVolume);
                audio::engine().setSfxVolume(s.sfxVolume);
                audio::events().setEngine(&audio::engine());
                musicDirector.init(audio::engine());
            } else {
                LOGW("Audio init failed — играем без звука");
            }

            setupButtons();
            refreshSlots();

            done(ui::BootStage::Sounds, "звуки, кнопки");
            boot_ = continueSlot >= 0 ? Boot::SavedGame : Boot::Finish;
            return;

        case Boot::SavedGame:
            crash::step("прошлый мир");
            // Прошлый мир дочитывается ПОСЛЕ того, как готово всё
            // остальное: doLoad трогает игрока, спавнеры и интерфейс, и
            // до этой точки их ещё нет.
            if (continueSlot >= 0) {
                const auto& st = cfg::settingsConst();
                doLoad((u32)st.lastProfile, (u32)st.lastSlot);
            }

            done(ui::BootStage::SavedGame, "сохранение");
            boot_ = Boot::Finish;
            return;

        case Boot::Finish:
            // Игра начинается с главного меню. Кроме двух случаев: окно
            // пересоздано посреди игры — тогда в неё и возвращаемся; и
            // развёртки проходов и лестницы — они меряют кадр игры, и
            // меню поверх него испортило бы замер.
            {
                const auto& st = cfg::settingsConst();
                if (resumeInGame_ || st.renderPassSweep || st.graphicsLadderSweep || st.graphicsLadderLook ||
                    sweepingSettings())
                    ui->enterGame();
                else
                    enterMainMenu();
                resumeInGame_ = false;
                if (bootNotice_ != cfg::StrKey::None) {
                    LOGW("запуск: прошлый мир не открылся — %s", cfg::T(bootNotice_));
                    ui->notify(cfg::T(bootNotice_), ui::theme::NoticeKind::Danger);
                    bootNotice_ = cfg::StrKey::None;
                }
            }

            fpsTime = std::chrono::steady_clock::now();

            crash::step("инициализация завершена");
            initialized = true;
            updateRunning();
            running     = true;
            LOGI("=== Galdhold готов (Phase 15). Spawn y=%.1f ===", playerSpawn.y);
            // Метки времени GPU внутри прохода рендера стоят двух
            // миллисекунд на плиточном GPU и всё равно не делят кадр —
            // см. config::Settings::gpuPassTiming. По умолчанию их нет.
            vk.setPassTiming(cfg::settingsConst().gpuPassTiming);
            if (cfg::settingsConst().renderPassSweep && render) {
                render->passSweep().start();
                // Полная квалификация не для красоты: `render` здесь ещё
                // и поле Engine, и без ведущего «::» читателю приходится
                // вспоминать правило поиска имени перед «::».
                LOGI("развёртка проходов: включена, %u комбинаций по %.2f с, "
                     "%u кругов (~%.0f с), выход по завершении: %s",
                     ::render::PassSweep::STEP_COUNT,
                     (double)::render::PassSweep::SLICE_SEC,
                     ::render::PassSweep::ROUNDS,
                     (double)(::render::PassSweep::STEP_COUNT *
                              ::render::PassSweep::SLICE_SEC *
                              (f32)::render::PassSweep::ROUNDS),
                     cfg::settingsConst().exitAfterSweep ? "да" : "нет");
            }
            if (cfg::settingsConst().graphicsLadderSweep && render) {
                // Две развёртки сразу портили бы замер друг другу.
                if (cfg::settingsConst().renderPassSweep) {
                    LOGW("развёртка лестницы не начата: идёт развёртка проходов");
                } else {
                    render->startLadderSweep();
                    LOGI("развёртка лестницы графики: включена, выход по завершении: %s",
                         cfg::settingsConst().exitAfterSweep ? "да" : "нет");
                }
            }
            if (cfg::settingsConst().graphicsLadderLook && render) {
                // Снимки меняют цепочку показа: цена мерилась бы не на ней.
                if (cfg::settingsConst().renderPassSweep || cfg::settingsConst().graphicsLadderSweep) {
                    LOGW("заметность лестницы не начата: идёт развёртка цены");
                } else {
                    lookHome_ = player ? player->controller.state().position : playerSpawn;
                    render->startLadderLook(LADDER_LOOK_SCENES);
                    LOGI("заметность лестницы: включена, снимки — в %s/ladder_look, выход по завершении: %s",
                         internalDataPath.c_str(), cfg::settingsConst().exitAfterSweep ? "да" : "нет");
                }
            }
            LOGI("зерно мира: %llu, дальность %d чанков",
                 (unsigned long long)worldSeed, world->viewDistance());
            boot_ = Boot::Off;
            // Развёртки меряют кадр игры: экран загрузки поверх него
            // испортил бы замер.
            if (cfg::settingsConst().renderPassSweep || cfg::settingsConst().graphicsLadderSweep ||
                cfg::settingsConst().graphicsLadderLook) {
                ls.finish(ui::BootStage::Surroundings);
                ls.beginFade();
            }
            LOGI("запуск: этапы — %.0f мс, дальше окрестности под экраном загрузки",
                 (double)msSince(bootStart_));
            return;
        }
    }

    // ---- Мини-замер дальности первого запуска ----
    //
    // Дальность прорисовки до 32 чанков по силам не всякому устройству
    // (решение автора 2 октября 2026, ROADMAP «Настройки графики»).
    // Один раз, при первом запуске, игра мерит сама: строит сетку 4 x 4
    // чанков у точки появления — генерация каждого и меш внутренних
    // 2 x 2 со всеми соседями, по одному чанку на кадр экрана загрузки,
    // — и спрашивает память устройства. Предел ползунка и потолок
    // памяти мира под него выводит world::rangeVerdict; итог ложится в
    // settings.cfg и больше не пересчитывается.
    struct RangeProbeRun {
        static constexpr i32 SIDE = 4;
        std::vector<std::unique_ptr<world::Chunk>> chunks;
        std::vector<f64> genMs, meshMs;
        f64 meshBytes = 0.0;
        u32 meshed = 0;
        i32 step = 0;
        // Списки меша — свои, уходят вместе с замером.
        std::vector<world::Quad> quads;
        std::vector<render::VoxelVertex> verts;
        std::vector<render::VoxelLight>  light;
        std::vector<u32> indices;
        world::ChunkCoord origin{};

        static constexpr i32 STEPS = SIDE * SIDE + (SIDE - 2) * (SIDE - 2);
        f32 progress() const { return (f32)step / (f32)STEPS; }
        world::Chunk* at(i32 x, i32 z) const {
            if (x < 0 || z < 0 || x >= SIDE || z >= SIDE) return nullptr;
            return chunks[(usize)(z * SIDE + x)].get();
        }
    };
    std::unique_ptr<RangeProbeRun> probe_;

    /// Настройки графики, которыми рисуется кадр: выбранные со
    /// снижением автонастройки. До рендера — выбранные.
    const cfg::GraphicsSettings& effectiveGraphics() const {
        return render ? render->effectiveGraphics() : cfg::settingsConst().graphics;
    }

    /// Шаг замера: один чанк. true — замер кончился.
    bool probeStep() {
        RangeProbeRun& p = *probe_;
        constexpr i32 SIDE = RangeProbeRun::SIDE;
        if (p.step == 0) {
            p.origin = { (i32)std::floor(playerSpawn.x / (f32)world::CHUNK_SIZE) - 1,
                         (i32)std::floor(playerSpawn.z / (f32)world::CHUNK_SIZE) - 1 };
            p.chunks.resize((usize)(SIDE * SIDE));
        }
        if (p.step < SIDE * SIDE) {
            // Генерация — та же, что у задачи мира, но в свой чанк вне
            // мира: мир не трогается.
            const i32 x = p.step % SIDE, z = p.step / SIDE;
            auto c = std::make_unique<world::Chunk>();
            c->coord = { p.origin.x + x, 0, p.origin.z + z };
            const f64 t0 = dbg::now();
            c->draft();   // как задача мира: черновик, генерация, слои
            world->source().generate(*c);
            c->pack();
            p.genMs.push_back((dbg::now() - t0) * 1000.0);
            p.chunks[(usize)p.step] = std::move(c);
        } else {
            // Меш — у внутренних, со всеми четырьмя соседями: так он
            // такой же, как в мире. Вершины — те, что уйдут в видеопамять.
            const i32 k = p.step - SIDE * SIDE;
            const i32 x = 1 + k % (SIDE - 2), z = 1 + k / (SIDE - 2);
            world::ChunkNeighbors nb;
            nb.nx = p.at(x - 1, z); nb.px = p.at(x + 1, z);
            nb.nz = p.at(x, z - 1); nb.pz = p.at(x, z + 1);
            nb.nxnz = p.at(x - 1, z - 1); nb.pxnz = p.at(x + 1, z - 1);
            nb.nxpz = p.at(x - 1, z + 1); nb.pxpz = p.at(x + 1, z + 1);
            p.quads.clear();
            const f64 t0 = dbg::now();
            world::buildGreedyMesh(*p.at(x, z), nb, p.quads);
            u32 opaque = 0;
            render::buildChunkVertices(*p.at(x, z), p.quads, p.verts, p.indices, opaque,
                                       nullptr, &p.light);
            p.meshMs.push_back((dbg::now() - t0) * 1000.0);
            // В видеопамяти — вершины и свет светильников у освещённых
            // квадов (LitRange); индексы у меша до 65535 вершин — общие
            // на все чанки (ChunkRenderer, QUAD_INDEX_PATTERN).
            p.meshBytes += (f64)(p.verts.size() * sizeof(render::VoxelVertex) +
                                 p.light.size() * sizeof(render::VoxelLight) +
                                 (p.verts.size() > 65535 ? p.indices.size() * sizeof(u32) : 0));
            ++p.meshed;
        }
        ++p.step;
        return p.step >= RangeProbeRun::STEPS;
    }

    /// Итог замера: предел ползунка и потолок мира — в настройки.
    void probeFinish() {
        RangeProbeRun& p = *probe_;
        auto median = [](std::vector<f64> v) {
            if (v.empty()) return -1.0;
            std::nth_element(v.begin(), v.begin() + (long)(v.size() / 2), v.end());
            return v[v.size() / 2];
        };
        // Медиана, а не среднее: первый чанк строит ещё и плитку
        // гидросети, и один такой выброс не про скорость подгрузки.
        const f64 gen = median(p.genMs), mesh = median(p.meshMs);
        world::RangeProbe rp;
        rp.chunkMs   = gen + world::RANGE_MESH_PASSES * mesh;
        rp.workers   = jobs::gJobs.workerCount();
        rp.meshBytes = p.meshed ? p.meshBytes / (f64)p.meshed : -1.0;
        platform::MemoryInfo mem;
        services_.sampleMemory(mem);
        rp.availBytes = mem.availBytes;
        rp.totalBytes = mem.totalBytes;
        const world::RangeVerdict v =
            world::rangeVerdict(rp, cfg::VIEW_DISTANCE_SAFE, cfg::VIEW_DISTANCE_MAX,
                                cfg::VIEW_DISTANCE_FAR_MAX);

        auto& st = cfg::settings();
        st.graphics.viewDistanceLimit = v.limit;
        // Вверх до мегабайта: потолок обязан вместить круг предела.
        st.graphics.worldMemoryMb = (i32)((v.worldBudget + (1ull << 20) - 1) >> 20);
        st.graphics.viewDistanceFarLimit = v.farLimit;
        st.graphics.worldMemoryFarMb = (i32)((v.farBudget + (1ull << 20) - 1) >> 20);
        st.clamp();
        st.save(settingsPath);
        if (world) world->setMemoryBudget((usize)st.graphics.worldMemoryMbNow() << 20);
        LOGI("замер дальности: чанк %.1f мс (генерация %.1f, меш %.1f), потоков %u, "
             "меш %.0f КБ; память %lld из %lld МБ — по памяти %d, по подгрузке %d, "
             "предел %d чанков, потолок мира %d МБ; только по памяти — %d чанков, %d МБ",
             rp.chunkMs, gen, mesh, rp.workers, rp.meshBytes / 1024.0,
             (long long)(mem.availBytes >> 20), (long long)(mem.totalBytes >> 20),
             v.byMemory, v.byLoad, v.limit, st.graphics.worldMemoryMb,
             v.farLimit, st.graphics.worldMemoryFarMb);
    }

    /// Доля чанков ближнего круга (радиус 4, не дальше прорисовки)
    /// вокруг p, у которых уже есть данные. Её показывают и индикатор
    /// подгрузки в игре, и экран загрузки.
    f32 nearChunksReady(const glm::vec3& p) const {
        if (!world) return 1.f;
        const i32 r = std::min(4, world->viewDistance());
        const i32 pcx = (i32)std::floor(p.x / (f32)world::CHUNK_SIZE);
        const i32 pcz = (i32)std::floor(p.z / (f32)world::CHUNK_SIZE);
        u32 total = 0, ready = 0;
        for (i32 dz = -r; dz <= r; ++dz) {
            for (i32 dx = -r; dx <= r; ++dx) {
                if (dx*dx + dz*dz > r*r) continue;
                ++total;
                auto c = world->findChunk(pcx + dx, pcz + dz);
                if (c && c->generated.load(std::memory_order_acquire)) ++ready;
            }
        }
        return total ? (f32)ready / (f32)total : 1.f;
    }

    /// Этап «Окрестности»: меню уже живёт под экраном загрузки, мир
    /// вокруг догружается. Экран уходит, когда ближние чанки готовы
    /// (или через BOOT_SURROUND_MAX_S) и полоса дошла до конца.
    void tickBootCover(f32 dt) {
        if (!ui || !ui->bootScreen.active()) return;
        auto& ls = ui->bootScreen;
        ls.tick(dt);
        if (!ls.finished(ui::BootStage::Surroundings)) {
            surroundSec_ += dt;
            surroundPoll_ += dt;
            // Четыре раза в секунду, как индикатор подгрузки в игре:
            // поиски чанков мешают тем, кто их сейчас генерирует.
            if (surroundPoll_ >= 0.25f && world && player) {
                surroundPoll_ = 0.f;
                ls.setProgress(ui::BootStage::Surroundings,
                               nearChunksReady(player->controller.state().position));
            }
            const bool ready = ls.progress() >= 0.999f;
            if (ready || surroundSec_ >= BOOT_SURROUND_MAX_S) {
                ls.finish(ui::BootStage::Surroundings);
                LOGI("запуск: окрестности — %.0f мс%s; от окна до меню — %.0f мс",
                     (double)(surroundSec_ * 1000.f), ready ? "" : " (не дождались)",
                     (double)msSince(windowAt_));
            }
        } else if (!ls.fading() && ls.shown() >= 0.999f) {
            ls.beginFade();
        }
    }

    /// Отпускает мир, не трогая остальное.
    ///
    /// Разрушение ChunkManager дожидается фоновых задач, а дождаться
    /// их можно только пока планировщик крутится. Поэтому мир обязан
    /// уйти раньше jobs::gJobs.stop() — в том числе на путях, где
    /// полная разборка не случилась: инициализация могла оборваться
    /// уже после создания мира (например, на неудаче рендера), и
    /// тогда мир доживал до деструктора Engine, то есть до момента,
    /// когда ждать уже некого.
    void releaseWorld() { world.reset(); }

    // ============================================================
    // Жизненный цикл окна
    // ============================================================
    //
    // Сворачивание отнимает окно, а не процесс. Прежде на каждое
    // сворачивание движок разбирался целиком — устройство Vulkan, мир,
    // звук, спавнеры, модели растений — и при возвращении строил всё
    // заново из сохранения: секунды ожидания, заново синтезированный
    // банк звуков и мир, в котором жители и мобы расставлены иначе.
    //
    // Теперь окно уходит одно: onWindowTerm отпускает поверхность и
    // цепочку показа (vk::Context::releaseSurface), закрывает звуковой
    // поток, но держит устройство, мир, игрока и интерфейс. onWindowInit
    // возвращает окно на то же устройство (resumeWindow) и продолжает с
    // того же кадра. Полная разборка — shutdownAll — только при выходе
    // и если вернуть окно на прежнее устройство не вышло.

    /// Уход из игры — общее у сворачивания и выхода: мир в свой слот,
    /// превью, настройки, журнал в буфер обмена.
    void leaveWindow() {
        const bool inGame = initialized && player && world &&
                            !(ui && ui->atMainMenu);
        if (inGame) {
            // Только из игры. В главном меню мир уже сохранён —
            // выходом в меню, — или в нём вовсе не играли: свежий мир
            // первого запуска записывать незачем.
            LOGI("Сохранение мира при выходе...");
            saveWorld();
            // Мир выгружается — самое время снять его превью: после
            // этого места мира в памяти уже не будет. На потерянном
            // устройстве снимать нечем.
            if (!vk.deviceLost()) renderWorldPreview();
        }
        // Окно вернётся — вернуться туда же, где были (это нужно полной
        // сборке: при возвращении на то же устройство экран и так тот же).
        resumeInGame_ = inGame;

        cfg::settings().save(settingsPath);

        // Журнал — в буфер обмена.
        //
        // Файл остаётся на месте, как и был: буфер обмена — способ
        // достать его из каталога данных, куда другим программам хода
        // нет. Делаем здесь, а не позже: на этом шаге приложение ещё
        // на переднем плане, а часть прошивок молча отказывает фоновым
        // в записи в буфер.
        //
        // Сюда приходят все пути: сворачивание (onWindowTerm), закрытие
        // приложения системой и выход из меню игры (shutdownAll).
        //
        // Только если журнал ведётся на момент выхода: выключенный
        // журнал — это просьба не оставлять его нигде, и буфер
        // обмена, затёртый старым файлом, игрок бы не понял.
        //
        // И только на телефоне. На компьютере файл журнала лежит в
        // каталоге данных на виду, а сворачивание — каждый Alt+Tab:
        // журнал затирал бы игроку буфер обмена (WINDOWS_PRODUCT_AUDIT.md,
        // Р17). Там журнал кладут в буфер кнопкой окна отладки.
        if (crash::logPath()[0] && crash::enabled() && !services_.desktop()) {
            if (!platform::copyFileToClipboard(services_, crash::logPath()))
                LOGW("Журнал в буфер обмена не попал — файл на месте: %s",
                     crash::logPath());
        }
    }

    /// APP_CMD_TERM_WINDOW: окно ушло (свернули, выключили экран).
    void onWindowTerm() override {
        if (!initialized) {
            // Свернули посреди запуска: этапы держатся за окно, а
            // доводить их без него незачем. Разбираем, что успели, —
            // новое окно начнёт запуск заново (банк звуков уже готов).
            if (boot_ != Boot::Off) {
                LOGI("окно ушло посреди запуска — запуск начнётся заново");
                shutdownAll();
            }
            return;
        }
        leaveWindow();
        // Окна больше нет — рисовать нельзя, чем бы ни был фокус.
        initialized = false;
        updateRunning();
        // Палец, лежавший на экране в момент сворачивания, не поднимется
        // никогда: его отпускание пришло бы уже не нам.
        touch.cancelAll();
        audio::engine().suspend();
        vk.releaseSurface();
        suspended_ = true;
        LOGI("окно ушло: устройство, мир и звук ждут его возвращения");
    }

    /// APP_CMD_INIT_WINDOW после onWindowTerm: то же устройство, та же
    /// игра, новая поверхность. false — не вышло, нужна полная сборка.
    bool resumeWindow() {
        if (!vk.hasDevice() || !render || !ui) return false;
        const platform::Window& w = window_;
        if (!vk.recreateSurface(w)) return false;
        const i32 ww = w.width();
        const i32 wh = w.height();
        winW_ = ww; winH_ = wh;
        touch.setViewport(ww, wh);
        ui->setScreenSize(ww, wh);
        ui->setSurfaceRotation(vk.surfaceRotationDegrees());
        applySurfaceGeometry();
        applyFrameRate();
        audio::engine().resume();
        suspended_ = false;
        initialized = true;
        updateRunning();
        // Время в фоне — не кадр: стражу 30 кадров оно было бы рывком.
        lastTime = std::chrono::steady_clock::now();
        return true;
    }

    /// Полная разборка: выход из игры или окно, которое не удалось
    /// вернуть на прежнее устройство.
    void shutdownAll() {
        if (initialized) leaveWindow();
        if (!initialized && !suspended_ && boot_ == Boot::Off) return;
        suspended_ = false;
        // Банк звуков может ещё синтезироваться в фоне — его не ждём:
        // на телефоне это секунды на главном потоке. Задача трогает
        // только реестр звуков; новый запуск дождётся её же
        // (startBoot), а выход — остановка планировщика.
        boot_ = Boot::Off;

        musicDirector.shutdown();
        audio::engine().shutdown();
        // Вывод — член этого объекта, а движок звука живёт до конца
        // процесса: ссылка на вывод не должна его пережить.
        audio::engine().setOutput(nullptr);

        // Окна больше нет — рисовать нельзя, чем бы ни был фокус.
        initialized = false;
        updateRunning();

        // Последние кадры ещё могут выполняться на GPU, а дальше мы
        // уничтожаем их буферы, конвейеры и текстуры. Ждать здесь
        // обязаны мы: vk.shutdown() ждёт слишком поздно, когда всё
        // уже уничтожено. Без этого закрытие приложения — это
        // уничтожение объектов, которыми драйвер прямо сейчас
        // пользуется.
        vk.waitIdle();

        // Снимок держит свою цель рендера, конвейеры и текстуру
        // предпросмотра — их тоже освобождаем сами, до vk.shutdown().
        if (ui) ui->setPreviewImage(VK_NULL_HANDLE, VK_NULL_HANDLE);
        isoPreviewTex.destroy();
        if (ui) ui->setWorldPreviewImage(VK_NULL_HANDLE, VK_NULL_HANDLE);
        worldPreviewTex.destroy();
        previewsDirty_ = true;
        // Карта слоёв: расчёт бросаем, картинку отпускаем. Задача сама
        // держит свой генератор и доживёт спокойно.
        if (genJob_) genJob_->cancel.store(true, std::memory_order_relaxed);
        genJob_.reset();
        genDone_.reset();
        genShownLayer_ = ~0u;
        if (ui) { ui->setGenLayerImage(VK_NULL_HANDLE, VK_NULL_HANDLE); ui->genView.ready = false; }
        genLayerTex.destroy();
        if (isoReady_) { isoSnap.destroy(); isoReady_ = false; }

        // Ролик уходит вместе с окном: его мир, как и мир игрока,
        // строится заново, а экран при новом окне — главное меню.
        presentation_.reset();

        if (render) {
            render->setOverlay(nullptr);
            render->shutdown();
            render.reset();
        }
        // Поселения спавнера — служба реестра (trade::marketOf): снять
        // до того, как они умрут.
        registry.setService<settlement::Settlements>(nullptr);
        registry.setService<mobs::Spawner>(nullptr);
        registry.setService<world::StartMarker>(nullptr);
        npcSpawner.reset();
        spawner.reset();
        trapSpawner.reset();
        // У UiSystem нет деструктора, освобождающего ресурсы Vulkan:
        // атлас шрифта, его память и сэмплер, пул дескрипторов,
        // конвейер, модули шейдеров и вершинные буферы кадров жили до
        // конца процесса. Свернуть и развернуть приложение несколько
        // раз — и всё это накапливалось в видеопамяти.
        if (ui) ui->destroy();
        ui.reset();
        player.reset();
        world.reset();
        // Сущности этого сеанса уходят вместе с игроком и спавнерами:
        // при возвращении окна мир, игрок и все жители строятся заново
        // из сохранения, и оставленные здесь стояли бы вторым набором.
        registry.clear();
        spatialHash.invalidate();   // держал дескрипторы только что убитых
        // Кнопки заведёт setupButtons() при следующем окне.
        touch.clearButtons();
        for (u32& id : buttonIds_) id = 0;
        padButtonsVisible_ = true;

        vk.shutdown();
    }

    /// Построить мир с этим зерном и выбрать точку появления.
    ///
    /// Всё, что должно случиться при СМЕНЕ мира, собрано здесь:
    /// и первый запуск, и «создать мир», и загрузка сейва с чужим
    /// зерном идут одной дорогой. Разложить это по трём местам —
    /// значит однажды забыть в одном из них про спавнеры, и жители
    /// прежнего мира останутся стоять в новом.
    void makeWorld(u64 seed) {
        haveFinitePlayerPos_ = false;   // точка из прежнего мира не годится
        noFreeSlotTold_ = false;
        // Своего слота у нового мира ещё нет: его даст загрузка, создание
        // или первое сохранение.
        setHome({});

        // Меши старого мира лежат в видеопамяти и к новому рельефу
        // отношения не имеют. Забыть их обязан рендер, и поимённо —
        // иначе по тем же координатам покажется прежняя земля.
        if (world && render)
            for (const auto& c : world->loadedCoords()) render->forgetChunk(c);

        // Мобы, жители, лут и снаряды принадлежали ТОМУ миру, а сумка,
        // уровень, навыки, способности, задания и репутация — ТОМУ
        // герою. Новый мир — новый участник, как при первом запуске
        // (решение автора 12 октября 2026): «Первые пять минут» идут
        // заново. Участник заводится ниже, в точке появления этого мира;
        // загрузка сейва с другим зерном идёт этой же дорогой, и
        // участник из сейва ложится уже на нового (saveMgr.apply).
        // Дальность камеры — привычка руки, а не мира: она остаётся.
        const bool hadPlayer = player != nullptr;
        const f32  camDist   = hadPlayer ? player->thirdPersonDistance : 0.f;
        registry.clear();
        spatialHash.invalidate();   // держал дескрипторы только что убитых
        firstStepsDone_ = false;

        worldSeed = seed;
        world = std::make_unique<world::ChunkManager>(
            seed, cfg::settingsConst().graphics.viewDistance);
        // Потолок памяти мира — по мини-замеру первого запуска: ровно
        // под предел ползунка дальности этого устройства (при «Дальше
        // предела» — под предел по памяти; дальше следит update).
        if (const i32 mb = cfg::settingsConst().graphics.worldMemoryMbNow(); mb > 0)
            world->setMemoryBudget((usize)mb << 20);
        // Правки игрока — и записываются, и накладываются на каждый
        // строящийся чанк: ушедший из памяти и построенный заново чанк
        // обязан вернуться с ними, а не таким, каким его сделал мир.
        worldDelta.attach(*world);

        // Всё, что помнит про прошлый мир: изменённые блоки, вскрытые
        // тайники, время суток и спавнеры со своим «здесь уже было».
        worldDelta.clearAll();
        treasures      = hazards::TreasureKeeper{};
        dayCycle       = world::DayCycle{};
        playtime.set(0);
        spawner        = std::make_unique<mobs::Spawner>();
        // Спавнер помнит побеждённых боссов — сюжет спрашивает его,
        // жив ли ещё босс подземелья, куда он посылает (quests/story.cpp).
        registry.setService<mobs::Spawner>(spawner.get());
        wireBossWrath();
        trapSpawner    = std::make_unique<hazards::TrapSpawner>();
        registry.setService<settlement::Settlements>(nullptr);
        npcSpawner     = std::make_unique<npc::NpcSpawner>();

        // Где появиться — не «в точке (4,4)»: там с равным успехом
        // море, обрыв или чужая стена. Перебор области сто на сто
        // блоков вокруг начала координат отвечает на этот вопрос
        // один раз и за всех, кто спрашивает.
        // Воксели спрашиваются по-настоящему: перебор по рельефу не
        // знает про деревья, и игрок просыпался внутри кроны.
        //
        // Знак начала пути — после точки и вокруг неё, правкой мира:
        // проверка точки его не видит, и она та же, что без знака.
        // Чанков мира ещё нет, правки лягут на них при постройке.
        world::SpawnVoxelProbe probe(world->generator(), seed);
        {
            world::StartPoint sp = world::startPointOf(world->generator(), seed, probe);
            playerSpawn = sp.spawn;
            startMarker = std::move(sp.marker);
        }
        for (const world::MarkerBlock& b : startMarker.blocks)
            worldDelta.recordBlock(b.x, b.y, b.z, b.block, b.was);
        registry.setService<world::StartMarker>(&startMarker);
        // Новый участник — тем же путём, что при первом запуске: точка
        // возвращения, счёт смертей, сумка и всё остальное — с нуля.
        if (hadPlayer) {
            player = std::make_unique<player::Player>();
            player->init(registry, playerSpawn);
            // С Записками путника, как при первом запуске (ROADMAP 3.3.5).
            books::giveGuide(registry, player->entity());
            player->thirdPersonDistance = camDist;
        }

        // Погода у нового мира своя, и догоняется она сразу: плавный
        // переход от погоды ПРОШЛОГО мира не имел бы смысла.
        weather.init(seed);
        weather.snap(world->generator(), playerSpawn, dayCycle.worldSeconds());
        precip.reset();
        world::particles().reset();
        world::fires().reset();

        // Имя по умолчанию — чтобы мир было чем назвать в списке.
        // Игрок переименует его на экране создания, если захочет.
        world::defaultWorldName(worldName, sizeof(worldName), seed);
        if (ui) {
            ui->currentWorldSeed = seed;
            ui->currentWorldName = worldName;
        }

        LOGI("мир: зерно %llu, появление (%.1f, %.1f, %.1f), "
             "построено чанков для проверки места: %u",
             (unsigned long long)seed, (double)playerSpawn.x,
             (double)playerSpawn.y, (double)playerSpawn.z,
             probe.chunksBuilt());
        LOGI("знак начала пути: %s — (%d, %d, %d), блоков %u",
             world::startMarkerKindName(startMarker.kind), startMarker.at.x,
             startMarker.at.y, startMarker.at.z, (u32)startMarker.blocks.size());
        // Срез у начала пути — в журнал: где что стоит, по нему
        // разбирают «глава не выдалась» и «башни не видно».
        {
            const world::SlicePlan& sl = world::slicePlan(seed);
            LOGI("срез: дорога на %s, найдено мест %u из %u",
                 world::sliceDirName(sl.dir), sl.found(), (u32)world::SliceRole::Count);
            for (u32 r = 0; r < (u32)world::SliceRole::Count; ++r) {
                const world::SliceSite& site = sl.sites[r];
                if (site.exists)
                    LOGI("  %s — (%d, %d, %d)", world::sliceRoleName((world::SliceRole)r),
                         site.center.x, site.center.y, site.center.z);
                else
                    LOGW("  %s — места не нашлось", world::sliceRoleName((world::SliceRole)r));
            }
        }
    }

    /// Создать мир с этим названием и зерном и сразу сохранить его в
    /// выбранный слот: слот занят с первой минуты, и второй новый мир
    /// его уже не возьмёт.
    void createWorld(const std::string& name, const std::string& seedText,
                     u32 profile, u32 slot) {
        // Пустое поле зерна — не ошибка, а «мне всё равно»:
        // именно так мир и создают в первый раз.
        const u64 seed = !seedText.empty() ? world::seedFromText(seedText.c_str())
                                           : world::randomWorldSeed();
        makeWorld(seed);

        if (!name.empty())
            std::snprintf(worldName, sizeof(worldName), "%s", name.c_str());
        else
            world::defaultWorldName(worldName, sizeof(worldName), seed);

        setHome({ true, profile, slot });
        saveWorld();

        if (ui) {
            ui->currentWorldSeed = seed;
            ui->currentWorldName = worldName;
            ui->enterGame();
            ui->notify(cfg::T(cfg::StrKey::Notif_WorldCreated),
                       ui::theme::NoticeKind::Good);
        }
    }

    /// Сохранить открытый мир в его слот. Своего нет — в первый
    /// свободный. Свободных нет — не сохранять и сказать игроку:
    /// занятый слот без его согласия не переписывается (DECISIONS Р19).
    /// Раньше мир ложился в слот автосохранения, не глядя, что там, —
    /// и первый мир запуска при занятых слотах (прошлый не открылся)
    /// молча стирал чей-то мир. Создание мира спрашивает заранее и
    /// приходит сюда уже со слотом.
    void saveWorld() {
        if (lookSession_) {
            LOGI("сохранение: сеанс замера заметности лестницы — мир не сохраняется");
            return;
        }
        if (!home_.valid) {
            u32 p = 0, s = 0;
            if (!save::firstFreeSlot(saveMgr.slots(), p, s)) {
                LOGW("сохранение: свободных слотов нет — мир не сохранён");
                // Один раз за мир: автосохранение повторяло бы это
                // каждые несколько минут.
                if (ui && !noFreeSlotTold_)
                    ui->notify(cfg::T(cfg::StrKey::Save_NoFreeSlot),
                               ui::theme::NoticeKind::Danger);
                noFreeSlotTold_ = true;
                return;
            }
            setHome({ true, p, s });
        }
        doSave(home_.profile, home_.slot);
    }
    /// Игроку уже сказано, что этому миру некуда сохраниться.
    bool noFreeSlotTold_ = false;

    /// Запомнить, в каком мире играли: с него начнётся следующий
    /// запуск. Пишется в настройки сразу — приложение на Android
    /// закрывают, не выходя из него.
    void rememberWorld(u32 profile, u32 slot) {
        auto& st = cfg::settings();
        if (st.lastProfile == (i32)profile && st.lastSlot == (i32)slot) return;
        st.lastProfile = (i32)profile;
        st.lastSlot    = (i32)slot;
        st.save(settingsPath);
    }

    /// Запасная загрузка: первый файл из общего каталога.
    void importFromFolder(u32 p, u32 s) {
        const std::string dir = save::exportDir(internalDataPath.c_str(),
                                                externalDataPath.c_str());
        const auto files = save::listExports(dir);
        if (!ui) return;
        if (files.empty()) {
            ui->notify(std::string(cfg::T(cfg::StrKey::Notif_ImportFailed)) +
                       ": " + dir, ui::theme::NoticeKind::Danger);
            return;
        }
        applyImport(files[importPick % files.size()], p, s);
        ++importPick;
    }

    /// Положить выбранный файл в слот и сказать об этом игроку.
    void applyImport(const std::string& file, u32 p, u32 s) {
        const auto st = save::importSlot(file, saveMgr.slots().slot(p, s));
        // Загруженный файл лёг в слот открытого мира — слот теперь
        // чужой, и следующее сохранение не должно его затереть.
        if (st == save::TransferStatus::Ok && home_.valid &&
            home_.profile == p && home_.slot == s)
            setHome({});
        if (!ui) return;
        if (st == save::TransferStatus::Ok) {
            refreshSlots();
            ui->notify(cfg::T(cfg::StrKey::Notif_Imported),
                       ui::theme::NoticeKind::Good);
        } else {
            ui->notify(std::string(cfg::T(cfg::StrKey::Notif_ImportFailed)) +
                       ": " + cfg::T(save::transferText(st)),
                       ui::theme::NoticeKind::Danger);
        }
    }

    void doSave(u32 profile, u32 slot) {
        if (!player || !world || !npcSpawner || lookSession_) return;
        dbg::Scope saveScope(dbg::SaveMs);
        auto sl = saveMgr.slots().slot(profile, slot);

        auto st = saveMgr.save(sl, *world, registry,
                               player->entity(), worldDelta,
                               worldSeed, playtime.seconds(), dayCycle,
                               *npcSpawner, treasures, worldName, spawner.get());

        if (st == save::SaveStatus::Ok) {
            lastSaveProfile = profile;
            lastSaveSlot    = slot;
            // Сохранили в слот — мир теперь живёт там: выход и автосейв
            // пойдут туда же.
            setHome({ true, profile, slot });
            rememberWorld(profile, slot);
            if (ui) {
                // Что сохранилось — по имени мира: «P1 S1» латиницей
                // не говорило ничего (И9).
                char buf[96];
                std::snprintf(buf, sizeof(buf), "%s: %s",
                              cfg::T(cfg::StrKey::Notif_Saved), worldName);
                ui->setStatus(buf);
            }
            refreshSlots();
        } else {
            LOGE("сохранение в П%u С%u не удалось: %s", profile + 1, slot + 1,
                 save::statusString(st));
            if (ui) ui->notify(cfg::T(save::problemText(st, true)),
                               ui::theme::NoticeKind::Danger);
        }
    }

    void doLoad(u32 profile, u32 slot) {
        if (!player || !world || !npcSpawner) return;
        auto sl = saveMgr.slots().slot(profile, slot);

        // Сначала — всё сохранение с диска, разобранное в черновик.
        // Не открылось (другая версия, повреждён, нет части) — открытый
        // мир остаётся как был: перестроить его под зерно сохранения и
        // потом споткнуться о чтение значило бы молча потерять и его,
        // и несохранённое в нём (DECISIONS Р19).
        save::LoadedSave loaded;
        if (const auto rs = saveMgr.read(sl, loaded); rs != save::SaveStatus::Ok) {
            LOGW("мир П%u С%u не открыт: %s — открытый мир не тронут",
                 profile + 1, slot + 1, save::statusString(rs));
            if (ui) ui->notify(cfg::T(save::problemText(rs, false)),
                               ui::theme::NoticeKind::Danger);
            return;
        }
        const save::SlotMeta& meta = loaded.meta;

        // Сейв хранит зерно СВОЕГО мира, и загрузка в чужой мир
        // отбивается по несовпадению зерна. Пока зерно было
        // константой, этого не случалось никогда; со случайным зерном
        // при запуске не грузился бы ни один сейв. Поэтому мир
        // перестраивается под сейв — уже прочитанный и проверенный.
        if (meta.seed != worldSeed) makeWorld(meta.seed);

        u64 loadedSeed = worldSeed;
        u32 loadedPlaytime = 0;

        auto st = saveMgr.apply(loaded, *world, registry, player->entity(),
                                worldDelta, &loadedSeed, &loadedPlaytime,
                                &dayCycle, *npcSpawner, treasures, spawner.get());

        if (st == save::SaveStatus::Ok) {
            worldSeed = loadedSeed;
            playtime.set(loadedPlaytime);
            // Имя мира живёт в метаданных слота: мир, открытый из
            // списка, обязан и называться так же, как в списке.
            if (meta.worldName[0] != '\0')
                std::snprintf(worldName, sizeof(worldName), "%s", meta.worldName);
            if (ui) {
                ui->currentWorldSeed = worldSeed;
                ui->currentWorldName = worldName;
            }
            lastSaveProfile = profile;
            lastSaveSlot    = slot;
            setHome({ true, profile, slot });
            rememberWorld(profile, slot);

            if (auto* tf = registry.get<ecs::Transform>(player->entity())) {
                player->controller.setPosition(tf->position);
            }
            // Время в загруженном мире другое, а погода считается от
            // него: без этого первые полминуты в мире стояла бы погода
            // того момента, когда сейв открывали.
            weather.snap(world->generator(),
                         player->controller.state().position,
                         dayCycle.worldSeconds());

            // Загруженная репутация — не событие: объявлять смену тира
            // за прошлую жизнь незачем.
            player->resyncReputationBaseline();
            // Здоровье из сейва — тоже не событие: трясти камеру за
            // урон прошлой жизни незачем.
            player->resyncImpactBaseline();
            if (ui) {
                char buf[96];
                std::snprintf(buf, sizeof(buf), "%s: %s",
                              cfg::T(cfg::StrKey::Notif_Loaded), worldName);
                ui->setStatus(buf);
                ui->setDialogueActive(false);
                // Открытый мир — это вход в игру, откуда бы его ни
                // открыли: из списка миров в главном меню или из
                // сохранений в паузе.
                ui->enterGame();
            }
        } else {
            // Сюда не доходит: черновик уже разобрал те же байты тем же
            // кодом. Дошло — ошибка в коде загрузки, и игроку — то же,
            // что о повреждённом мире.
            LOGE("мир П%u С%u прочитан, но не лёг в мир: %s",
                 profile + 1, slot + 1, save::statusString(st));
            if (ui) ui->notify(cfg::T(save::problemText(st, false)),
                               ui::theme::NoticeKind::Danger);
        }
    }

    // ============================================================
    // Экранные кнопки. Координаты — NDC с Y вверх: (-1,-1) — левый
    // нижний угол экрана. Порядок регистрации обязан совпадать с
    // config::ButtonSlot, иначе сохранённые сдвиги уедут не туда.
    // ============================================================
    /// Видны ли сейчас круглые кнопки. Меняется вместе с тем,
    /// открыто ли меню, и ровно тогда же меняется их доступность
    /// для касания.
    bool padButtonsVisible_ = true;
    /// Какие кнопки видны сейчас — по способностям и руке (бит на слот).
    u32  padSlotMask_ = ~0u;
    /// Кнопки сейчас убраны меню (а не тем, что играют не пальцем).
    bool padBlocked_ = false;
    /// Последний ввод — палец; иначе кнопки на экране прячутся (К5, W3).
    bool touchLast_ = true;
    /// Последний ввод — геймпад: тогда его отключение ставит игру на
    /// паузу (onPadRemoved). Играют пальцем, мышью или клавиатурой —
    /// отключение лежавшего рядом геймпада игру не трогает.
    bool padLast_ = false;

    // ============================================================
    // Изометрический снимок мира
    // ============================================================
    //
    // Два заказа на одном движке: предпросмотр и итоговый снимок.
    // Отличаются ТОЛЬКО разрешением — путь, геометрия, проекция,
    // порядок рисования, материалы и свет у них общие. Если бы
    // предпросмотр рисовало что-то своё, игрок выбирал бы по одной
    // картинке, а получал другую.
    void startIsoJob(bool finalShot) {
        if (!isoReady_ || !ui || !player) return;

        const glm::vec3 pos = player->controller.state().position;
        render::IsoRequest req;
        req.area = render::iso::areaAround(pos, ui->iso.size);
        req.view = (render::iso::View)(ui->iso.view & 3u);

        if (finalShot) {
            // Итоговое разрешение НЕ привязано к экрану телефона:
            // снимок 512 блоков на экране 2306x1080 всё равно должен
            // быть картой, а не скриншотом.
            req.pixelsPerBlock = ISO_FINAL_PX_PER_BLOCK;
            req.maxSide        = ISO_FINAL_MAX_SIDE;
        } else {
            req.pixelsPerBlock = ISO_PREVIEW_PX_PER_BLOCK;
            req.maxSide        = ISO_PREVIEW_MAX_SIDE;
        }

        // Территорию уже подготовили и меши построили — тогда смена
        // стороны или разрешения это просто перерисовка.
        if (!isoSnap.rerender(req)) isoSnap.begin(req);

        ui->iso.centerX = req.area.x0 + req.area.size / 2;
        ui->iso.centerZ = req.area.z0 + req.area.size / 2;
        ui->iso.stage    = (u8)isoSnap.stage();
        ui->iso.error    = (u8)isoSnap.error();
        ui->iso.progress = isoSnap.progress();
    }

    /// Шаг снимка. Зовётся раз в кадр, пока открыт его экран.
    void tickIso() {
        if (!isoReady_ || !ui || !world) return;
        if (ui->screen != ui::Screen::IsoSnapshot) return;

        const render::IsoStage before = isoSnap.stage();
        isoSnap.step(*world);

        ui->iso.stage    = (u8)isoSnap.stage();
        ui->iso.error    = (u8)isoSnap.error();
        ui->iso.progress = isoSnap.progress();
        ui->iso.outW     = isoSnap.width();
        ui->iso.outH     = isoSnap.height();

        if (isoSnap.stage() != render::IsoStage::Ready) return;
        if (before == render::IsoStage::Ready) return;      // уже разобрали

        // ---- Готово: показать и, если просили, сохранить ----
        showIsoPreview();

        if (!isoCapturing_) return;
        isoCapturing_ = false;
        ui->iso.capturing = false;

        const std::string path = render::saveIsoSnapshot(
            internalDataPath.c_str(), externalDataPath.c_str(),
            ui->iso.centerX, ui->iso.centerZ, isoSnap.request().area.size,
            isoSnap.request().view, (i64)std::time(nullptr),
            isoSnap.pixels().data(), isoSnap.width(), isoSnap.height());

        if (path.empty()) {
            // Не сохранили — это ошибка сохранения, а не рендера, и
            // сказать надо именно так.
            ui->iso.stage = (u8)render::IsoStage::Failed;
            ui->iso.error = 4;                       // Iso_ErrSave
            LOGE("снимок: не удалось сохранить файл");
            return;
        }
        ui->iso.savedPath = path;
        ui->setStatus(cfg::L().get(cfg::StrKey::Iso_Saved));
    }

    /// Задача расчёта карты слоёв (см. GenLayerJob).
    static void runGenLayerJob(void* data) {
        auto* holder = static_cast<std::shared_ptr<GenLayerJob>*>(data);
        const std::shared_ptr<GenLayerJob> job = *holder;
        delete holder;
        if (!job->cancel.load(std::memory_order_relaxed)) {
            job->gen = std::make_unique<world::TerrainGenerator>(job->seed);
            job->ok = world::buildGenLayerGrid(*job->gen, job->cx, job->cz, job->px,
                                               job->scale, job->grid, &job->cancel,
                                               &job->rows);
        }
        job->done.store(true, std::memory_order_release);
    }

    /// Экран слоёв генерации: заказать расчёт, забрать готовое,
    /// перекрасить под выбранный слой. Раз в кадр, пока экран открыт.
    void tickGenLayers() {
        if (!ui) return;
        if (ui->screen != ui::Screen::GenLayers) {
            // Ушли с экрана — считать незачем. Готовую карту держим:
            // вернётся — увидит её сразу.
            if (genJob_) { genJob_->cancel.store(true, std::memory_order_relaxed); genJob_.reset(); }
            return;
        }
        auto& v = ui->genView;
        if (v.scaleIdx >= ui::UiSystem::GEN_SCALE_COUNT) v.scaleIdx = 1;
        const i32 scale = ui::UiSystem::GEN_SCALES[v.scaleIdx];
        const glm::vec3 at = player ? player->controller.state().position : glm::vec3(0.f);
        v.playerX = at.x;
        v.playerZ = at.z;

        // ---- Готово? ----
        if (genJob_ && genJob_->done.load(std::memory_order_acquire)) {
            if (genJob_->ok) { genDone_ = genJob_; genShownLayer_ = ~0u; }
            genJob_.reset();
        }

        // ---- Нужен новый расчёт? ----
        const bool stale = !genDone_ || genDone_->scale != scale ||
                           genDone_->seed != worldSeed || v.recenter != genRecenterSeen_;
        if (stale && !genJob_ && jobs::gJobs.running()) {
            auto job = std::make_shared<GenLayerJob>();
            job->seed = worldSeed;
            job->cx = (i32)std::floor(at.x);
            job->cz = (i32)std::floor(at.z);
            job->px = GEN_LAYER_PX;
            job->scale = scale;
            genRecenterSeen_ = v.recenter;
            genJob_ = job;
            jobs::gJobs.submit(&runGenLayerJob, new std::shared_ptr<GenLayerJob>(job));
        }
        v.busy = genJob_ != nullptr;
        v.progress = genJob_ ? (f32)genJob_->rows.load(std::memory_order_relaxed) /
                                   (f32)std::max(1, genJob_->px)
                             : 1.f;

        // ---- Перекрасить под выбранный слой ----
        if (!genDone_ || genShownLayer_ == v.layer) return;
        genShownLayer_ = v.layer;
        std::vector<u8> rgb;
        world::renderGenLayer(*genDone_->gen, genDone_->grid, (world::GenLayer)v.layer, rgb);
        const u32 n = (u32)genDone_->grid.px;
        std::vector<u8> rgba((usize)n * n * 4);
        for (usize i = 0, c = (usize)n * n; i < c; ++i) {
            rgba[i * 4 + 0] = rgb[i * 3 + 0];
            rgba[i * 4 + 1] = rgb[i * 3 + 1];
            rgba[i * 4 + 2] = rgb[i * 3 + 2];
            rgba[i * 4 + 3] = 255;
        }
        // Прежнюю картинку ещё читают кадры, ушедшие в GPU (см.
        // showIsoPreview). Перекраска — по нажатию, ожидание не видно.
        vk.waitIdle();
        ui->setGenLayerImage(VK_NULL_HANDLE, VK_NULL_HANDLE);
        genLayerTex.destroy();
        v.ready = false;
        // Пиксели чёткие, без размытия: карта — это данные, и граница
        // биома не должна расплываться в градиент.
        if (!genLayerTex.create(vk.device(), vk.physicalDevice(), vk.gfxQueue(), vk.gfxFamily(),
                                n, n, VK_FORMAT_R8G8B8A8_UNORM, rgba.data(), rgba.size(),
                                VK_FILTER_NEAREST)) {
            LOGW("слои мира: текстура не создана");
            return;
        }
        ui->setGenLayerImage(genLayerTex.view(), genLayerTex.sampler());
        v.ready = true;
        v.cx = genDone_->cx;
        v.cz = genDone_->cz;
        v.px = genDone_->grid.px;
        v.scale = genDone_->scale;
    }

    /// Кладёт готовую картинку в текстуру интерфейса.
    void showIsoPreview() {
        if (!ui) return;
        const auto& px = isoSnap.pixels();
        const u32 w = isoSnap.width(), h = isoSnap.height();
        if (px.empty() || w == 0 || h == 0) return;

        // Текстура интерфейса четырёхканальная, а снимок трёхканальный:
        // альфа у карты одна на всю картинку и хранить её незачем.
        std::vector<u8> rgba((usize)w * h * 4);
        for (usize i = 0, n = (usize)w * h; i < n; ++i) {
            rgba[i * 4 + 0] = px[i * 3 + 0];
            rgba[i * 4 + 1] = px[i * 3 + 1];
            rgba[i * 4 + 2] = px[i * 3 + 2];
            rgba[i * 4 + 3] = 255;
        }

        // Прежнюю картинку ещё читают кадры, ушедшие в GPU: экран
        // снимка рисует её каждый кадр. Уничтожать её и переписывать
        // набор дескрипторов, привязанный в этих кадрах, можно только
        // после того, как они отработают. Готовый снимок приходит раз
        // в несколько секунд, и ожидание здесь ничего не стоит.
        vk.waitIdle();
        isoPreviewTex.destroy();
        if (!isoPreviewTex.create(vk.device(), vk.physicalDevice(),
                                  vk.gfxQueue(), vk.gfxFamily(),
                                  w, h, VK_FORMAT_R8G8B8A8_UNORM,
                                  rgba.data(), rgba.size(),
                                  VK_FILTER_LINEAR)) {
            LOGW("снимок: текстура предпросмотра не создана");
            return;
        }
        ui->setPreviewImage(isoPreviewTex.view(), isoPreviewTex.sampler());
    }

    // ============================================================
    // Главное меню, превью миров
    // ============================================================

    /// Перечитать слоты: и для списков, и для превью.
    ///
    /// Превью, чьих миров не осталось ни в одном слоте, удаляются;
    /// мир в памяти своё сохраняет — он ещё будет сохранён.
    void refreshSlots() {
        if (!ui) return;
        ui->refreshSlotMeta(saveMgr.slots());
        std::vector<u64> keep{ worldSeed };
        for (const auto& row : ui->slotMeta)
            for (const auto& m : row)
                if (m.exists) keep.push_back(m.seed);
        save::prunePreviews(saveMgr.slots().savesDir(), keep);
        previewsDirty_ = true;
    }

    /// Снять превью текущего мира: изометрический снимок 64x64 блока
    /// вокруг игрока, тем же IsoSnapshot, что и снимок из настроек.
    ///
    /// Зовётся при выгрузке мира и доводит снимок до конца сразу:
    /// кадров после этого не будет (см. IsoSnapshot::runNow).
    bool renderWorldPreview() {
        if (!isoReady_ || !world || !player || worldSeed == 0) return false;
        const auto t0 = std::chrono::steady_clock::now();

        render::IsoRequest req;
        req.area = render::iso::areaAround(player->controller.state().position,
                                           WORLD_PREVIEW_BLOCKS);
        req.pixelsPerBlock = WORLD_PREVIEW_PX_PER_BLOCK;
        req.maxSide        = WORLD_PREVIEW_MAX_SIDE;

        // Снимок из настроек, если он шёл, этим заказом снят: у снимка
        // один движок. Экран снимка при следующем открытии закажет
        // свой заново.
        isoCapturing_ = false;
        if (ui) { ui->iso.capturing = false; ui->iso.stage = 0; }

        if (!isoSnap.runNow(req, *world, WORLD_PREVIEW_MAX_SEC)) {
            LOGW("превью мира не снято (ошибка %d)", (int)isoSnap.error());
            return false;
        }
        const std::string path =
            save::worldPreviewPath(saveMgr.slots().savesDir(), worldSeed);
        const bool ok = render::writePngFile(path.c_str(),
                                             isoSnap.pixels().data(),
                                             isoSnap.width(), isoSnap.height());
        const f32 ms = std::chrono::duration<f32, std::milli>(
            std::chrono::steady_clock::now() - t0).count();
        LOGI("превью мира: %ux%u за %.0f мс -> %s%s", isoSnap.width(),
             isoSnap.height(), (double)ms, path.c_str(), ok ? "" : " (не записано)");
        previewsDirty_ = true;
        return ok;
    }

    /// Собрать атлас превью заново, если экран миров открыт и превью
    /// менялись. Дёшево, когда делать нечего: два сравнения в кадр.
    void tickWorldPreviews() {
        if (!previewsDirty_ || !ui || ui->screen != ui::Screen::Worlds) return;
        previewsDirty_ = false;

        const u32 P = save::SaveSlotManager::NUM_PROFILES;
        const u32 S = save::SaveSlotManager::NUM_SLOTS;
        std::vector<std::vector<u8>> pix(P * S);
        std::vector<ui::PreviewImage> imgs(P * S);
        for (u32 p = 0; p < P; ++p) {
            for (u32 sl = 0; sl < S; ++sl) {
                const auto& m = ui->slotMeta[p][sl];
                if (!m.exists) continue;
                const u32 i = p * S + sl;
                u32 w = 0, h = 0;
                const std::string path =
                    save::worldPreviewPath(saveMgr.slots().savesDir(), m.seed);
                if (render::readPngFile(path.c_str(), pix[i], w, h))
                    imgs[i] = { pix[i].data(), w, h };
            }
        }
        const ui::PreviewAtlas atlas = ui::buildPreviewAtlas(imgs, S);

        // Прежний атлас ещё читают кадры, ушедшие в GPU.
        vk.waitIdle();
        ui->setWorldPreviewImage(VK_NULL_HANDLE, VK_NULL_HANDLE);
        worldPreviewTex.destroy();
        for (u32 i = 0; i < P * S; ++i)
            ui->worldPreview[i / S][i % S] =
                i < atlas.cells.size() ? atlas.cells[i] : ui::PreviewCell{};
        if (atlas.width == 0) return;

        if (!worldPreviewTex.create(vk.device(), vk.physicalDevice(),
                                    vk.gfxQueue(), vk.gfxFamily(),
                                    atlas.width, atlas.height,
                                    VK_FORMAT_R8G8B8A8_UNORM,
                                    atlas.rgba.data(), atlas.rgba.size(),
                                    VK_FILTER_LINEAR)) {
            LOGW("превью миров: текстура не создана");
            for (auto& row : ui->worldPreview) row.fill(ui::PreviewCell{});
            return;
        }
        ui->setWorldPreviewImage(worldPreviewTex.view(), worldPreviewTex.sampler());
    }

    /// Встать в главное меню над текущим миром.
    void enterMainMenu() {
        if (!ui) return;
        ui->enterMainMenu();
        // Меню смотрит на мир в то же время суток, что и игрок, — но
        // своими часами: игровые в меню стоят.
        menuDay_ = dayCycle;
        if (menuDay_.isNight())
            menuDay_.reset(MENU_NIGHT_SHOW_TIME,
                           menuDay_.day() + (menuDay_.timeOfDay() >= 0.5f ? 1u : 0u));
        // Облёт начинается из-за спины игрока: первый кадр меню — тот
        // же вид, что был в игре, только камера отходит и поднимается.
        menuYaw_ = cameraYawPitch.x;
        touch.cancelAll();
    }

    /// «Продолжить» в главном меню: мир уже открыт, в него просто
    /// входим.
    void enterGameFromMenu() {
        if (!ui) return;
        ui->enterGame();
        // Погода в меню шла по часам меню; в игре — по игровым.
        if (world && player)
            weather.snap(world->generator(), player->controller.state().position,
                         dayCycle.worldSeconds());
        touch.cancelAll();
    }

    /// Пауза → главное меню: сохранить, снять превью, выйти.
    void exitToMenu() {
        if (!ui || !player || !world) return;
        saveWorld();
        renderWorldPreview();
        enterMainMenu();
    }

    /// Круглые кнопки видны и нажимаются только там, где есть
    /// управление.
    ///
    /// Рисуются они только поверх чистого HUD, а ловили касание
    /// всегда: setButtonVisible не вызывал никто, и все они оставались
    /// visible навсегда. Фон инвентаря не является интерактивным
    /// прямоугольником, поэтому тап по пустому месту проваливался
    /// сквозь меню на невидимую кнопку — включая DIG и PUT, которые
    /// меняют мир.
    ///
    /// И только когда играют пальцем (К5, W3): мышью, клавиатурой или
    /// геймпадом они не нужны и лишь закрывают мир — прячутся до первого
    /// касания. Кроме редактора их раскладки: там расставляют именно их.
    void syncPadButtons(bool blocked) {
        const bool editor = ui && ui->screen == ui::Screen::ButtonLayout;
        const bool show = controls::padButtonsShown(blocked, touchLast_, editor);
        // Пояс обходит кнопки, которые будут на HUD, — и под меню тоже:
        // иначе он менял бы форму, стоит открыть сумку (И15).
        if (ui) ui->setPadOnHud(controls::padButtonsShown(false, touchLast_, editor));
        // Каждая кнопка — ещё и по тому, нужна ли она участнику: защита,
        // финишер и рывок — со способностью, «поставить» и «предмет» —
        // по руке («Первые пять минут»).
        controls::PadNeeds needs;
        if (player) {
            if (const auto* ab = registry.get<progression::Abilities>(player->entity()))
                needs.abilities = ab->known;
            needs.blockInHand = player->selectedBlock() != 0;
            if (const auto* inv = player->inventory()) {
                const auto& s = inv->at(items::INV_HOTBAR_OFFSET + inv->activeHotbar);
                needs.usableInHand = !s.empty() && items::usableFromHand(s.itemId);
            }
        }
        u32 mask = 0;
        for (u32 i = 0; i < cfg::Settings::BUTTON_SLOTS; ++i)
            if (show && controls::padSlotNeeded(i, needs, editor)) mask |= 1u << i;
        if (padButtonsVisible_ != show || padSlotMask_ != mask) {
            padButtonsVisible_ = show;
            padSlotMask_ = mask;
            for (u32 i = 0; i < cfg::Settings::BUTTON_SLOTS; ++i)
                if (buttonIds_[i])
                    touch.setButtonVisible(buttonIds_[i], (mask >> i) & 1u);
        }
        // Зажатую кнопку и джойстик тоже снимаем: иначе палец,
        // опущенный до открытия меню, остаётся «нажатым» внутри
        // него и отпускается уже неизвестно где. Спрятанные оттого, что
        // играют не пальцем, — нет: то, что держат мышь и геймпад, они
        // и держат.
        if (blocked && !padBlocked_) touch.cancelAll();
        padBlocked_ = blocked;
    }

    /// Ввод не пальцем — кнопки на экране больше не нужны.
    void noteNonTouchInput() { touchLast_ = false; setPadLast(false); }
    /// Ввод с геймпада: кнопки на экране прячутся, как от клавиатуры, —
    /// сразу, а не в следующем кадре: пояс по крестовине считает ячейки
    /// по раскладке без кнопок.
    void notePadInput() {
        const bool was = touchLast_;
        touchLast_ = false;
        setPadLast(true);
        if (was) syncPadButtons(padBlocked_);
    }
    /// Играют геймпадом — интерфейс показывает крестовину в игре.
    void setPadLast(bool on) {
        padLast_ = on;
        if (ui) ui->setPadPlay(on);
    }

    // ---- Меню клавиатурой и геймпадом (К5, W6) ----

    /// Нажали сторону: шаг сразу, дальше — повтором (menuNavTick).
    void navPress(i32 d, bool down) {
        if (down) {
            ui->navigate((ui::UiSystem::NavDir)d);
            navKey_ = d;
            navRepeat_.dir = d;
            navRepeat_.t = controls::MenuNavRepeat::FIRST_S;
        } else if (navKey_ == d) {
            navKey_ = controls::NAV_NONE;
        }
    }

    /// Отпустили кнопку, которой в игре держали действие, уже в меню:
    /// действие отпускается, а не остаётся зажатым до выхода из меню.
    void releaseIfHeld(controls::Action a) {
        if (a != controls::Action::Count && held_[(u32)a]) performAction(a, false);
    }

    bool menuKeyboard(platform::KeyCode k, bool down) {
        using K = platform::KeyCode;
        // Подсказки внизу — клавишами, раз ходят клавишами.
        if (down) ui->noteNavSource(ui::UiSystem::NavSource::Keys);
        switch (k) {
            case K::Up:    navPress(0, down); return true;
            case K::Down:  navPress(1, down); return true;
            case K::Left:  navPress(2, down); return true;
            case K::Right: navPress(3, down); return true;
            case K::Enter: case K::Space:
                if (down) ui->activateFocus();
                else      releaseIfHeld(binds_.actionForKey(k));
                return true;
            case K::Tab:
                if (down) ui->cycleTab(shiftHeld_ ? -1 : 1);
                else      releaseIfHeld(binds_.actionForKey(k));
                return true;
            default:
                return false;
        }
    }

    bool menuPad(platform::Key k, bool down) {
        using P = platform::Key;
        if (down) ui->noteNavSource(ui::UiSystem::NavSource::Pad);
        switch (k) {
            case P::PadUp:    navPress(0, down); return true;
            case P::PadDown:  navPress(1, down); return true;
            case P::PadLeft:  navPress(2, down); return true;
            case P::PadRight: navPress(3, down); return true;
            case P::PadA:
                if (down) ui->activateFocus();
                else      releaseIfHeld(binds_.actionForPad(k));
                return true;
            case P::PadB:
                if (down) ui->onBackPressed();
                else      releaseIfHeld(binds_.actionForPad(k));
                return true;
            // Select в меню — «назад», как B.
            case P::PadSelect:
                if (down) ui->onBackPressed();
                return true;
            case P::PadL1: case P::PadR1:
                if (down) ui->cycleTab(k == P::PadL1 ? -1 : 1);
                else      releaseIfHeld(binds_.actionForPad(k));
                return true;
            default:
                return false;
        }
    }

    /// Каждый кадр: держат сторону (или наклонили левый стик) — шаг с
    /// повтором; не в меню — повтор сброшен. На экране ввода — тоже
    /// шаг: геймпадом ходят по полям и клавишам экранной клавиатуры.
    void menuNavTick(f32 dt) {
        if (!ui || !ui->menuNavActive()) {
            navRepeat_ = {};
            navKey_ = controls::NAV_NONE;
            return;
        }
        // Карта крупно: левый стик её ведёт, правый — масштаб (3.5.6);
        // по меткам и кнопкам — крестовина.
        const bool onMap = ui->screen == ui::Screen::Map;
        if (onMap) ui->mapStick(padMove_.x, padMove_.y, padLook_.y, dt);
        i32 held = navKey_;
        if (held == controls::NAV_NONE && !onMap) {
            held = controls::stickNavDir(padMove_.x, -padMove_.y);
            if (held != controls::NAV_NONE) ui->noteNavSource(ui::UiSystem::NavSource::Pad);
        }
        const i32 d = navRepeat_.update(held, dt);
        if (d != controls::NAV_NONE) ui->navigate((ui::UiSystem::NavDir)d);
    }

    /// Кадр главного меню: мир живёт как фон, игры нет.
    ///
    /// Ни ввода, ни физики игрока, ни появления мобов, ни их ИИ, ни
    /// боя, ни автосейва: в меню игрока нельзя ни убить, ни сдвинуть.
    /// Идут только часы меню, погода, подгрузка чанков вокруг игрока
    /// и облёт камеры — тем же рендером, что в игре.
    void updateMainMenu(f32 dt) {
        // Мир из системного диалога выбирают теперь именно отсюда —
        // из списка миров в главном меню.
        {
            const std::string picked = services_.takePickedFile();
            if (!picked.empty())
                applyImport(picked, importInto.profile, importInto.slot);
        }

        syncPadButtons(!ui->padButtonsWanted());
        touch.setJoystickKeepOut(0.f, 0.f, 0.f, 0.f);

        menuDay_.tick(dt);
        const glm::vec3 focus = player->controller.state().position;

        weather.update(world->generator(), focus, menuDay_.worldSeconds(),
                       menuDay_.sunElevation(), dt);
        const glm::vec3 eye = render->camera().position();
        precip.setDensity(render::particleBudget(
            effectiveGraphics().particles).precipDensity);
        precip.update(*world, eye, weather.precip(), weather.snowMix(),
                      weather.wind(), dt);
        world::chimneySmoke(*world, eye, dt);
        world::particles().update(*world, eye, dt);
        audio::events().setRain(weather.precip() * (1.f - weather.snowMix()));

        world->update(focus);

        // ---- Облёт ----
        menuYaw_ = std::remainder(menuYaw_ + dt * MENU_ORBIT_RAD_PER_SEC,
                                  6.28318531f);
        auto& cam = render->camera();
        cam.setTargetPosition(focus);
        cam.setFirstPerson(false);
        cam.setThirdPersonDistance(MENU_ORBIT_DIST);
        cam.setThirdPersonHeight(MENU_ORBIT_HEIGHT);
        cam.setHeadBob(0.f, 0.f);
        cam.tickShake(dt);
        cam.setYawPitch(menuYaw_, MENU_ORBIT_PITCH);
        cam.setSunDir(menuDay_.sunDirection());
        cam.setSky(menuDay_.skyColor(), menuDay_.skyLight(), menuDay_.timeOfDay());
        cam.setWeather(weather.cloud(), weather.precip(), weather.rainbow(),
                       weather.snowMix(), weather.wind());
        cam.setWorldSeed(worldSeed);
        cam.followTarget(*world, cam.forward());

        {
            audio::AudioListener listener;
            listener.position = cam.position();
            listener.forward  = cam.forward();
            listener.up       = glm::vec3(0.f, 1.f, 0.f);
            audio::engine().update(dt, listener);
            musicCtx.paused = true;
            musicCtx.inCombat = false;
            musicCtx.nearbyHostiles = 0;
            musicDirector.update(dt, musicCtx);
        }

        syncLayoutEditor();
        tickIso();
        tickGenLayers();
        tickWorldPreviews();

        ui->tickUi(dt);
        ui->setViewYaw(menuYaw_);

        evJump_ = evBreak_ = evPlace_ = evAttack_ = evFinish_ =
            evInteract_ = evUseItem_ = evDash_ = evBlock_ = false;
        touch.endFrame();
    }

    // ============================================================
    // Презентация
    // ============================================================
    //
    // Экран презентации открывает главное меню; ролик строится, когда
    // движок видит этот экран, и уходит, когда экран закрыт — кнопкой,
    // «Назад» или сменой окна. Один признак вместо пары «открыть /
    // закрыть»: закрыть экран можно многими путями, и ни один из них
    // не обязан помнить про мир ролика.

    /// Кадр презентации.
    /// @return true — кадр отдан ролику, игры и меню в нём нет.
    bool updatePresentation(f32 dt) {
        const bool want = ui && ui->screen == ui::Screen::Presentation;
        if (!want) {
            if (presentation_) stopPresentation();
            return false;
        }
        if (!presentation_) startPresentation();
        present::Presentation& P = *presentation_;

        syncPadButtons(true);
        touch.setJoystickKeepOut(0.f, 0.f, 0.f, 0.f);

        P.precip().setDensity(render::particleBudget(
            effectiveGraphics().particles).precipDensity);
        P.update(dt);
        if (P.takeLightsChanged()) render->invalidateLights();

        // ---- Камера и небо: из сценария ----
        const present::Sample& s = P.now();
        world::DayCycle day;
        day.reset(s.timeOfDay);
        auto& cam = render->camera();
        cam.setCinematic(true);
        cam.setFirstPerson(false);
        cam.setHeadBob(0.f, 0.f);
        cam.setTargetPosition(s.eye);
        cam.setYawPitch(s.yaw, s.pitch);
        cam.setSunDir(day.sunDirection());
        cam.setSky(day.skyColor(), day.skyLight(), day.timeOfDay());
        cam.setWeather(s.cloud, s.rain, s.rainbow, 0.f,
                       glm::vec2(present::WIND_X, present::WIND_Z));
        cam.setWorldSeed(present::SCENE_SEED);
        cam.followTarget(P.world(), cam.forward());

        {
            audio::AudioListener listener;
            listener.position = cam.position();
            listener.forward  = cam.forward();
            listener.up       = glm::vec3(0.f, 1.f, 0.f);
            audio::engine().update(dt, listener);
            audio::events().setRain(s.rain);
            musicCtx.paused = true;
            musicCtx.inCombat = false;
            musicCtx.nearbyHostiles = 0;
            musicDirector.update(dt, musicCtx);
        }

        // ---- Что показать поверх ----
        ui::PresentationView& v = ui->presentation;
        const present::Shot& sh = present::shots()[s.shot];
        v.loading      = P.loading();
        v.loadProgress = P.loadProgress();
        v.shot         = s.shot;
        v.shots        = present::shotCount();
        v.title        = sh.title;
        v.body         = sh.body;
        v.textAlpha    = s.textAlpha;
        v.progress     = s.progress;
        v.headline     = sh.beat == present::Beat::Title || sh.beat == present::Beat::Finale;
        v.markCount    = std::min<u32>(present::shotCount(), ui::PresentationView::MAX_MARKS);
        for (u32 i = 0; i < v.markCount; ++i) {
            v.marks[i] = present::shotStart(i) / present::totalDuration();
            v.tags[i]  = present::shots()[i].tag;
        }

        ui->tickUi(dt);
        ui->setViewYaw(s.yaw);

        evJump_ = evBreak_ = evPlace_ = evAttack_ = evFinish_ =
            evInteract_ = evUseItem_ = evDash_ = evBlock_ = false;
        touch.endFrame();
        return true;
    }

    /// Открыть ролик: мир игрока — из памяти, мир ролика — в неё.
    ///
    /// Мир игрока выгружается целиком, а не остаётся лежать рядом:
    /// два мира в памяти — это вдвое больше вокселей на телефоне ради
    /// мира, которого сейчас не видно. Ничего из него не теряется:
    /// правки игрока живут в save::WorldDeltaStore и лягут на чанки,
    /// когда меню построит их заново.
    void startPresentation() {
        if (world) {
            const auto coords = world->loadedCoords();
            for (const auto& c : coords) render->forgetChunk(c);
            world->removeChunks(coords);
        }
        world::particles().reset();
        world::fires().reset();
        precip.reset();
        render->invalidateLights();
        presentation_ = std::make_unique<present::Presentation>(
            cfg::settingsConst().graphics.viewDistance);
        ui->onPresentationNext = [this]() { if (presentation_) presentation_->next(); };
        ui->onPresentationGoto = [this](u32 shot) { if (presentation_) presentation_->go(shot); };
        touch.cancelAll();
        LOGI("презентация: мир ролика, зерно %llu, длина %.0f с",
             (unsigned long long)present::SCENE_SEED, (double)present::totalDuration());
    }

    /// Закрыть ролик: его чанки — из видеопамяти, его мир — из памяти.
    /// Мир игрока догрузится вокруг него в главном меню, как после
    /// загрузки сохранения.
    void stopPresentation() {
        presentation_->forgetAll([this](const world::ChunkCoord& c) {
            render->forgetChunk(c);
        });
        presentation_.reset();
        world::particles().reset();
        world::fires().reset();
        precip.reset();
        render->invalidateLights();
        render->camera().setCinematic(false);
        if (world && player)
            weather.snap(world->generator(), player->controller.state().position,
                         menuDay_.worldSeconds());
        touch.cancelAll();
        LOGI("презентация закрыта");
    }

    void setupButtons() {
        // Положения и размеры — в ui/hud_layout.h, вместе со всей
        // остальной экранной геометрией. Здесь остаются только
        // действия: две копии чисел уже однажды разъехались, и
        // «CAM» оказалась поверх «ATT».
        if (!ui) return;
        // Набор кнопок — ровно один, сколько бы раз ни появлялось окно.
        touch.clearButtons();
        const ui::HudLayout& L = ui->layout();
        auto add = [&](u32 slot, std::function<void(u32)> onPress) {
            const u32 id = touch.addButton(input::buttonCenterNdc(L, slot),
                                           input::buttonRadiusPx(L, slot),
                                           std::move(onPress), nullptr);
            // Шрифт HUD знает только латиницу до 95-го кода, поэтому
            // подписи короткие и заглавными.
            touch.setButtonLabel(id, input::buttonLabel(slot));
            touch.setButtonIcon(id, (i16)ui::padIcon(slot));
            return id;
        };

        btnAttack_   = add(cfg::Btn_Attack,   [this](u32) { evAttack_   = true; });
        btnFinisher_ = add(cfg::Btn_Finisher, [this](u32) { evFinish_   = true; });
        // Защита читается УДЕРЖАНИЕМ (isButtonHeld), но обработчик
        // нажатия всё равно обязателен: кнопка без действия не
        // доходит до геймпада и не видна проверке раскладки. Здесь
        // он поднимает защиту в тот же кадр, что и касание, — иначе
        // окно парирования начиналось бы на кадр позже.
        btnBlock_    = add(cfg::Btn_Block,    [this](u32) { evBlock_ = true; });
        // Обработчик обязателен: без него нажатие никуда не идёт.
        // Кнопка прыжка стояла с nullptr, и evJump_ не выставлялся
        // НИКОГДА — ни с экрана, ни с геймпада. Прыжок по кнопке не
        // происходил вовсе; работало только удержание в воде, где
        // читается jumpHeld, а не jumpPressed.
        btnJump_     = add(cfg::Btn_Jump,     [this](u32) { evJump_ = true; });
        btnBreak_    = add(cfg::Btn_Break,    [this](u32) { evBreak_    = true; });
        btnPlace_    = add(cfg::Btn_Place,    [this](u32) { evPlace_    = true; });
        btnInteract_ = add(cfg::Btn_Interact, [this](u32) { evInteract_ = true; });
        btnUseItem_  = add(cfg::Btn_UseItem,  [this](u32) { evUseItem_  = true; });
        btnDash_     = add(cfg::Btn_Dash,     [this](u32) { evDash_ = true; });
        btnCamera_   = add(cfg::Btn_Camera,   [this](u32) {
                if (!player) return;
                player->cameraMode =
                    (player->cameraMode == player::CameraMode::FirstPerson)
                        ? player::CameraMode::ThirdPerson
                        : player::CameraMode::FirstPerson;
            });

        buttonIds_[cfg::Btn_Attack]   = btnAttack_;
        buttonIds_[cfg::Btn_Finisher] = btnFinisher_;
        buttonIds_[cfg::Btn_Block]    = btnBlock_;
        buttonIds_[cfg::Btn_Jump]     = btnJump_;
        buttonIds_[cfg::Btn_Break]    = btnBreak_;
        buttonIds_[cfg::Btn_Place]    = btnPlace_;
        buttonIds_[cfg::Btn_Interact] = btnInteract_;
        buttonIds_[cfg::Btn_UseItem]  = btnUseItem_;
        buttonIds_[cfg::Btn_Camera]   = btnCamera_;
        buttonIds_[cfg::Btn_Dash]     = btnDash_;
        placedHudLayout_ = ui->hudLayoutVersion();

        // Перетаскивание кнопки сразу сохраняется в настройки.
        // Отпущенная кнопка уходит в черновик редактора, а не в файл:
        // в settings.cfg раскладка попадает только по «Применить».
        touch.setLayoutCallback([this](u32 buttonId, glm::vec2 off) {
            for (u32 i = 0; i < cfg::Settings::BUTTON_SLOTS; ++i) {
                if (buttonIds_[i] != buttonId) continue;
                if (ui) ui->layoutPicked(i, buttonId, off.x, off.y);
                break;
            }
        });

        applyInputSettings();
    }

    /// Кнопки — на места из текущей раскладки HUD, если она
    /// пересобралась с тех пор, как их ставили: вырез переезжает при
    /// повороте на 180°, рука и масштаб меняются в настройках на ходу.
    void placeButtons() {
        if (!ui || ui->hudLayoutVersion() == placedHudLayout_) return;
        input::placeButtons(touch, ui->layout(), buttonIds_);
        placedHudLayout_ = ui->hudLayoutVersion();
    }

    /// Переносит настройки управления в TouchInput. Вызывается при
    /// старте и после каждого изменения в меню.
    void applyInputSettings() {
        const auto& s = cfg::settingsConst();
        // Клавиши и кнопки геймпада — по раскладке игрока (К5, W4).
        binds_ = controls::Bindings::from(s);
        touch.setCameraSensitivity(s.cameraSensitivity);
        touch.invertX(s.invertX);
        touch.invertY(s.invertY);
        touch.setJoystickLeftHanded(s.joystickLeftHanded);
        touch.setJoystickRadius(s.joystickRadius);
        touch.setJoystickDeadzone(s.joystickDeadzone);
        touch.setJoystickOpacity(s.joystickOpacity);
        touch.setButtonScale(s.buttonScale);

        // ТЗ 5.2: свободное перемещение кнопок по экрану.
        for (u32 i = 0; i < cfg::Settings::BUTTON_SLOTS; ++i) {
            if (!buttonIds_[i]) continue;
            touch.setButtonOffset(buttonIds_[i],
                                  { s.buttonOffsetX[i], s.buttonOffsetY[i] });
            touch.setButtonSize(buttonIds_[i], s.buttonSize[i]);
        }
    }

    /// Редактор раскладки: ввод таскает кнопки, пока он открыт, и
    /// берёт раскладку из его черновика, когда её поменяли кнопки
    /// редактора. Закрыли редактор — ввод снова по настройкам: после
    /// «Применить» это новая раскладка, после «Назад» — прежняя.
    void syncLayoutEditor() {
        const bool editing = ui && ui->screen == ui::Screen::ButtonLayout;
        touch.setLayoutMode(editing);
        if (editing && ui->layoutVersion != seenLayoutVersion_) {
            seenLayoutVersion_ = ui->layoutVersion;
            for (u32 i = 0; i < cfg::Settings::BUTTON_SLOTS; ++i) {
                if (!buttonIds_[i]) continue;
                touch.setButtonOffset(buttonIds_[i],
                                      { ui->layoutEdit.offX[i], ui->layoutEdit.offY[i] });
                touch.setButtonSize(buttonIds_[i], ui->layoutEdit.size[i]);
            }
        }
        if (!editing && wasEditingLayout_) applyInputSettings();
        wasEditingLayout_ = editing;
    }
    u32  seenLayoutVersion_ = 0;
    bool wasEditingLayout_  = false;

    /// Сколько враждебных мобов рядом преследуют игрока или атакуют
    /// (`chasing`), и сколько из них уже бьют (`attacking`). Музыкальный
    /// директор поднимает напряжение по первому, а бой — по второму:
    /// прежде боем считалась любая погоня, и ступенчатое «враги рядом»
    /// не звучало никогда (аудит связности).
    void hostilesNearby(i32& chasing, i32& attacking) const {
        chasing = attacking = 0;
        if (!player) return;
        const glm::vec3 ppos = player->controller.state().position;
        auto& reg = const_cast<ecs::Registry&>(registry);
        auto& pool = reg.pool<ecs::AIAgent>();
        for (usize i = 0; i < pool.size(); ++i) {
            const auto& agent = pool.at((u32)i);
            if (agent.state != ecs::AIAgent::Chase &&
                agent.state != ecs::AIAgent::Attack) continue;
            const ecs::Entity e = pool.entityAt((u32)i);
            if (!reg.has<mobs::MobTag>(e)) continue;
            auto* tf = reg.get<ecs::Transform>(e);
            if (!tf) continue;
            const glm::vec3 d = tf->position - ppos;
            if (glm::dot(d, d) >= 32.f * 32.f) continue;
            ++chasing;
            if (agent.state == ecs::AIAgent::Attack) ++attacking;
        }
    }

    /// Идёт ли бой с хозяином подземелья (ROADMAP 3.2.10): босс рядом
    /// гонится или бьёт. Своя музыка — у встречи, а не у каждой драки.
    bool bossFightNearby() const {
        if (!player) return false;
        const glm::vec3 ppos = player->controller.state().position;
        auto& reg = const_cast<ecs::Registry&>(registry);
        auto& pool = reg.pool<mobs::BossFight>();
        for (usize i = 0; i < pool.size(); ++i) {
            const ecs::Entity e = pool.entityAt((u32)i);
            const auto* agent = reg.get<ecs::AIAgent>(e);
            const auto* tf = reg.get<ecs::Transform>(e);
            const auto* hp = reg.get<ecs::Health>(e);
            if (!agent || !tf || !hp || hp->current <= 0.f) continue;
            if (agent->state != ecs::AIAgent::Chase && agent->state != ecs::AIAgent::Attack) continue;
            const glm::vec3 d = tf->position - ppos;
            const f32 r = mobs::bossMusicRadius();
            if (glm::dot(d, d) < r * r) return true;
        }
        return false;
    }

    /// «Подземелье» для музыки: под землёй (ChunkManager::underground)
    /// или под крышей дерева-подземелья и замка — они стоят над землёй.
    /// Под любой другой крышей — дом, башня, навес — нет.
    bool isUnderground(const glm::vec3& pos) const {
        if (!world) return false;
        return world->underground(pos) || (world->roofed(pos) && world->insideHallBuilding(pos));
    }

    /// Переносит геометрию поверхности в камеру и интерфейс.
    ///
    /// Три разные вещи, которые легко перепутать:
    ///  * размер ОКНА (ANativeWindow) — в нём приходят касания и в нём
    ///    же интерфейс считает свои прямоугольники;
    ///  * размер БУФЕРА кадра (swapchain) — в нём живёт gl_FragCoord,
    ///    и именно его ждёт шейдер неба;
    ///  * поворот при выводе — композитор довернёт кадр, и повернуть
    ///    содержимое обязаны мы сами.
    /// Раньше в шейдер уезжал размер окна, а поворот не учитывался
    /// нигде: мир лежал на боку, а небо строилось по чужой сетке.
    void applySurfaceGeometry() {
        if (!render) return;
        const VkExtent2D fb = vk.extent();
        if (fb.width == 0 || fb.height == 0) return;

        const f32 fw = (f32)fb.width, fh = (f32)fb.height;
        // Соотношение берём прямо у буфера кадра. Лог с устройства
        // показал, что буфер приходит уже в ориентации окна
        // (2306x1080 при окне 2306x1080), то есть менять местами
        // стороны не надо: от этого получалось 0.468 вместо 2.135, и
        // мир сплющивался поперёк. Когда композитор доворачивает сам —
        // а мы его об этом и просим, — переставлять нечего тем более.
        const f32 logicalAspect = fw / fh;

        // Отдельной строкой, потому что различить эти три числа на
        // глаз невозможно, а от их соотношения зависит, растянут ли
        // интерфейс. Если окно и буфер повёрнуты по-разному, окно
        // живёт в логических координатах; если одинаково — в
        // координатах буфера, и раскладка интерфейса окажется в
        // портретной коробке, растянутой на альбомный экран.
        LOGI("Поверхность: окно %dx%d, буфер %ux%u, наш доворот %u, соотношение %.3f",
             winW_, winH_, fb.width, fb.height, vk.surfaceRotationDegrees(),
             (double)logicalAspect);

        auto& cam = render->camera();
        cam.setAspect(logicalAspect);
        cam.setViewport(fb.width, fb.height);
        cam.setSurfaceRotation(vk.surfaceRotationDegrees());
        if (ui) ui->setSurfaceRotation(vk.surfaceRotationDegrees());
    }

    void update(f32 dt, f32 timeSec) {
        if (!player || !world || !render) return;
        // Вне игры тактов нет — рисуется всё там, где стоит.
        drawAlpha_ = 1.f;

        // Презентация: свой мир, своя камера, игры нет.
        if (updatePresentation(dt)) {
            simSettled_ = false;
            return;
        }

        // Главное меню: мир — фон, игры нет (см. updateMainMenu).
        if (ui && ui->atMainMenu) {
            simSettled_ = false;
            updateMainMenu(dt);
            return;
        }

        // Вход в игру — из меню, ролика или стенда. Пока тактов не
        // было, мир мог поменяться целиком (загрузка, новый мир), и
        // прошлые положения тактов уже ничего не значат: первый кадр
        // смешивал бы их с новыми. Начинаем отсчёт заново.
        if (!simSettled_) {
            simSettled_ = true;
            simClock_.reset();
            commands_.clear();
            screenActions_.clear();
            pendingActions_.clear();
            ecs::rememberPositions(registry);
            prevPlayerPos_ = player->controller.state().position;
        }

        // Время в мире — в паузу, к статистике.
        if (ui) ui->worldPlaytimeSec = playtime.seconds();

        // Выбранный в системном диалоге файл приходит из потока Java
        // и ждёт, пока его заберут. Забираем здесь: игровой цикл —
        // единственное место, где можно трогать сейвы.
        {
            const std::string picked = services_.takePickedFile();
            if (!picked.empty())
                applyImport(picked, importInto.profile, importInto.slot);
        }

        const auto& s = cfg::settingsConst();
        if (s.autosaveEnabled) {
            autosaveTimer += dt;
            if (autosaveTimer >= s.autosaveInterval) {
                autosaveTimer = 0.f;
                saveWorld();
            }
        }

        const bool uiBlockingInput = ui && ui->paused();

        // Кольцу джойстика нельзя на пояс быстрых слотов: касание
        // ячейки забирает интерфейс, а джойстик, появившийся рядом,
        // отодвигается так, чтобы ячеек не закрывать.
        if (ui && !uiBlockingInput) {
            const ui::Rect hb = ui->hotbarArea();
            touch.setJoystickKeepOut(hb.x, hb.y, hb.w, hb.h);
        } else {
            touch.setJoystickKeepOut(0.f, 0.f, 0.f, 0.f);
        }
        syncPadButtons(ui && !ui->padButtonsWanted());

        auto* dlg = player->activeDialogue();
        bool dialogueActive = dlg && dlg->active;
        if (ui) ui->setDialogueActive(dialogueActive);

        // Диалог мог попросить открыть экран — сам он этого не умеет,
        // об интерфейсе он не знает. Раньше выбор «покажи товар»
        // просто закрывал диалог, и торговля оставалась недостижимой.
        if (dlg && ui && dlg->pendingAction != npc::DialogueAction::None) {
            const auto act = dlg->pendingAction;
            dlg->pendingAction = npc::DialogueAction::None;
            if (act == npc::DialogueAction::OpenTrade) {
                // Прилавок — с личным запасом жителя (3.2.9): он
                // меняется, поэтому собирается при каждом открытии.
                const ecs::Entity who = registry.fromId(dlg->npcEntity);
                if (const auto* tag = registry.get<npc::NpcTag>(who))
                    trade::prepareCounter(registry, who, tag->home, tag->persistKey);
                ui->openTrade(dlg->npcEntity);
            } else if (act == npc::DialogueAction::OpenCraft) {
                // Кузнец работает как переносная мастерская: свой
                // станок рядом с ним искать не надо.
                ui->openCrafting(crafting::StationType::Anvil);
            }
        }

        if (!uiBlockingInput) {
            // Обзор. Знаки здесь были плюсовые, и получалось «тяну
            // мир за собой»: палец вправо — камера влево, палец вниз —
            // взгляд вверх. Привычно наоборот: куда ведёшь палец, туда
            // и смотришь. Проверяется прямо: рост yaw уводит объекты
            // вправо по экрану (значит, камера поворачивается влево),
            // рост pitch — вниз (камера задирается вверх).
            const glm::vec2 camDelta = touch.cameraDelta();
            cameraYawPitch.x -= camDelta.x * 3.0f;
            // Угол копился без предела: за долгую игру набегали тысячи
            // радиан, у float оставалось меньше точности на мелкое
            // движение пальца, а приведение угла в hurtAngle крутило
            // цикл тем дольше, чем больше угол. Синусам всё равно.
            cameraYawPitch.x = std::remainder(cameraYawPitch.x, 6.28318531f);
            cameraYawPitch.y = glm::clamp(
                cameraYawPitch.y - camDelta.y * 3.0f, -1.5f, 1.5f);

            // Щипок двумя пальцами в середине экрана — дальность
            // камеры от третьего лица, от метра до десяти. Запоминается
            // в настройках и пишется на диск вместе с ними при уходе
            // приложения в фон.
            if (const f32 zoom = touch.pinchZoom(); zoom != 1.f) {
                player->zoomCamera(zoom);
                cfg::settings().cameraDistance = player->thirdPersonDistance;
            }
            if (!touch.pinching()) player->pinchEnded();
        }

        // ---- Такты симуляции (DECISIONS Р7) ----
        //
        // Физика, ИИ, бой и мир идут ровными тактами core::FixedStep:
        // сколько их набежало за кадр, столько и выполняется — ни
        // одного на частом экране, два-три на медленном. Всё, что
        // только показывает (камера, частицы, анимация, звук,
        // интерфейс), идёт кадром — presentFrame.
        //
        // Раньше всё шло одним шагом кадра, и поведение зависело от
        // частоты кадров: прыжок, падение, сроки ИИ и боя на 30
        // кадрах выходили не такими, как на 120.
        const u32 ticks = simClock_.advance(dt);
        const u64 firstTick = simClock_.ticks() - ticks;
        for (u32 i = 0; i < ticks; ++i)
            simTick(firstTick + i, simClock_.step(), uiBlockingInput);
        dbg::metrics().add(dbg::TicksPerFrame, (f32)ticks);
        drawAlpha_ = simClock_.alpha();

        presentFrame(dt, uiBlockingInput);
    }

    /// Один такт симуляции. tick — его номер, dt — длина такта, всегда
    /// одна и та же.
    void simTick(u64 tick, f32 dt, bool uiBlockingInput) {
        // Время такта и его систем — в окно отладки (debug/game_metrics.h).
        dbg::Scope tickScope(dbg::SimTickMs);
        // Ключи случайности этого такта (sim/keyed_random.h): зерно
        // мира и номер такта — из реестра, чей выбор — у каждой
        // системы свой.
        registry.sim() = { worldSeed, tick };
        // Где всё было до такта: между этим и тем, что станет после,
        // рисование и смешивает (ecs/interpolation.h).
        ecs::rememberPositions(registry);
        prevPlayerPos_ = player->controller.state().position;

        dbg::Collector& dm = dbg::metrics();
        f64 sysT0 = dbg::now();
        // Время системы такта: от прошлой отметки до этой.
        auto lap = [&](u32 id) {
            const f64 t = dbg::now();
            dm.addAt(id, (f32)((t - sysT0) * 1000.0), t);
            sysT0 = t;
        };

        playtime.tick(dt);
        dayCycle.tick(dt);
        // Сорванное и срезанное отрастает по часам мира (ROADMAP
        // 3.4.14): хранилище отпускает правки с вышедшим сроком, и
        // построенные чанки получают растение назад. Заодно у
        // хранилища — часы для сроков новых правок этого такта.
        // Мост мира для сбора жителей — к хранилищу до отрастания: он
        // говорит, какие правки у колодцев держать после срока (3.4.14,
        // шаг 8), и после загрузки первый regrow иначе стёр бы их.
        if (npcSpawner) npcSpawner->attachWorld(*world, &worldDelta);
        worldDelta.regrow(dayCycle.worldSeconds(), regrown_);
        for (const save::FloraRegrowth& r : regrown_)
            world->restoreFlora(r.wx, r.y, r.wz, (world::FloraKind)r.kind, r.variant);
        weather.update(world->generator(),
                       player->controller.state().position,
                       dayCycle.worldSeconds(),
                       dayCycle.sunElevation(), dt);

        // Ассортимент торговцев сам собой больше не пополняется: прилавок
        // — вид на склад поселения, а склад пополняют работа жителей и
        // торговля (trade.h, settlement::advance).
        if (dayCycle.dayJustChanged())
            LOGI("Новый игровой день: %u", dayCycle.day());

        // Phase 15: spatial hash стареет по тактам (лениво).
        spatialHash.tick();
        lap(dbg::SimWorldMs);

        // ---- Ввод → команда → участник (DECISIONS Р3) ----
        //
        // Такт не читает кнопок: ввод этого устройства становится
        // командой хозяина мира, и исполняется команда, а не нажатие.
        // Пока открыт экран поверх игры, команды нет — игрок стоит,
        // как стоял и раньше.
        if (!uiBlockingInput)
            commands_.push(tick, sim::HOST_PARTICIPANT, sampleLocalCommand());
        commands_.drain(tick, [&](sim::ParticipantId who, const player::PlayerCommand& c) {
            if (who == sim::HOST_PARTICIPANT) act(c, dt);
        });

        // Действия из экранов — той же очередью команд, в том числе
        // пока экран открыт: он для того и открыт.
        for (const player::ScreenAction& a : pendingActions_)
            screenActions_.push(tick, sim::HOST_PARTICIPANT, a);
        pendingActions_.clear();
        screenActions_.drain(tick, [&](sim::ParticipantId who, const player::ScreenAction& a) {
            if (who != sim::HOST_PARTICIPANT || !player) return;
            const player::ScreenOutcome o =
                player::perform({ registry, *world }, *player, a);
            if (ui) ui->showOutcome(*player, o);
        });
        lap(dbg::SimPlayerMs);

        // ---- Мир вокруг участников (DECISIONS Р3) ----
        //
        // Системы мира не знают, кто из участников сидит за этим
        // устройством: твари, жители, ловушки, станки и алтари живут
        // вокруг каждого из списка, подбирает ближайший. Сообщения на
        // экран — только своему игроку.
        refreshParticipants();
        const ecs::Entity self = player->entity();

        sysT0 = dbg::now();   // список участников — копейки, ни к чему не относим
        // «Шире живой мир» (тяжёлая нагрузка) — настройка этого
        // устройства: до кооператива хост и игрок — одно.
        const bool wide = cfg::settingsConst().wideWorld();
        if (spawner) {
            spawner->setWide(wide);
            spawner->update(*world, registry, participants_, dayCycle, worldSeed, dt);
            mobs::updateMobs(*world, registry, participants_, dt);
            // Хозяин подземелья пал (ROADMAP 3.2.10, след в мире): весть
            // — в деревни ячейки зала и восьми соседних; жители о ней
            // помнят и говорят.
            for (const mobs::SlainBoss& sb : spawner->takeSlainHalls()) {
                if (!npcSpawner) continue;
                const i32 sx = (i32)std::floor((f32)sb.hall.x / (f32)world::SUPER_CHUNK_BLOCKS);
                const i32 sz = (i32)std::floor((f32)sb.hall.y / (f32)world::SUPER_CHUNK_BLOCKS);
                for (i32 dz = -1; dz <= 1; ++dz)
                    for (i32 dx = -1; dx <= 1; ++dx)
                        npcSpawner->settlements().bossSlain(settlement::settlementId(sx + dx, sz + dz),
                                                            sb.by, sb.siteKey);
            }
        }
        lap(dbg::SimMobsMs);
        if (npcSpawner) {
            // Поселения рядом с участниками живут по часам мира: за
            // прошедшие сутки едят, работают и голодают (settlement::advance).
            npcSpawner->settlements().setTime(dayCycle.worldSeconds());
            npcSpawner->setWide(wide);
            npcSpawner->update(*world, registry, participants_, worldSeed, dt);
            npc::updateNpcs(*world, registry, participants_, dayCycle, dt);
        }
        lap(dbg::SimNpcsMs);
        // Ловушки: сперва заводим и перезаряжаем, потом смотрим,
        // не наступил ли кто. В обратном порядке только что
        // заведённая ловушка срабатывала бы в тот же кадр, ещё до
        // того, как игрок её увидит.
        if (trapSpawner) {
            trapSpawner->update(*world, registry, participants_, worldSeed, dt);
            for (const sim::ParticipantView& p : participants_) {
                const f32 hurt = hazards::tickTraps(registry, p.entity, p.position, dt);
                if (hurt > 0.f && ui && p.entity == self)
                    ui->notify(cfg::T(cfg::StrKey::Notif_Trap),
                               ui::theme::NoticeKind::Danger);
            }

            // Тайник: докопавшемуся высыпается всё разом. Весть — тому,
            // кто дошёл.
            treasureFinds_.clear();
            if (treasures.update(*world, registry, participants_, worldSeed, &treasureFinds_) > 0 && ui)
                for (const hazards::TreasureFind& f : treasureFinds_)
                    if (f.by == self) {
                        ui->notify(cfg::T(cfg::StrKey::Notif_Treasure),
                                   ui::theme::NoticeKind::Good);
                        break;
                    }
        }

        lap(dbg::SimHazardsMs);

        // Лежащее падает, истлевает и подбирается и тогда, когда у
        // своего игрока открыт экран: мир не стоит ради одного
        // участника. Подобранное показывается тому, кто подобрал.
        pickedUp_.clear();
        items::updatePickups(*world, registry, participants_, dt, &pickedUp_);
        if (ui)
            for (const auto& pk : pickedUp_)
                if (pk.by == self) ui->notePickup(pk.itemId, pk.count);
        items::updateGustSeals(registry, dt);
        lap(dbg::SimItemsMs);

        combat::updateProjectiles(*world, registry, dt);
        combat::updateHitFx(registry, dt);
        combat::tickStatuses(registry, dt);
        // Лава жжёт тех, кто в ней, — до огня: обожжённый в этот такт
        // уже горит, и пламя на нём видно сразу.
        hazards::burnInLava(*world, registry, dt);
        // Паутина — сторожевая нить: задевший её участник рвёт её, а
        // сорванная рукой — тот же шум; твари рядом идут на звук.
        webTears_.clear();
        hazards::tearWebs(*world, participants_, webTears_);
        for (const hazards::WebTear& t : webTears_) {
            audio::events().blockBreak(world::PROP_COBWEB, t.at);
            world::blockBreakBurst(glm::ivec3(glm::floor(t.at)), world::PROP_COBWEB);
        }
        if (player && player->webTorn) {
            webTears_.push_back({ player->webTornAt, player->entity() });
            player->webTorn = false;
        }
        for (const hazards::WebTear& t : webTears_)
            mobs::raiseAlarm(registry, t.by, t.at, hazards::webRules().alarm);
        // Огонь — после статусов: погасший в этот кадр не должен
        // пылать ещё кадр. Дождь гасит открытое пламя, снег — нет.
        world::fires().update(*world, registry,
                              weather.precip() * (1.f - weather.snowMix()), dt);
        lap(dbg::SimCombatMs);
        progression::tickProgression(registry, dt);

        // Своё у каждого участника: отметки «откуда ударили» и цели
        // «принеси N таких-то». Срока у заданий нет (решение автора
        // 18 октября 2026).
        for (const sim::ParticipantView& p : participants_) {
            // Отметки гаснут сами: у них своё время жизни, не
            // привязанное ни к бою, ни к здоровью.
            if (auto* hm = registry.get<combat::HurtMarks>(p.entity))
                combat::tickHurtMarks(*hm, dt);
            // Цели «принеси N таких-то» считаются по сумке, а не по
            // событиям подбора: потратил принесённое — цель снова не
            // выполнена.
            quests::syncCarriedProgress(registry, (u32)p.entity);
            // Дела к жителям: получатель жив, стая «защити» и её время.
            quests::tickErrands(registry, *world, p, participants_, dt);
        }

        locCheckTimer_ += dt;
        if (locCheckTimer_ >= 0.5f) {
            locCheckTimer_ = 0.f;
            for (const sim::ParticipantView& p : participants_) {
                const glm::ivec3 ip{ (i32)p.position.x, (i32)p.position.y,
                                     (i32)p.position.z };
                quests::notifyLocationReached(registry, (u32)p.entity, ip);
                // Карта участника: земля вокруг, места рядом и места
                // заданий (ROADMAP 3.3.9) — на той же доле такта.
                map::explore(registry, p.entity, *world, p.position);
            }

            // Первая цель. Выдаётся здесь, а не при рождении: цель
            // ищется В МИРЕ, а мир вокруг игрока к первому кадру ещё
            // не готов. Проверяется на той же полусекундной доле,
            // что и «дошёл ли» — чаще незачем, а сама выдача
            // случается ровно однажды: журнал перестаёт быть пустым.
            if (!firstStepsDone_) {
                const glm::vec3 p = player->controller.state().position;
                const glm::ivec3 ip{ (i32)p.x, (i32)p.y, (i32)p.z };
                firstStepsDone_ =
                    quests::offerFirstSteps(registry, *world,
                                            player->entity(), ip).valid();
            }
        }

        lap(dbg::SimProgressMs);

        // Нажатие достаётся одному такту: на медленном кадре их
        // несколько, и прыжок не должен выполниться дважды. Кадр без
        // тактов нажатий не теряет — они ждут следующего.
        evJump_ = evBreak_ = evPlace_ = evAttack_ = evFinish_ =
            evInteract_ = evUseItem_ = evDash_ = evBlock_ = false;
    }

    /// Беда деревень рядом с залом босса (ROADMAP 3.2.10, профиль
    /// встречи): недавно убили жителя или пропал караван — хозяин зала
    /// злее. Поселения ведёт игра — спавнер спрашивает её. Смотрим
    /// ячейку зала и восемь соседних: деревня, из которой ходят в это
    /// подземелье, рядом, но не в той же ячейке.
    ///
    /// Поселения — `at`, а не `find`: после загрузки босс встаёт раньше,
    /// чем построятся деревни вокруг, и по одним построенным злость
    /// выходила бы 0 — «те же события — тот же бой» не держалось бы
    /// (проверяющий #186). `at` строит регион с сохранённым поверх и
    /// догоняет время — то же состояние, что увидел бы пришедший в
    /// деревню.
    void wireBossWrath() {
        spawner->setBossWrath([this](glm::ivec2 hall) -> u8 {
            auto* all = registry.service<settlement::Settlements>();
            if (!all || !world) return 0;
            const i32 sx = (i32)std::floor((f32)hall.x / (f32)world::SUPER_CHUNK_BLOCKS);
            const i32 sz = (i32)std::floor((f32)hall.y / (f32)world::SUPER_CHUNK_BLOCKS);
            u8 worst = 0;
            for (i32 dz = -1; dz <= 1; ++dz)
                for (i32 dx = -1; dx <= 1; ++dx) {
                    const settlement::Settlement* st = all->at(world->generator(), sx + dx, sz + dz, worldSeed);
                    if (!st) continue;
                    const settlement::Situation sit = settlement::situationOf(*st, &world->generator());
                    if (sit.threat == settlement::Threat::Violence || sit.threat == settlement::Threat::Roads)
                        worst = std::max(worst, sit.threatLevel);
                }
            return worst;
        });
    }

    /// Список участников — по их нынешним положениям.
    void refreshParticipants() {
        participants_.clear();
        participantCenters_.clear();
        if (!player) return;
        participants_.push_back({ player->entity(), player->controller.state().position,
                                  player->lookDir() });
        for (const sim::ParticipantView& p : participants_)
            participantCenters_.push_back(p.position);
    }

    /// Команда хозяина мира на этот такт — из ввода этого устройства:
    /// экранных кнопок, клавиатуры и геймпада (они все приходят через
    /// input::TouchInput) и направления взгляда.
    player::PlayerCommand sampleLocalCommand() const {
        player::PlayerCommand c;
        c.move  = touch.moveAxis();
        c.yaw   = cameraYawPitch.x;
        c.pitch = cameraYawPitch.y;
        // Прицел поднимается по стреле, на которой камера стоит
        // (PlayerCommand::cameraBoom).
        c.cameraBoom = render ? render->camera().thirdPersonBoom() : -1.f;
        if (touch.isButtonHeld(btnJump_))   c.held |= player::HOLD_JUMP;
        if (touch.isButtonHeld(btnAttack_)) c.held |= player::HOLD_ATTACK;
        if (touch.isButtonHeld(btnBlock_))  c.held |= player::HOLD_BLOCK;
        if (touch.isButtonHeld(btnBreak_))  c.held |= player::HOLD_BREAK;
        // Бег — двойное нажатие по джойстику, а не кнопка.
        if (touch.sprintActive())           c.held |= player::HOLD_SPRINT;
        if (evJump_)     c.pressed |= player::PRESS_JUMP;
        if (evAttack_)   c.pressed |= player::PRESS_ATTACK;
        if (evFinish_)   c.pressed |= player::PRESS_FINISHER;
        if (evInteract_) c.pressed |= player::PRESS_INTERACT;
        if (evDash_)     c.pressed |= player::PRESS_DASH;
        if (evBlock_)    c.pressed |= player::PRESS_BLOCK;
        if (evBreak_)    c.pressed |= player::PRESS_BREAK;
        if (evPlace_)    c.pressed |= player::PRESS_PLACE;
        if (evUseItem_)  c.pressed |= player::PRESS_USE_ITEM;
        return c;
    }

    /// Исполнить команду игрока на такте: движение и бой, установка,
    /// предмет из пояса, добыча, подбор.
    void act(const player::PlayerCommand& c, f32 dt) {
        // Phase 15: обновляем spatial hash перед боем
        spatialHash.ensureFresh(registry);

        // Пока чанк под игроком не сгенерирован, мир о нём ничего
        // не знает: всё вокруг считается камнем, и столкновения
        // вытолкнут игрока вверх. Ждём — это доли секунды на старте.
        const glm::vec3 prePos = player->controller.state().position;
        const bool groundKnown = world->isReadyAt((i32)std::floor(prePos.x),
                                                  (i32)std::floor(prePos.z));
        if (!groundKnown) {
            if (!waitingForGround) {
                waitingForGround = true;
                LOGI("Жду генерацию чанка под игроком (%.1f %.1f)",
                     (double)prePos.x, (double)prePos.z);
            }
        } else {
            if (waitingForGround) {
                waitingForGround = false;
                LOGI("Чанк под игроком готов, физика включена");
            }

            player->updateWithHash(*world, &spatialHash, player::toInput(c), dt,
                                   c.yaw, c.pitch);

            // Смерть, возвращение и запомненный колодец — игрок
            // должен узнать о каждом.
            if (ui) {
                if (player->justDied) {
                    // Цена поражения называется вслух и сразу:
                    // молча отнятое золото читается как поломка,
                    // а не как правило игры.
                    const auto gold = (unsigned long long)player->lostGold;
                    const auto xp   = (unsigned long long)player->lostXp;
                    if (gold > 0 && xp > 0) {
                        ui->notify(cfg::trf("Lost %llu gold and %llu XP — the gold "
                                            "waits where you fell", gold, xp),
                                   ui::theme::NoticeKind::Danger);
                    } else if (gold > 0) {
                        ui->notify(cfg::trf("Lost %llu gold — it waits "
                                            "where you fell", gold),
                                   ui::theme::NoticeKind::Danger);
                    } else if (xp > 0) {
                        ui->notify(cfg::trf("You died and lost %llu XP", xp),
                                   ui::theme::NoticeKind::Danger);
                    } else {
                        ui->notify(cfg::T(cfg::StrKey::Notif_Died),
                                   ui::theme::NoticeKind::Danger);
                    }
                    // Прошлый узелок пропал — об этом тоже вслух:
                    // иначе игрок пойдёт за ним и не найдёт.
                    if (player->burnedGold > 0)
                        ui->notify(cfg::trf("The %llu gold left at your last "
                                            "death is gone",
                                            (unsigned long long)player->burnedGold),
                                   ui::theme::NoticeKind::Danger);
                    player->lostGold = player->lostXp = player->burnedGold = 0;
                }
                if (player->justRespawned)
                    ui->notify(cfg::T(cfg::StrKey::Notif_Respawned),
                               ui::theme::NoticeKind::Info);
                if (player->newRespawnPoint)
                    ui->notify(cfg::T(cfg::StrKey::Notif_WellBound),
                               ui::theme::NoticeKind::Good);
                // Новый уровень и смена репутации — строкой журнала, как
                // всё прочее (3.3.5): прежде — плашками по центру.
                if (player->justLeveledUp)
                    ui->notify(std::string(cfg::T(cfg::StrKey::Notif_LevelUp)) + ": " +
                                   std::to_string(player->lastLevelGained),
                               ui::theme::NoticeKind::Good);
                if (player->reputationChanged)
                    ui->notify(std::string(factions::factionName(player->lastRepFaction)) + ": " +
                                   factions::tierName(player->lastRepTier),
                               player->reputationRose ? ui::theme::NoticeKind::Good
                                                      : ui::theme::NoticeKind::Danger);
                // Логово: без слова об этом «вокруг одни волки»
                // читается как поломка спавна.
                // Удар о землю: без слова игрок не поймёт, за
                // что у него убавилось здоровья.
                if (player->lastFallDamage > 0.f)
                    ui->notify(cfg::T(cfg::StrKey::Notif_Fall),
                               ui::theme::NoticeKind::Danger);
                // Деревня: чем она живёт, видно по домам, но
                // сказать об этом словами дешевле и вернее.
                if (player->justDrowned)
                    ui->notify(cfg::T(cfg::StrKey::Notif_Drowning),
                               ui::theme::NoticeKind::Danger);
                // Про парирование рассказываем ровно один раз и
                // ровно тогда, когда игрок уже что-то принял на
                // защиту: до первого блока объяснять нечего, а
                // после него у него в руках половина механики и
                // не хватает второй.
                if (player->pendingParryHint) {
                    player->pendingParryHint = false;
                    ui->notify(cfg::T(cfg::StrKey::Hint_Parry),
                               ui::theme::NoticeKind::Info);
                }
                // Знак начала пути — словом, один раз: межа молчит, и
                // правило «смерть вернёт сюда, пока нет колодца» иначе
                // узнают только смертью (ROADMAP 3.2.4, шаг 3).
                if (player->pendingStartHint != world::StartHint::None) {
                    const bool well = player->pendingStartHint == world::StartHint::TouchWell;
                    player->pendingStartHint = world::StartHint::None;
                    ui->notify(well ? cfg::tr("Touch the well: death will bring you back to it.")
                                    : cfg::tr("Until you find a well, death brings you back here."),
                               ui::theme::NoticeKind::Info);
                }
                // Полученная способность — словом, один раз: кнопка
                // появилась сама, и что она делает, иначе не понять
                // («Первые пять минут»).
                if (auto* ab = registry.get<progression::Abilities>(player->entity())) {
                    if (ab->takeAwakening())
                        ui->notify(cfg::tr("Something answered your strike: Resonance woke."),
                                   ui::theme::NoticeKind::Good);
                    // Первый настоящий финишер — голосом мира, а не «способность
                    // открыта» (3.4.1, фаза 5; ответ автора 24 октября 2026).
                    if (ab->takeFirstRelease())
                        ui->notify(cfg::tr("The steel answered."), ui::theme::NoticeKind::Good);
                    const u8 fresh = ab->takeFresh();
                    struct Said { progression::Ability a; const char* text; };
                    static constexpr Said SAID[] = {
                        { progression::ABILITY_GUARD,
                          "Guard learned: raise it to take a blow." },
                        { progression::ABILITY_PARRY,
                          "Parry learned: raise the guard just as the blow lands." },
                        { progression::ABILITY_FINISHER,
                          "Finisher: when the steel rings at its full, let it go." },
                        { progression::ABILITY_DASH,
                          "Dash learned: burst aside out of harm's way." },
                    };
                    for (const Said& s : SAID)
                        if (fresh & s.a)
                            ui->notify(cfg::tr(s.text), ui::theme::NoticeKind::Good);
                }
                // Нападение на деревню отбито — страж зовёт к себе: у
                // него первое оружие для того, кто дрался голыми руками.
                if (spawner && spawner->takeRaidEnded()) {
                    const auto* ab = registry.get<progression::Abilities>(player->entity());
                    if (ab && !ab->has(progression::ABILITY_GUARD))
                        ui->notify(cfg::tr("The guard waves you over."),
                                   ui::theme::NoticeKind::Info);
                }
                // Выученное заклинание: чем его колдовать, иначе
                // не догадаться — руна молча появилась в поясе.
                if (player->grantedRune != 0) {
                    const auto& rdef = items::items().get(player->grantedRune);
                    ui->notify(cfg::trf("New spell: %s. Equip its rune and attack to cast.",
                                        cfg::tr(combat::weapons().get(
                                            rdef.payload.weaponId).name)),
                               ui::theme::NoticeKind::Good);
                    player->grantedRune = 0;
                }
                if (player->enteredVillage) {
                    cfg::StrKey k = cfg::StrKey::Notif_VillageFarmstead;
                    switch (player->villageStyle) {
                        case world::VillageStyle::Stonemason:
                            k = cfg::StrKey::Notif_VillageStonemason; break;
                        case world::VillageStyle::Garrison:
                            k = cfg::StrKey::Notif_VillageGarrison;   break;
                        case world::VillageStyle::Woodland:
                            k = cfg::StrKey::Notif_VillageWoodland;   break;
                        default: break;
                    }
                    ui->notify(cfg::T(k), ui::theme::NoticeKind::Info);
                }
                if (player->enteredLair) {
                    cfg::StrKey k = cfg::StrKey::Notif_LairWolves;
                    switch (player->lairKind) {
                        case world::LairKind::Skeletons:
                            k = cfg::StrKey::Notif_LairSkeletons; break;
                        case world::LairKind::Goblins:
                            k = cfg::StrKey::Notif_LairGoblins;   break;
                        case world::LairKind::Slimes:
                            k = cfg::StrKey::Notif_LairSlimes;    break;
                        default: break;
                    }
                    ui->notify(cfg::T(k), ui::theme::NoticeKind::Danger);
                }
            }

            // Спасение из-под мира. Провалиться теперь неоткуда — ниже
            // нулевой отметки мир отвечает камнем, — но сохранения,
            // сделанные до этой починки, хранят игрока далеко внизу, да
            // и любая будущая щель в столкновениях не должна означать
            // падение без возврата.
            glm::vec3 p = player->controller.state().position;
            // NaN проходил мимо обеих проверок высоты (сравнения с NaN
            // ложны), а (i32)floor(NaN) — неопределённое поведение: игрок
            // навсегда «исчезал», и то же NaN уходило в сохранение.
            const bool finite = std::isfinite(p.x) && std::isfinite(p.y) &&
                                std::isfinite(p.z);
            if (!finite) {
                p = haveFinitePlayerPos_ ? lastFinitePlayerPos_
                                         : glm::vec3(0.f, -1.f, 0.f);
                p.y = -1.f;                // пусть спасёт ветка ниже
            }
            if (!finite || p.y < 0.f || p.y > (f32)world::CHUNK_SIZE_Y + 16.f) {
                const i32 surf = world->generator().surfaceHeight(
                    (i32)std::floor(p.x), (i32)std::floor(p.z));
                const glm::vec3 rescued{ p.x, (f32)surf + 1.5f, p.z };
                LOGW("Игрок вне мира (y=%.1f) — возвращён на поверхность y=%.1f",
                     (double)p.y, (double)rescued.y);
                player->controller.setPosition(rescued);
            } else {
                lastFinitePlayerPos_ = p;
                haveFinitePlayerPos_ = true;
            }
        }

        if (c.presses(player::PRESS_USE_ITEM)) {
            if (auto* inv = player->inventory()) {
                u32 slot = items::INV_HOTBAR_OFFSET + inv->activeHotbar;
                player->useItem(*world, slot);
            }
        }

        if (c.presses(player::PRESS_PLACE)) {
            u16 blockId = player->selectedBlock();
            if (blockId != 0) {
                glm::vec3 before = player->controller.state().position;
                if (player->tryPlaceBlock(*world, blockId)) {
                    glm::vec3 d = player->aimDir();
                    glm::vec3 target = player->controller.state().position +
                                       glm::vec3(0.f, 1.3f, 0.f) + d * 2.f;
                    audio::events().blockPlace(blockId, target);
                }
                (void)before;
            }
        }

        // ---- Добыча ----
        //
        // Кнопку держат, а не жмут: блок бьют, пока она зажата, и
        // сколько бить — решают блок и инструмент (Player::mine).
        // Нажатие этого такта тоже в счёт: касание и первый опрос
        // удержания приходятся на разные такты.
        {
            const bool pressed = c.presses(player::PRESS_BREAK);
            const bool held = c.holds(player::HOLD_BREAK) || pressed;
            const player::MineEvents me = player->mine(*world, pressed, held, dt);
            const glm::vec3 at = glm::vec3(me.block) + glm::vec3(0.5f);
            if (me.broke) {
                audio::events().blockBreak(me.blockType, at);
                // Щепки цвета самого блока.
                world::blockBreakBurst(me.block, me.blockType);
            } else if (me.hit) {
                audio::events().hitBlock(me.blockType, at);
                world::blockChipBurst(me.block, me.blockType, me.face);
            } else if (me.refused) {
                // Удар пришёлся, но взять нечем. Раньше это была
                // полная тишина — неотличимая от «палец не попал»;
                // теперь ещё и слово: чем же его брать.
                audio::events().hitBlock(me.blockType, at);
                if (ui) {
                    if (me.needTool != items::ITEM_NONE)
                        ui->notify(cfg::trf("Needs %s or better",
                                            items::items().name(me.needTool)),
                                   ui::theme::NoticeKind::Info);
                    else
                        ui->notify(cfg::tr("This can't be mined"),
                                   ui::theme::NoticeKind::Info);
                }
            }
            // Ткнул и отпустил — блок не поддался. Добывают
            // удержанием, и сказать об этом надо один раз.
            // Первая ветка — и слово, откуда берут остальное дерево.
            if (me.branch && ui && !branchHintShown_) {
                branchHintShown_ = true;
                ui->notify(cfg::tr("Branches break off by hand; fell the trunk with an axe"),
                           ui::theme::NoticeKind::Info);
            } else if (me.branch && me.fromBush && ui && !bushHintShown_) {
                // Вторая ветка с куста — и слово, чем его срезают целиком
                // (ROADMAP 3.4.14).
                bushHintShown_ = true;
                ui->notify(cfg::tr("A bush is cut down with an axe or a dagger"),
                           ui::theme::NoticeKind::Info);
            }
            if (me.shortTap && ui && !mineHoldHintShown_) {
                mineHoldHintShown_ = true;
                ui->notify(cfg::tr("Hold the button to mine"),
                           ui::theme::NoticeKind::Info);
            }
            // Сорвано рукой (Player::tryInteract): шорох листвы с
            // надломом стебля (ROADMAP 3.3.8) и горсть листочков там,
            // где росло (ROADMAP 3.4.14).
            if (const player::Player::Gathered g = player->takeGathered(); g.any) {
                audio::events().gather(g.at);
                world::blockBreakBurst(glm::ivec3(glm::floor(g.at)), world::LEAVES);
            }
        }

        // Износ: сломалось или вот-вот сломается. Предупреждение —
        // заранее, пока есть время дойти до наковальни.
        if (ui && player->brokenItem != items::ITEM_NONE) {
            ui->notify(cfg::trf("%s broke — repair it", items::items().name(player->brokenItem)),
                       ui::theme::NoticeKind::Danger);
            audio::events().uiError();
        }
        if (ui && player->wornItem != items::ITEM_NONE)
            ui->notify(cfg::trf("%s is almost broken", items::items().name(player->wornItem)),
                       ui::theme::NoticeKind::Danger);
        player->brokenItem = player->wornItem = items::ITEM_NONE;

    }

    /// Представление игрового кадра: всё, что только показывает.
    /// Идёт с шагом кадра, после тактов.
    void presentFrame(f32 dt, bool uiBlockingInput) {
        {
            // Осадки идут вокруг ГЛАЗ, а не вокруг ног: от третьего
            // лица камера стоит на пару блоков выше и позади, и
            // столб дождя вокруг ступней в кадр попадал бы краем.
            const glm::vec3 eye = render
                ? render->camera().position()
                : player->controller.state().position;
            // Частицы и погода из настроек: сколько капель летает вокруг
            // глаза. Сама погода — сила дождя, тучи, снег — не меняется.
            precip.setDensity(render::particleBudget(
                effectiveGraphics().particles).precipDensity);
            precip.update(*world, eye, weather.precip(), weather.snowMix(),
                          weather.wind(), dt);

            // Дым из труб деревень вокруг (3.3.4, шаг 7.4) — в тот же
            // пул, до его хода.
            world::chimneySmoke(*world, eye, dt);
            // Осколки живут в том же кадре и вокруг тех же глаз.
            world::particles().update(*world, eye, dt);

            // Дождь слышно. Снег — нет: он и в жизни беззвучен, и
            // шипение под снегопадом читалось бы как дождь.
            audio::events().setRain(weather.precip() *
                                    (1.f - weather.snowMix()));
        }

        // Ориентация сущностей, фаза шага и походка — из скорости
        // (entity::advanceBodies; тот же проход — у мира ролика).
        entity::advanceBodies(registry, dt);

        // Взаимодействие с тем, что под прицелом, такт отметил — экран
        // открывает представление: станок — ремесло у него, алтарь —
        // зачарование (Player::takeUse).
        if (ui) {
            const player::Player::PendingUse use = player->takeUse();
            if (use.kind == player::Player::UseKind::Craft)
                ui->openCrafting((crafting::StationType)use.station);
            else if (use.kind == player::Player::UseKind::Altar)
                ui->openEnchant();
        }

        if (!uiBlockingInput) {
            // Phase 14: звук шагов
            if (player->controller.state().onGround) {
                f32 hs = glm::length(glm::vec2(
                    player->controller.state().velocity.x,
                    player->controller.state().velocity.z));
                if (hs > 0.6f) {
                    footstepTimer -= dt;
                    if (footstepTimer <= 0.f) {
                        footstepTimer = std::max(0.20f, 0.55f - hs * 0.05f);

                        glm::vec3 p = player->controller.state().position;
                        i32 bx = (i32)std::floor(p.x);
                        i32 by = (i32)std::floor(p.y - 0.1f);
                        i32 bz = (i32)std::floor(p.z);
                        u16 block = world->getVoxel(bx, by, bz);
                        audio::events().footstep(block, p);
                    }
                } else {
                    footstepTimer = 0.f;
                }
            } else {
                footstepTimer = 0.f;
            }

            if (ui) {
                // Кого игрок сейчас бьёт — в интерфейс обычной
                // структурой, как и всё остальное: сам он реестр не
                // спрашивает.
                if (auto* f = registry.get<combat::FocusTarget>(player->entity()))
                    combat::focusView(registry, *f, ui->target);
                else
                    ui->target = combat::FocusView{};

                // Станок, алтарь и житель — только под прицелом и в
                // досягаемости (Player::lookTarget): поиска по радиусу
                // вокруг игрока нет (решение автора 13 октября 2026).
                const player::Player::LookTarget& look = player->lookTarget();
                using With = player::Player::InteractWith;
                const With with = player::Player::interactWith(look);
                const bool beingNear = with == With::Being;
                const bool blockNear = with == With::Block;
                ui->nearbyStation = blockNear ? crafting::stationOfBlock(look.block.blockType)
                                              : crafting::StationType::None;
                ui->nearbyAltar = blockNear && look.block.blockType == world::ENCHANT_ALTAR;
                ui->lookTalk.clear();
                ui->lookGather.clear();
                if (with == With::Plant) {
                    const u16 item = items::plantPickItem(look.plant.kind, look.plant.variant);
                    if (item != items::ITEM_NONE) ui->lookGather = items::items().name(item);
                }
                if (beingNear) {
                    const auto* tag = registry.get<npc::NpcTag>(look.entity);
                    const auto* nai = registry.get<npc::NpcAI>(look.entity);
                    if (tag && nai && nai->state != npc::NpcAI::Dead &&
                        npc::npcRegistry().get(tag->id).name)
                        ui->lookTalk = npc::npcRegistry().name(tag->id);
                }
                // Указатель у дороги под прицелом — куда он и далеко ли
                // (3.3.4, шаг 7.1): читают его издали, а не вплотную. Луч
                // свой: блок под прицелом (look) — в досягаемости руки,
                // TARGET_REACH, а указатель читается и с 8 блоков.
                ui->lookSign.clear();
                constexpr f32 SIGN_READ_REACH = 8.f;
                const physics::RayHit far = with == With::None || with == With::Block
                    ? player->targetBlock(*world, SIGN_READ_REACH) : physics::RayHit{};
                if (far.hit && (far.blockType == world::WOOD || far.blockType == world::PLANK)) {
                    world::RoadSign sign;
                    if (world::roadSignAt(far.block.x, far.block.z, world->seed(),
                                          &world->generator(), sign)) {
                        const glm::vec3 feet = player->controller.state().position;
                        const f32 dx = (f32)sign.toWell.x + 0.5f - feet.x;
                        const f32 dz = (f32)sign.toWell.z + 0.5f - feet.z;
                        ui->lookSign = cfg::trf("%s — %s", cfg::tr("To the village"),
                                                cfg::tr(map::distanceWord(std::sqrt(dx * dx + dz * dz))));
                    }
                }
            }
        }

        // Подгрузка и выгрузка мира — вокруг всех участников и при
        // открытом экране тоже: мир не стоит ради одного участника.
        // Это не симуляция — подгрузка только заказывает чанки, и
        // чем чаще, тем раньше они придут.
        refreshParticipants();
        // Поток мира — заказ и выгрузка чанков — в окно отладки.
        const f64 streamT0 = dbg::now();
        world->update(participantCenters_);

        unloadTimer += dt;
        // Подгрузка упёрлась в потолок памяти — выгрузка раньше
        // обычных двух секунд: недостающие чанки ждут места.
        if (unloadTimer >= 2.0f || (world->cappedLastUpdate() && unloadTimer >= 0.25f)) {
            unloadTimer = 0.f;
            auto toUnload = world->collectUnloadCandidates(participantCenters_);

            // Сверх круга — ещё и потолок памяти. Круг считает
            // чанки, потолок считает мегабайты, и второе система
            // спрашивает строже: при дальности 12 круг держит под
            // 450 чанков, это 115 МБ одних вокселей, а на планшете
            // дальность больше и предела не было вовсе.
            //
            // Тем же путём, что и обычная выгрузка: меши этих
            // чанков лежат в видеопамяти, и забыть их обязан ещё
            // и рендер.
            auto overBudget = world->collectOverBudget(participantCenters_);
            if (!overBudget.empty()) {
                // Выгрузку решает число чанков под потолок (по
                // CHUNK_BYTES на чанк, с запасом), а не занятое: оно
                // по настоящим вокселям меньше заложенного.
                LOGI("память мира: чанков %zu при вместимости %zu (потолок %zu МБ, "
                     "занято %zu МБ) — выгружаем %zu дальних",
                     world->loadedChunks(), world->chunkCapacity(),
                     world->memoryBudget()  >> 20,
                     world->residentBytes() >> 20,
                     overBudget.size());
                toUnload.insert(toUnload.end(),
                                overBudget.begin(), overBudget.end());
                std::sort(toUnload.begin(), toUnload.end(),
                          [](const world::ChunkCoord& a,
                             const world::ChunkCoord& b) {
                              return a.x != b.x ? a.x < b.x : a.z < b.z;
                          });
                toUnload.erase(std::unique(toUnload.begin(), toUnload.end()),
                               toUnload.end());
            }

            if (!toUnload.empty()) {
                for (const auto& c : toUnload) render->forgetChunk(c);
                world->removeChunks(toUnload);
            }
        }
        dbg::metrics().add(dbg::StreamMs, (f32)((dbg::now() - streamT0) * 1000.0));

        // Камера
        auto& cam = render->camera();
        // Камера идёт за игроком между тактами, как и его модель
        // (ecs/interpolation.h): иначе на частом экране картинка
        // стояла бы кадр-другой и прыгала.
        cam.setTargetPosition(ecs::smoothPosition(
            prevPlayerPos_, player->controller.state().position, drawAlpha_));
        cam.setFirstPerson(player->cameraMode == player::CameraMode::FirstPerson);
        cam.setFirstPersonEye(player->firstPersonEye);
        cam.setThirdPersonDistance(player->thirdPersonDistance);
        cam.setThirdPersonHeight(player->thirdPersonHeight);
        // Прицел от третьего лица — выше середины: угол — от угла обзора
        // этой камеры (CROSSHAIR_RAISE).
        player->thirdPersonAimRaise = player::crosshairRaiseAngle(cam.fov());
        cam.setHeadBob(player->bobPhase, player->bobAmount);
        // Отдача камеры: игрок за кадр уже узнал и о своём попадании,
        // и о своей боли — камере остаётся забрать накопленное.
        cam.addShake(player->takeCameraShake());
        cam.tickShake(dt);
        cam.setYawPitch(cameraYawPitch.x, cameraYawPitch.y);
        cam.setSunDir(dayCycle.sunDirection());
        cam.setSky(dayCycle.skyColor(), dayCycle.skyLight(), dayCycle.timeOfDay());
        cam.setWeather(weather.cloud(), weather.precip(), weather.rainbow(),
                       weather.snowMix(), weather.wind());
        // Зерно мира — каждый кадр, а не в makeWorld.
        //
        // Мир меняется двумя путями: созданием нового и загрузкой
        // сохранения, и каждый из них пришлось бы помнить отдельно.
        // Присваивание float'а раз в кадр стоит ровно ничего, а
        // разойтись с текущим миром уже не может.
        cam.setWorldSeed(worldSeed);

        // Стрела смотрит взглядом этого кадра, а не такта (camera.h).
        cam.followTarget(*world, cam.forward(), dt);

        // Phase 14: audio update
        {
            audio::AudioListener listener;
            listener.position = render->camera().position();
            listener.forward  = render->camera().forward();
            listener.up       = glm::vec3(0.f, 1.f, 0.f);
            audio::engine().update(dt, listener);

            musicCtx.paused = ui ? ui->paused() : false;
            if (player && player->pendingMusicDuck) {
                player->pendingMusicDuck = false;
                musicDirector.duck(audio::MusicDirector::FINISHER_DUCK_SEC);
            }

            // Бой и «под землёй» — обход пула мобов и вертикальный
            // столб чтений вокселей до потолка мира. Музыке хватает
            // четырёх раз в секунду; каждый кадр это было полторы
            // сотни захватов замков в пустоту.
            ambienceTimer_ += dt;
            if (ambienceTimer_ >= 0.25f) {
                ambienceTimer_ = 0.f;
                hostilesNearby(cachedHostiles_, cachedAttacking_);
                cachedBossFight_   = bossFightNearby();
                cachedUnderground_ = isUnderground(player->controller.state().position);
                if (world) {
                    const auto pp = player->controller.state().position;
                    cachedBiome_ = (u32)world->generator().biomeAt((i32)std::floor(pp.x),
                                                                   (i32)std::floor(pp.z));
                }
            }
            musicCtx.nearbyHostiles = cachedHostiles_;
            musicCtx.inCombat = cachedAttacking_ > 0;

            // Деревня — та, в кольце которой стоим. Раньше здесь
            // стояло «рядом станция крафта», и деревенская музыка
            // включалась у любой наковальни посреди леса, а в самой
            // деревне молчала, стоило отойти от верстака.
            musicCtx.inVillage =
                player->villageStyle != world::VillageStyle::Count;
            musicCtx.villageStyle = (u32)player->villageStyle;

            // Биом под игроком. Читается вместе с боем и подземельем,
            // четыре раза в секунду: климат — четыре fBm-поля, каждый
            // кадр их считать незачем.
            musicCtx.biome = cachedBiome_;
            musicCtx.underground = cachedUnderground_;
            musicCtx.bossFight = cachedBossFight_;

            if (auto* hp = registry.get<ecs::Health>(player->entity()))
                musicCtx.playerHealthPct = hp->max > 0.f ? hp->current / hp->max : 1.f;
            musicDirector.update(dt, musicCtx);
        }

        syncLayoutEditor();

        // ТЗ 4.6: прогресс генерации мира вокруг игрока.
        // Считаем долю чанков в ближнем радиусе, у которых уже есть меш:
        // пока их мало, игрок смотрит в пустоту и без индикатора не
        // понимает, что происходит.
        // Индикатор загрузки: доля чанков в ближнем радиусе, у которых
        // уже есть данные. Восемь десятков поисков чанка, каждый —
        // разделяемый замок на общей карте, которую в это же время
        // пишут потоки генерации. Индикатору хватает четырёх раз в
        // секунду; каждый кадр он мешал тем, чей прогресс показывает.
        loadProgressTimer_ += dt;
        if (ui && loadProgressTimer_ >= 0.25f) {
            loadProgressTimer_ = 0.f;
            ui->loadProgress = nearChunksReady(player->controller.state().position);
        }

        // Снимок мира двигается по шагу в кадр: подготовка
        // территории и рендер тайлов не должны съедать кадр целиком.
        tickIso();
        tickGenLayers();
        tickWorldPreviews();

        if (ui) {
            ui->tickUi(dt);
            // Отметки урона показывают направление ОТНОСИТЕЛЬНО
            // взгляда: повернулся — повернулись и они. Yaw живёт
            // здесь, в цикле, поэтому передаётся в интерфейс явно.
            ui->setViewYaw(cameraYawPitch.x);
        }

        touch.endFrame();
    }

    void prepareFrame(f32 timeSec, f32 dt) {
        const auto now = std::chrono::steady_clock::now();
        const f32 elapsed = std::chrono::duration<f32>(now - fpsTime).count();
        ++frameCount;

        if (elapsed >= 1.0f) {
            fps = (f32)frameCount / elapsed;
            frameCount = 0;
            fpsTime = now;

            if (player && world) {
                auto* prog = player->progression();
                auto* inv = player->inventory();
                auto* wal = player->wallet();
                char timeBuf[32];
                playtime.format(timeBuf, sizeof(timeBuf));

                LOGI("FPS=%u LV=%u gold=%llu inv=%u mobs=%u npc=%u voices=%u cells=%zu time=%s",
                     (u32)fps,
                     prog ? prog->level : 0u,
                     (unsigned long long)(wal ? wal->gold : 0),
                     inv ? inv->usedSlotCount() : 0u,
                     spawner ? spawner->mobCount() : 0u,
                     npcSpawner ? npcSpawner->activeNpcCount() : 0u,
                     audio::engine().activeVoiceCount(),
                     spatialHash.cellCount(),
                     timeBuf);
            }
        }

        // Кого показывает интерфейс, решает этот кадр: указатели с
        // прошлого могли пережить свой мир (ролик закрыт, мир сменён).
        overlayPlayer_ = nullptr;
        overlayWorld_  = nullptr;

        // Презентация: свой мир, свой реестр, свой герой.
        if (render && presentation_) {
            present::Presentation& P = *presentation_;
            const render::ParticleBudget budget =
                render::particleBudget(effectiveGraphics().particles);
            render::precipInstances(P.precip(), 0.f, render->camera().position(),
                                    precipInstances, budget);
            entityLayer_.setPrecip(precipInstances.data(), (u32)precipInstances.size());
            render::particleInstances(world::particles(), render->camera().position(),
                                      particleInstances, budget);
            const u32 material = (u32)particleInstances.size();
            // Время мира ролика, а не приложения: вода, трава и искры
            // качаются по нему, и оно идёт только вперёд.
            const f32 t = P.worldTime();
            render::pickupGlints(P.registry(), t, render->camera().position(),
                                 particleInstances);
            entityLayer_.setParticles(particleInstances.data(), (u32)particleInstances.size(),
                                      material);
            render->setOutline(render::aimOutline(P.world(), P.target(), &P.hero()));
            {
                // В ролике участник с телом — его герой.
                const sim::ParticipantView hero{ P.hero().entity(), P.hero().controller.state().position };
                render::gameLights(P.registry(), sim::one(hero), gameLights_);
            }
            render->setTransientLights(gameLights_.data(), (u32)gameLights_.size());
            overlayPlayer_ = &P.hero();
            overlayWorld_  = &P.world();
            render->prepareFrame(vk, P.world(), P.registry(), t, dt, P.drawAlpha());
            if (render->takeTuneChange()) cfg::settings().save(settingsPath);
            // Ролику уведомления поверх кадра не нужны.
            (void)render->takeTuneNotice();
            return;
        }

        if (render && world && player) {
            // Целиться можно только из игры: в главном меню, под любым
            // экраном поверх игры (сумка, пауза, разговор) и мёртвым
            // рамки блока быть не должно — касание там не ломает блок,
            // и рамка обещала бы действие, которого нет.
            const bool aiming = !player->dead &&
                                (!ui || (!ui->atMainMenu && ui->screen == ui::Screen::Hud));
            const physics::RayHit hit = aiming ? player->mineTarget(*world)
                                               : physics::RayHit{};
            const render::ParticleBudget budget =
                render::particleBudget(effectiveGraphics().particles);
            render::precipInstances(precip, weather.snowMix(),
                                    render->camera().position(), precipInstances, budget);
            entityLayer_.setPrecip(precipInstances.data(), (u32)precipInstances.size());

            render::particleInstances(world::particles(),
                                      render->camera().position(),
                                      particleInstances, budget);
            // Осколки освещает мир, искры светятся сами: первые
            // `material` — вещество.
            const u32 material = (u32)particleInstances.size();
            // Искры над тем, что лежит и ждёт, — тем же потоком.
            render::pickupGlints(registry, timeSec, render->camera().position(),
                                 particleInstances, drawAlpha_);
            entityLayer_.setParticles(particleInstances.data(),
                                      (u32)particleInstances.size(), material);

            // Существо под прицелом — обводкой по силуэту (решение
            // автора 13 октября 2026): житель — цветом акцента, враг —
            // красным, прочее — светлым (render::outlineColor). Только
            // если оно на луче первым: за кустом или факелом цель —
            // они, и взаимодействие уйдёт в них (Player::interactWith),
            // а рамки у блока за существом нет.
            const player::Player::LookTarget& look = player->lookTarget();
            const bool beingFirst = aiming && look.entity.valid() &&
                                    (!hit.hit || look.entityDist < hit.distance);
            render::OutlineKind kind = render::OutlineKind::None;
            // Рамка цели — опцией (3.3.5): выключена — существо не
            // обводится, у блока остаётся только набитое при добыче.
            const bool aimFrame = cfg::settingsConst().showTargetOutline;
            if (beingFirst && aimFrame)
                kind = registry.get<npc::NpcTag>(look.entity) ? render::OutlineKind::Friend
                     : registry.get<ecs::EnemyTag>(look.entity) ? render::OutlineKind::Enemy
                     : render::OutlineKind::Neutral;
            entityLayer_.setOutline(look.entity, kind);
            // Камера в глазах — в глазах этого участника; прибитая
            // отладочная — ничьих (EntityLayer::setEyes).
            entityLayer_.setEyes(render->camera().debugCamera() ? ecs::Entity{} : player->entity());
            render->setOutline(render::aimOutline(*world, beingFirst ? physics::RayHit{} : hit,
                                                  player.get(), aimFrame));
            // Свет в руке и на поясе — у каждого участника с телом (Р3).
            render::gameLights(registry, participants_, gameLights_);
            render->setTransientLights(gameLights_.data(), (u32)gameLights_.size());
            overlayPlayer_ = player.get();
            overlayWorld_  = world.get();
            render->setFrameInterval(frameInterval_);
            render->prepareFrame(vk, *world, registry, timeSec, dt, drawAlpha_);
            // Автонастройка сменила глубину по замеру — настройки
            // поменялись сами и должны пережить перезапуск; игроку —
            // короткое уведомление, почему картинка сменилась сама.
            if (render->takeTuneChange()) cfg::settings().save(settingsPath);
            if (const i32 d = render->takeTuneNotice(); d != 0 && ui)
                ui->noteAutoTune(d, dbg::now());
            // Страж 30 кадров (Р15) упростил кадр — и при выключенной
            // автонастройке игрок узнаёт, почему.
            if (render->takeFloorNotice() > 0 && ui) ui->noteFrameFloor(dbg::now());
            if (ui) ui->setFrameFloorDepth(render->graphicsState().floorDepth);
        }
        // Кнопка HUD объяснила себя — второй раз подсказки не будет и
        // после перезапуска (И19).
        if (ui && ui->takeHudHintsChanged()) cfg::settings().save(settingsPath);
    }

    // ============================================================
    // platform::App: что платформа зовёт у игры
    // ============================================================

    /// APP_CMD_WINDOW_RESIZED и APP_CMD_CONFIG_CHANGED.
    void onWindowResized() override {
        // Размер окна запоминается — с ним игра откроется в следующий раз
        // (компьютер, К5: W5). Во весь экран — нет: это размер монитора.
        if (services_.desktop()) {
            i32 w = 0, h = 0;
            if (window_.windowedSize(w, h)) {
                cfg::settings().windowW = w;
                cfg::settings().windowH = h;
            }
        }
        if (!initialized && boot_ == Boot::Off) return;
        const i32 ww = window_.width();
        const i32 wh = window_.height();
        winW_ = ww; winH_ = wh;
        // Цепочка — только если окно и правда стало другим: Android шлёт
        // эти команды и тому же окну, на каждом запуске и возвращении.
        vk.onWindowChanged((u32)std::max(0, ww), (u32)std::max(0, wh));
        touch.setViewport(ww, wh);
        // Окно перенесли на монитор с другим масштабом — плотность
        // другая: читалась она один раз, и интерфейс оставался прежнего
        // размера (WINDOWS_PRODUCT_AUDIT.md, Н13).
        if (const i32 dpi = services_.densityDpi(); ui && dpi != densityDpi_) {
            densityDpi_ = dpi;
            ui->setDensityDpi(dpi);
        }
        if (ui) ui->setScreenSize(ww, wh);
        applySurfaceGeometry();
    }
    /// Плотность экрана, с которой собран интерфейс.
    i32 densityDpi_ = 0;

    void onFocus(bool gained) override {
        if (!gained) {
            // Только из игры: в главном меню мир уже сохранён выходом в
            // меню или в нём вовсе не играли — и свежий мир первого
            // запуска не должен занимать слот.
            if (initialized && player && world && !(ui && ui->atMainMenu))
                saveWorld();
        }
        hasFocus = gained;
        // Alt+Tab уводит окно раньше, чем Alt отпущен: отпускания оно уже
        // не увидит, и колесо осталось бы на камере.
        if (!gained) { releaseMouseButtons(); releaseHeldActions(); altHeld_ = false; }
        updateRunning();
    }

    /// APP_CMD_LOW_MEMORY.
    void onLowMemory() override {
        // Системе не хватает памяти. Больше всего её держит мир:
        // чанк — это четверть мегабайта вокселей, а их в круге
        // полторы сотни, то есть под сорок мегабайт, и это без
        // мешей в видеопамяти. Если не отдать ничего, система
        // выберет сама — и выберет весь процесс.
        //
        // Отдаём дальние чанки, оставляя ближний круг. Потоковая
        // загрузка вернёт их обратно по бюджету, когда память
        // появится, и по мере того, как игрок пойдёт в их сторону.
        // И свёрнутому тоже: мир теперь живёт, пока окна нет, и
        // система просит память как раз у фоновых приложений.
        if (!world || !player) {
            LOGW("APP_CMD_LOW_MEMORY (мир ещё не создан)");
            return;
        }
        constexpr i32 KEEP_CHUNKS = 3;   // ~96 блоков вокруг игрока
        const glm::vec3 pos = player->controller.state().position;
        const usize before = world->loadedChunks();
        auto doomed = world->collectUnloadCandidates(pos, KEEP_CHUNKS);
        if (render)
            for (const auto& c : doomed) render->forgetChunk(c);
        world->removeChunks(doomed);
        LOGW("APP_CMD_LOW_MEMORY: чанков было %zu, выгружено %zu, осталось %zu",
             before, doomed.size(), world->loadedChunks());
    }

    bool acceptsInput() const override { return initialized; }

    void onTouch(const platform::TouchEvent& e) override {
        mouseLast_ = e.mouse;
        setPadLast(false);
        // Палец вернулся — кнопки сразу на место, ДО разбора касания:
        // иначе первое касание после игры с клавиатуры прошло бы мимо
        // кнопки, которая под ним.
        if (!e.mouse && !touchLast_) {
            touchLast_ = true;
            syncPadButtons(padBlocked_);
        }
        // У пальца наведения нет.
        if (!e.mouse && ui) ui->clearHover();
        // Палец или мышь — фокус клавиш прячется (К5, W6); палец
        // по полю ввода открывает экранную клавиатуру, мышь — нет.
        if (ui) ui->pointerInput(e.mouse);
        touch.onTouch(e);
    }

    // ---- Мышь (компьютер, К5, W3) ----
    void onMouseMove(f32 x, f32 y, f32 dx, f32 dy) override {
        mouseLast_ = true;
        noteNonTouchInput();
        // В захвате мышь — взгляд; в меню она — указатель, и то, что
        // под ним, подсвечивается.
        if (window_.mouseCaptured()) {
            touch.injectMouseLook({ dx, dy });
            if (ui) ui->clearHover();
        } else if (ui) {
            ui->setHover(x, y);
            ui->pointerInput(true);
        }
    }

    // Кнопки мыши — по раскладке игрока (К5, W4): по умолчанию левая —
    // удар, правая — защита.
    bool onMouseButton(platform::MouseButton b, bool down, f32, f32) override {
        using A = controls::Action;
        mouseLast_ = true;
        noteNonTouchInput();
        if ((u32)b >= controls::MouseHolds::BUTTONS) return false;
        // Экран «Клавиши и кнопки» ждёт кнопку мыши — она его, любая.
        if (ui && ui->bindCaptureActive() && ui->bindCaptureColumn() == ui::BindColumn::Mouse) {
            if (down) ui->captureMouse(b);
            return true;
        }
        if (down && ui) ui->noteNavSource(ui::UiSystem::NavSource::Keys);
        // Нажатие — по раскладке, отпускание — то, что взяли при нажатии.
        const controls::MouseHold step = controls::mouseStep(binds_, mouseHolds_, b, down);
        if (!down) {
            if (!step.held()) return false;
            releaseMouseHold(step);
            return true;
        }
        const A a = step.action;
        // Свободный курсор — палец: левой жмут интерфейс. Прочие кнопки
        // в меню — только экраны: ими же экран и закрывают, как клавишей.
        if (!window_.mouseCaptured()) {
            if (b == platform::MouseButton::Left) return false;
            if (a != A::Inventory && a != A::Quests && a != A::Pause && a != A::Map) return false;
        }
        // В игре кнопка без действия тоже взята: левая иначе пришла бы
        // касанием в середину экрана.
        if (a == A::Count) return true;
        if (a == A::Attack) {
            // Удар — по месту: по блоку под прицелом, когда бить некого,
            // — добыча. Цель добычи — и блок, и куст: по кусту кнопка
            // ломает ветки, а не машет впустую.
            const bool aimed = player && world && player->mineTarget(*world).hit;
            const u32 btn = controls::leftClickAction(enemyInReach(), aimed) == controls::LeftClick::Break
                          ? btnBreak_ : btnAttack_;
            mouseHolds_.press(b, a, btn);
            touch.injectGamepadButton(btn, true);
        } else {
            mouseHolds_.press(b, a);
            performAction(a, true);
        }
        return true;
    }

    /// Отпустить то, что держит кнопка мыши.
    void releaseMouseHold(const controls::MouseHold& h) {
        if (h.btn) touch.injectGamepadButton(h.btn, false);
        else if (h.held()) performAction(h.action, false);
    }

    void onMouseWheel(f32 dy) override {
        mouseLast_ = true;
        noteNonTouchInput();
        if (!ui) return;
        // В меню колесо листает список под курсором.
        if (ui->wheelScroll(dy)) return;
        // Колесо в игре — по поясу, тем же действием, что касание ячейки;
        // с левым Alt — дальность камеры, как щипок на телефоне (решение
        // автора 13 октября 2026), и она запоминается так же.
        if (!player || ui->atMainMenu || ui->screen != ui::Screen::Hud) return;
        const i32 steps = wheel_.take(dy);
        if (steps == 0) return;
        if (altHeld_) {
            player->wheelCamera(steps);
            cfg::settings().cameraDistance = player->thirdPersonDistance;
            return;
        }
        hotbarStep(steps, items::INV_HOTBAR_SLOTS);
    }

    /// Пояс на steps ячеек — колесом или крестовиной: вперёд (от себя,
    /// влево по крестовине) — к меньшему номеру, по кругу из count
    /// ячеек. Тем же действием, что касание ячейки (Р3); только в игре.
    void hotbarStep(i32 steps, u32 count) {
        if (!ui || !player || ui->atMainMenu || ui->screen != ui::Screen::Hud) return;
        const auto* inv = player->inventory();
        if (!inv || steps == 0) return;
        player::ScreenAction a;
        a.kind = player::ScreenActionKind::TapHotbar;
        a.slot = (i32)controls::cycleHotbar(inv->activeHotbar, steps,
                                            std::min<u32>(count, items::INV_HOTBAR_SLOTS));
        pendingActions_.push_back(a);
    }

    // ---- Клавиатура (компьютер, К5: W3, W4) ----
    //
    // Все клавиши, кроме закреплённых (Esc, F3, F11), — по раскладке
    // игрока (controls::Bindings): действия, движение и взгляд.
    bool onKeyboard(platform::KeyCode k, bool down) override {
        noteNonTouchInput();
        if (k == platform::KeyCode::LShift || k == platform::KeyCode::RShift) shiftHeld_ = down;
        if (k == platform::KeyCode::LAlt) altHeld_ = down;
        // Экран «Клавиши и кнопки» ждёт клавишу — она его, вся, даже F11
        // и Esc: закреплённую он отклонит с подписью, Esc — отмена.
        if (ui && ui->bindCaptureActive()) {
            if (down) ui->captureKey(k);
            return true;
        }
        // F11 — окно или полный экран, откуда угодно, и запоминается.
        if (k == platform::KeyCode::F11) {
            if (down && services_.desktop()) {
                auto& s = cfg::settings();
                s.fullscreen = !s.fullscreen;
                window_.setFullscreen(s.fullscreen);
                if (!settingsPath.empty()) s.save(settingsPath);
            }
            return true;
        }
        if (ui && ui->bootScreen.active()) return true;
        // Набирают текст — буквы идут в поле (onText), а не в игру;
        // Esc — по-прежнему «назад».
        if (ui && ui->textEntryActive()) {
            if (k == platform::KeyCode::Escape) return false;
            if (down) ui->typeKey(k);
            return true;
        }
        // Меню: стрелки — фокус, Enter и Пробел — нажать, Tab — вкладки
        // (К5, W6). Прочие клавиши — как в игре: «I» закрывает сумку.
        if (ui && ui->menuNavActive() && menuKeyboard(k, down)) return true;
        // Esc — «назад», F3 — окно отладки: закреплены, платформа пришлёт
        // их кнопками (onKey).
        if (k == platform::KeyCode::Escape || k == platform::KeyCode::F3) return false;
        // Остальное — по раскладке игрока (К5, W4). Клавиша без действия
        // тоже взята: иначе платформа прочла бы её «как геймпад» по
        // прежним местам, мимо переназначения.
        // Подсказки (меню, «финишер готов») — клавиатурой, раз играют ею.
        if (down && ui) ui->noteNavSource(ui::UiSystem::NavSource::Keys);
        const controls::Action a = binds_.actionForKey(k);
        if (a != controls::Action::Count) performAction(a, down);
        return true;
    }

    void onText(const char* utf8) override {
        if (ui && ui->textEntryActive()) ui->typeText(utf8);
    }

    /// Клавиша 1–9 — то же, что касание ячейки пояса.
    void hotbarKey(u32 index) {
        if (!ui || !player || ui->atMainMenu || ui->screen != ui::Screen::Hud) return;
        player::ScreenAction a;
        a.kind = player::ScreenActionKind::TapHotbar;
        a.slot = (i32)index;
        pendingActions_.push_back(a);
    }

    /// Клавиша экрана открывает его из игры и закрывает, если он открыт.
    void toggleScreen(ui::Screen s) {
        if (!ui || !player || ui->atMainMenu) return;
        if (ui->screen == s) { ui->onBackPressed(); return; }
        if (ui->screen != ui::Screen::Hud) return;
        if (s == ui::Screen::Inventory) ui->openInventory();
        else                            ui->openScreen(s);
    }

    /// Есть ли перед прицелом, в досягаемости оружия в руке, тот, кого
    /// можно ударить: тогда левая кнопка бьёт, а не копает стену за ним.
    bool enemyInReach() {
        if (!player || !world) return false;
        const auto* eq = registry.get<combat::EquippedWeapon>(player->entity());
        const combat::WeaponDef& def = combat::weapons().get(eq ? eq->weaponId : 0);
        // Дальнее оружие и чары — всегда удар: копать им нечем.
        if (def.style != combat::AttackStyle::Melee) return true;
        std::vector<combat::HitTarget> hits;
        combat::meleeConeHits(*world, registry, &spatialHash,
                              player->controller.state().position + glm::vec3(0.f, 1.3f, 0.f),
                              player->aimDir(), def.reach, def.coneAngle,
                              combat::Faction::of(registry, player->entity()),
                              player->entity(), hits);
        return !hits.empty();
    }

    /// Отпустить всё, что держит мышь: курсор отпущен (открылось меню),
    /// окно ушло из фокуса — кнопка, нажатая в игре, не должна залипнуть.
    void releaseMouseButtons() {
        mouseHolds_.releaseAll([this](const controls::MouseHold& h) { releaseMouseHold(h); });
    }

    /// Захват курсора — по тому, что на экране (controls::wantsMouseCapture).
    void updateMouseCapture() {
        controls::CaptureInputs in;
        in.inGame    = initialized && player && world && ui && !ui->atMainMenu &&
                       !ui->bootScreen.active();
        in.hudOnly   = ui && ui->screen == ui::Screen::Hud;
        in.dead      = player && player->dead;
        in.touchLast = !mouseLast_;
        in.freeCursor = held_[(u32)controls::Action::FreeCursor];
        const bool want = hasFocus && controls::wantsMouseCapture(in);
        if (!want) releaseMouseButtons();
        window_.setMouseCaptured(want);
        // Ввод текста — только пока есть поле: иначе система открывала
        // бы свой способ ввода на каждую клавишу игры.
        window_.setTextInput(ui && ui->textEntryActive());
    }

    /// Стики геймпада: мёртвая зона по кругу (controls::stickDeadZone).
    void onPadAxes(const platform::PadAxes& a) override {
        const controls::Stick mv = controls::stickDeadZone(a.lx, a.ly);
        const controls::Stick lk = controls::stickDeadZone(a.rx, a.ry);
        if (mv.x != 0.f || mv.y != 0.f || lk.x != 0.f || lk.y != 0.f)
            notePadInput();
        // Стики — состоянием: с клавишами движения и взгляда они
        // складываются каждый кадр (injectSticks).
        padMove_ = { mv.x, -mv.y };   // экранный Y вниз
        padLook_ = { lk.x, lk.y };
    }

    /// Геймпад отключился посреди игры (решение автора 25 октября 2026):
    /// нажатое платформа уже отпустила, а игра открывает меню паузы —
    /// игрок видит, что управление ушло. Мир под меню живёт, как под
    /// любым открытым меню (участник не один). На телефоне возвращаются
    /// экранные кнопки: дальше, может быть, играют пальцем.
    void onPadRemoved() override {
        if (!padLast_) return;
        setPadLast(false);
        if (!services_.desktop()) {
            touchLast_ = true;
            syncPadButtons(padBlocked_);
        }
        if (ui && player && !ui->atMainMenu && ui->screen == ui::Screen::Hud) {
            LOGI("геймпад отключился — пауза");
            ui->openScreen(ui::Screen::PauseMenu);
        }
    }

    /// Движение и взгляд: стики и клавиши вместе, каждый кадр; dt —
    /// время кадра, взгляд — скоростью в секунду (PAD_LOOK_RATE).
    void injectSticks(f32 dt) {
        using A = controls::Action;
        auto h = [this](A a) { return held_[(u32)a] ? 1.f : 0.f; };
        glm::vec2 mv = padMove_ + glm::vec2(h(A::MoveRight) - h(A::MoveLeft),
                                            h(A::MoveForward) - h(A::MoveBack));
        if (glm::length(mv) > 1.f) mv = glm::normalize(mv);
        touch.injectGamepadMove(mv);
        // Держат Select — правый стик ведёт дальность камеры, а не
        // взгляд: вниз — дальше, вверх — ближе, до глаз (Player::
        // zoomCamera, тем же путём, что щипок).
        glm::vec2 stickLook = padLook_;
        if (padCameraHeld_) {
            if (player && std::fabs(padLook_.y) > 0.05f) {
                player->zoomCamera(std::exp(padLook_.y * PAD_CAMERA_ZOOM_RATE * dt));
                cfg::settings().cameraDistance = player->thirdPersonDistance;
                padCameraZoomed_ = true;
            }
            stickLook = glm::vec2(0.f);
        }
        const glm::vec2 lk = stickLook + glm::vec2(h(A::LookRight) - h(A::LookLeft),
                                                   h(A::LookDown) - h(A::LookUp));
        // В единицах свайпа (он нормирован на высоту экрана): та же
        // чувствительность и инверсия, что у пальца и мыши.
        if (lk.x != 0.f || lk.y != 0.f) touch.injectGamepadLook(lk * (controls::PAD_LOOK_RATE * dt));
    }

    /// Действие игрока с клавиши или кнопки геймпада — теми же путями,
    /// что касание: экранными кнопками и действиями экрана (Р3).
    void performAction(controls::Action a, bool down) {
        using A = controls::Action;
        if ((u32)a >= controls::ACTION_COUNT) return;
        held_[(u32)a] = down;
        switch (a) {
            case A::MoveForward: case A::MoveBack: case A::MoveLeft: case A::MoveRight:
            case A::LookUp: case A::LookDown: case A::LookLeft: case A::LookRight:
                break;   // состоянием — в injectSticks
            case A::Jump:     touch.injectGamepadButton(btnJump_, down);     break;
            case A::Attack:   touch.injectGamepadButton(btnAttack_, down);   break;
            case A::Block:    touch.injectGamepadButton(btnBlock_, down);    break;
            case A::Break:    touch.injectGamepadButton(btnBreak_, down);    break;
            case A::Place:    touch.injectGamepadButton(btnPlace_, down);    break;
            case A::Interact: touch.injectGamepadButton(btnInteract_, down); break;
            case A::UseItem:  touch.injectGamepadButton(btnUseItem_, down);  break;
            case A::Dash:     touch.injectGamepadButton(btnDash_, down);     break;
            // Та же экранная кнопка, что на телефоне: способность и
            // готовность проверяет игрок (решение автора 19 октября 2026).
            case A::Finisher: touch.injectGamepadButton(btnFinisher_, down); break;
            case A::Sprint:   touch.injectGamepadSprint(down);               break;
            case A::Inventory: if (down) toggleScreen(ui::Screen::Inventory); break;
            case A::Quests:    if (down) toggleScreen(ui::Screen::QuestLog);  break;
            case A::Pause:     if (down && ui) ui->togglePause();             break;
            // Тем же переключателем, что экранная кнопка камеры.
            case A::CameraView: touch.injectGamepadButton(btnCamera_, down);   break;
            // Карта крупно — экран, как сумка (ROADMAP 3.3.9); курсор —
            // состоянием (held_), его читает updateMouseCapture.
            case A::Map:        if (down) toggleScreen(ui::Screen::Map);      break;
            case A::FreeCursor: break;
            default:
                if (down && a >= A::Hotbar1 && a <= A::Hotbar9)
                    hotbarKey((u32)a - (u32)A::Hotbar1);
                break;
        }
    }

    /// Отпустить всё, что держат клавиши и кнопки: окно ушло из фокуса.
    void releaseHeldActions() {
        for (u32 i = 0; i < controls::ACTION_COUNT; ++i)
            if (held_[i]) performAction((controls::Action)i, false);
        padCameraHeld_ = false;
    }

    /// Кнопка «Назад» и кнопки геймпада.
    bool onKey(platform::Key k, bool down) override {
        using platform::Key;
        // «Назад» на телефоне — жест пальцем, а не клавиатура. Только
        // нажатие: отпускания приходят и от отключения геймпада, а оно
        // не значит, что им играют.
        if (k != Key::Back && k != Key::Debug && down) notePadInput();
        // Под экраном загрузки меню не видно — и нажимать в нём нечего.
        if (ui && ui->bootScreen.active()) return true;
        // Экран «Клавиши и кнопки» ждёт кнопку: «Назад» — отмена.
        if (ui && ui->bindCaptureActive()) {
            if (down) ui->capturePad(k);
            return true;
        }
        // Меню: крестовина — фокус, A — нажать, B — назад, L1/R1 —
        // вкладки (К5, W6). Прочие кнопки — как в игре.
        if (ui && ui->menuNavActive() && menuPad(k, down)) return true;
        switch (k) {
            case Key::Back:
                // Назад закрывает открытый экран, а не приложение.
                if (down && ui) ui->onBackPressed();
                return true;
            case Key::PadSelect:
                // В игре Select — камера (3.5.6; ответ автора 28 октября
                // 2026 — вся игра с геймпада): нажать — первое или третье
                // лицо, держать и вести правый стик — дальность, как щипок
                // и Alt+колесо (injectSticks). Пауза — у Start.
                if (ui && player && ui->screen == ui::Screen::Hud && !ui->atMainMenu) {
                    if (down) {
                        padCameraHeld_ = true;
                        padCameraZoomed_ = false;
                    } else if (padCameraHeld_) {
                        padCameraHeld_ = false;
                        if (!padCameraZoomed_) {
                            performAction(controls::Action::CameraView, true);
                            performAction(controls::Action::CameraView, false);
                        }
                        player->pinchEnded();
                    }
                    return true;
                }
                padCameraHeld_ = false;
                if (down && ui) ui->onBackPressed();
                return true;
            case Key::Start:
                if (down && ui) ui->togglePause();
                return true;
            case Key::Debug:
                // F3 открывает и закрывает окно отладки.
                if (down && ui) {
                    if (ui->debugWindowOpen()) ui->onBackPressed();
                    else                       ui->openDebugWindow();
                }
                return true;
            // Крестовина в игре (решение автора 25 октября 2026): ←/→ —
            // ячейка пояса, ↓ — сумка, ↑ — карта. Не переназначается: в
            // меню она ходит по фокусу (menuPad выше), а сумка и карта —
            // тем же переключателем, что их клавиши.
            case Key::PadLeft: case Key::PadRight:
                if (down && ui) {
                    ui->noteNavSource(ui::UiSystem::NavSource::Pad);
                    hotbarStep(k == Key::PadLeft ? 1 : -1, ui->layout().hotbarVisibleSlots());
                }
                return true;
            case Key::PadDown: case Key::PadUp:
                if (down && ui) {
                    ui->noteNavSource(ui::UiSystem::NavSource::Pad);
                    toggleScreen(k == Key::PadDown ? ui::Screen::Inventory : ui::Screen::Map);
                }
                return true;
            default: {
                // Кнопки геймпада — по раскладке игрока (К5, W4;
                // controls/bindings). По умолчанию рывок — на левом
                // курке, под тем же пальцем, что стик направления: рвутся
                // туда, куда идут; защита — на правом, под тем же
                // пальцем, что удар на X: блок и удар чередуют одной рукой.
                // Подсказки — кнопками геймпада, раз играют им.
                if (down && ui) ui->noteNavSource(ui::UiSystem::NavSource::Pad);
                const controls::Action a = binds_.actionForPad(k);
                if (a != controls::Action::Count) performAction(a, down);
                return true;
            }
        }
    }

    /// Во время запуска — кадры экрана загрузки, с фокусом или без:
    /// загрузка не ждёт, пока игрок вернётся к окну.
    bool wantsFrames() const override {
        return boot_ != Boot::Off || (running && initialized);
    }
    bool wantsQuit() const override { return wantQuit; }

    /// Выход: из меню игры (wantQuit) или система закрывает активность.
    void shutdown() override {
        wantQuit = false;
        shutdownAll();
        releaseWorld();
    }

    // ---- Замер кадра ----
    //
    // Время отсчитывается от старта приложения: секунды от эпохи
    // (~1.75e9) во float дают шаг дискретизации ~128 с, из-за чего
    // ломался цикл дня и ночи и анимация в шейдерах.
    const std::chrono::steady_clock::time_point startTime = std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point lastTime = startTime;
    /// Настоящий интервал последнего кадра, секунд (до обрезки dt).
    f32 frameInterval_ = 0.f;
    /// Часы мира, на которых он стоит, пока снимается заметность
    /// ступеней лестницы (render::LadderLook).
    f32 lookTimeSec_ = 0.f;
    /// Сцены заметности (ответ автора 24 октября 2026): зерно мира —
    /// деревня у реки, вид из-за спины героя; день, вечер с длинными
    /// тенями, ночь с факелами и дождём, лес. Час — доля суток (0,5 —
    /// полдень).
    static constexpr u64 LADDER_LOOK_SEED = 15540598626978682403ull;
    static constexpr u32 LADDER_LOOK_SCENES = 4;
    glm::vec3 lookHome_{0.f};
    /// Запуск с замером заметности (graphics_ladder_look): весь сеанс —
    /// в своём мире, без сохранений (saveWorld), и после конца замера
    /// тоже — его мир переставлен сценами.
    bool lookSession_ = false;
    /// Идёт развёртка настроек (только сборка без окна для проверок).
    bool sweepingSettings() const {
#ifdef VOXEL_TEST_HOOKS
        return settingsSweep && !settingsSweepDone;
#else
        return false;
#endif
    }

    /// Поставить сцену заметности `scene`: место героя, час и погода.
    /// Мир потом идёт LadderLook::WARM_SEC — дождь набирает капли, —
    /// и встаёт на время снимков.
    void applyLadderLookScene(u32 scene) {
        if (!world || !player) return;
        static constexpr const char* NAMES[] = { "день у деревни", "вечер, длинные тени",
                                                 "ночь, факелы и дождь", "лес" };
        static constexpr f32 HOURS[] = { 0.35f, 0.72f, 0.92f, 0.40f };
        const u32 s = std::min(scene, LADDER_LOOK_SCENES - 1);
        const world::TerrainGenerator& terrain = world->generator();
        glm::vec3 at = lookHome_;
        if (s == 3) {
            // Лес — ближайший к деревне по кольцам.
            bool found = false;
            for (i32 r = 48; r <= 640 && !found; r += 32)
                for (u32 k = 0; k < 24 && !found; ++k) {
                    const f32 a = (f32)k * 6.2831853f / 24.f;
                    const i32 x = (i32)std::lround(lookHome_.x + std::cos(a) * (f32)r);
                    const i32 z = (i32)std::lround(lookHome_.z + std::sin(a) * (f32)r);
                    if (terrain.biomeAt(x, z) != world::BiomeId::Forest) continue;
                    at = { (f32)x + 0.5f, (f32)terrain.surfaceHeight(x, z) + 1.f, (f32)z + 0.5f };
                    found = true;
                }
            if (!found) LOGW("заметность лестницы: леса у деревни нет — сцена леса у деревни");
        }
        // Сутки, в которые в этот час у места идёт дождь (ночью) или ясно
        // (остальные сцены): погода — чистая функция места и времени.
        const bool wantRain = s == 2;
        u32 day = dayCycle.day();
        for (u32 d = day; d < day + 4000; ++d) {
            const f64 t = ((f64)d + (f64)HOURS[s]) * (f64)world::DayCycle::DAY_LENGTH_SEC;
            const world::WeatherSample w = weather.field().at(terrain, (i32)at.x, (i32)at.z, t);
            if (wantRain ? (w.precip >= 0.5f && !w.snow) : (w.precip < 0.05f && w.cloud < 0.3f)) {
                day = d;
                break;
            }
        }
        player->controller.setPosition(at);
        dayCycle.setRaw(HOURS[s], day);
        weather.snap(terrain, at, dayCycle.worldSeconds());
        LOGI("заметность лестницы: сцена %u — %s (час %.2f, сутки %u, место %.0f %.0f %.0f)", s + 1,
             NAMES[s], (double)HOURS[s], day, (double)at.x, (double)at.y, (double)at.z);
    }
    // Окно сводки измеряется НАСТОЯЩИМИ часами, а не накопленным dt:
    // dt обрезается сверху (0.1 с), и «кадров в секунду» из него
    // врало бы ровно там, где кадры идут хуже всего.
    std::chrono::steady_clock::time_point statWall = startTime;
    u64 lastPresented = 0;
    u32 statReports = 0;
    // Замеры кадра — в общем сборщике (core/debug_metrics.h): его
    // секундные окна видит окно отладки, а сводка журнала — это те же
    // окна, слитые за 1–3 секунды (Accum::merge). Своих накопителей у
    // сводки больше нет: два счёта одного и того же расходились бы.
    //
    // «Рисование» само по себе не отвечает ни на один вопрос: внутри
    // него и ожидание экрана, и запись команд. Поэтому они врозь, а
    // рядом — время, которое GPU ДЕЙСТВИТЕЛЬНО рисовал, по его
    // собственным меткам; по проходам — сумма равна времени кадра по
    // построению: проход начинается там, где кончился предыдущий.
    std::array<dbg::Accum, dbg::CAPACITY> statAcc_{};
    u32 statWindows_ = 0;
    // Планировщик и показ — состояния, снимаются раз в окно сборщика.
    f64 jobSampleAt_ = -1.0;
    u64 jobDoneAt_ = 0, jobBusyAt_ = 0, presentedAt_ = 0;

    /// Один кадр: логика, подготовка, рисование, сводка.
    // ============================================================
    // Потеря устройства Vulkan
    // ============================================================
    //
    // VK_ERROR_DEVICE_LOST — сброс или обновление драйвера, переключение
    // видеокарты: всё, что лежало на устройстве, пропало. Прежде кадры
    // просто переставали идти, и игрок видел замершую картинку без слова
    // (WINDOWS_PRODUCT_AUDIT.md, Н14). Теперь — как окно, которое не
    // удалось вернуть на прежнее устройство: мир — в свой слот
    // (leaveWindow), всё разбирается (shutdownAll) и собирается заново
    // (onWindowInit), с экраном загрузки и возвращением туда же, где
    // были. Сбросился драйвер MAX_DEVICE_LOSSES раз за запуск — с
    // видеокартой беда: игроку — словами (мир сохранён, если было куда:
    // saveWorld), выход.
    static constexpr u32 MAX_DEVICE_LOSSES = 3;
    u32 deviceLosses_ = 0;
    /// Окно уже поставлено по настройкам (размер, полный экран).
    bool windowPlaced_ = false;

    void recoverFromDeviceLoss() {
        ++deviceLosses_;
        LOGE("Vulkan: устройство потеряно (%u-й раз за запуск) — мир сохраняется, "
             "графика собирается заново", deviceLosses_);
        shutdownAll();
        if (deviceLosses_ >= MAX_DEVICE_LOSSES) {
            const char* text = cfg::T(cfg::StrKey::Start_DeviceLost);
            LOGE("Vulkan: устройство потеряно %u раз за запуск — игроку сказано, выход",
                 deviceLosses_);
            LOGE("игроку: %s", text);
            services_.showFatalError("Galdhold", text);
            wantQuit = true;
            return;
        }
        onWindowInit();
        // Собрать могло и не выйти (новое устройство не встало — тогда
        // onWindowInit уже сказал игроку и попросил выхода).
        if (vk.hasDevice() && !wantQuit)
            LOGI("Vulkan: графика собрана заново после потери устройства");
        else
            LOGE("Vulkan: после потери устройства графика не собралась");
    }

#ifdef VOXEL_TEST_HOOKS
    /// Проверка восстановления (hostcheck, прогон без окна): каждый
    /// такой кадр устройство «теряется». Только в сборке без окна для
    /// проверок — в выпуске такого входа нет.
    u32 loseDeviceAtFrame = 0;
    u32 testFrames_ = 0;
    /// Развёртка настроек (hostcheck, прогон без окна; ROADMAP 4.2,
    /// шаги 3, 4, 8): сочетания попарно, пресеты и крайности туда-обратно
    /// тем же путём, что меню (правка настроек и notifySettingsChanged),
    /// по SettingsSweep::HOLD_FRAMES кадров на шаг; дважды подряд —
    /// рост памяти процесса от второго прохода назван утечкой.
    bool settingsSweep = false;
    bool settingsSweepDone = false;
    std::vector<cfg::SettingsSweep::Step> sweepSteps_;
    u32 sweepStep_ = 0, sweepFrames_ = 0;
    std::vector<i64> sweepRss_;

    void settingsSweepTick() {
        if (!settingsSweep || settingsSweepDone || !ui) return;
        if (sweepSteps_.empty()) {
            sweepSteps_ = cfg::SettingsSweep::plan(cfg::settingsConst());
            LOGI("развёртка настроек: шагов %zu, по %u кадров", sweepSteps_.size(),
                 cfg::SettingsSweep::HOLD_FRAMES);
            sweepStep_ = 0;
            sweepFrames_ = 0;
            applySweepStep();
            return;
        }
        if (++sweepFrames_ < cfg::SettingsSweep::HOLD_FRAMES) return;
        // Шаг отстоял: точка замера — память процесса.
        if (sweepSteps_[sweepStep_].checkpoint) {
            platform::MemoryInfo mi;
            platform::readOsMemory(mi);
            sweepRss_.push_back(mi.rssBytes);
            LOGI("развёртка настроек: %s — память процесса %lld МБ", sweepSteps_[sweepStep_].name.c_str(),
                 (long long)(mi.rssBytes >> 20));
        }
        if (++sweepStep_ >= sweepSteps_.size()) {
            settingsSweepDone = true;
            const bool measured = sweepRss_.size() == 3 && sweepRss_[1] > 0 && sweepRss_[2] > 0;
            const i64 growMb = measured ? (sweepRss_[2] - sweepRss_[1]) >> 20 : 0;
            // Не измерено — тоже провал: иначе сломанный замер молча
            // выключил бы поиск утечки (проверяющий 24 октября 2026).
            if (!measured)
                LOGE("развёртка настроек: ПРОВАЛ — память процесса не измерена");
            else if (growMb > cfg::SettingsSweep::LEAK_MB)
                LOGE("развёртка настроек: ПРОВАЛ — второй проход прибавил %lld МБ памяти (предел %lld)",
                     (long long)growMb, (long long)cfg::SettingsSweep::LEAK_MB);
            else
                LOGI("развёртка настроек: шагов %zu пройдено, второй проход прибавил %lld МБ памяти "
                     "(предел %lld)", sweepSteps_.size(), (long long)growMb,
                     (long long)cfg::SettingsSweep::LEAK_MB);
            wantQuit = true;
            return;
        }
        sweepFrames_ = 0;
        applySweepStep();
    }
    void applySweepStep() {
        const cfg::SettingsSweep::Step& st = sweepSteps_[sweepStep_];
        LOGI("развёртка настроек: шаг %u из %zu — %s", sweepStep_ + 1, sweepSteps_.size(), st.name.c_str());
        cfg::Settings next = st.s;
        cfg::SettingsSweep::keepService(cfg::settingsConst(), next);
        cfg::settings() = next;
        ui->settingsChangedOutside();
    }
#endif

    void frame() override {
        // Устройство потеряно — собрать заново, прежде чем рисовать.
        if (vk.deviceLost()) { recoverFromDeviceLoss(); return; }
#ifdef VOXEL_TEST_HOOKS
        if (loseDeviceAtFrame && ++testFrames_ % loseDeviceAtFrame == 0) vk.simulateDeviceLoss();
#endif
        // Вырез камеры — каждый кадр: поворот на 180° переносит его на
        // другую сторону без смены размера окна. Интерфейс отступает от
        // него, кольцо джойстика встаёт целиком вне него.
        {
            const platform::SafeArea sa = window_.safeArea();
            touch.setSafeInsets((f32)sa.left, (f32)sa.top, (f32)sa.right, (f32)sa.bottom);
            if (ui) {
                ui->setSafeInsets({ (f32)sa.left, (f32)sa.top, (f32)sa.right, (f32)sa.bottom });
                placeButtons();
            }
        }
        // Частота экрана — каждый кадр: окно перенесли на другой
        // монитор, телефон сменил режим экрана — цель кадра другая.
        if (window_.refreshRate() != pacingRefreshHz_) applyFrameRate();
        if (boot_ != Boot::Off) { bootFrame(); return; }
#ifdef VOXEL_TEST_HOOKS
        settingsSweepTick();
#endif
        updateMouseCapture();
        const auto now = std::chrono::steady_clock::now();
        f32 dt = std::chrono::duration<f32>(now - lastTime).count();
        lastTime = now;
        // Настоящий интервал — стражу 30 кадров, рывок целиком
        // (RenderSystem::setFrameInterval); миру — обрезанный.
        frameInterval_ = std::max(dt, 0.f);
        if (dt > 0.1f) dt = 0.1f;
        if (dt < 0.f)  dt = 0.f;
        injectSticks(dt);
        menuNavTick(dt);

        // Время отсчитывается от старта приложения: секунды от
        // эпохи (~1.75e9) во float дают шаг дискретизации ~128 с,
        // из-за чего ломался цикл дня и ночи и анимация в шейдерах.
        f32 timeSec = std::chrono::duration<f32>(now - startTime).count();
        // Заметность ступеней лестницы снимает неподвижный мир: часы,
        // ветер, вода и жители стоят — иначе разница кадров была бы от
        // них, а не от графики (render::LadderLook).
        // Сцену заметности ставит игра: час, погода, место героя.
        if (render) {
            u32 lookScene = 0;
            if (render->takeLadderLookScene(lookScene)) applyLadderLookScene(lookScene);
        }
        if (render && render->ladderLookFrozen()) {
            dt = 0.f;
            timeSec = lookTimeSec_;
        } else {
            lookTimeSec_ = timeSec;
        }

        // Покадровая раскладка по этапам. Без неё «15 кадров в
        // секунду» ничего не говорит: узкое место может быть в
        // логике, в записи команд или в ожидании GPU, и лечится
        // оно в каждом случае по-разному.
        const auto tA = std::chrono::steady_clock::now();
        update(dt, timeSec);
        tickBootCover(dt);
        const auto tB = std::chrono::steady_clock::now();
        prepareFrame(timeSec, dt);
        const auto tC = std::chrono::steady_clock::now();

        const auto tC1 = std::chrono::steady_clock::now();
        const bool haveFrame = vk.beginFrame();
        const auto tC2 = std::chrono::steady_clock::now();
        if (!haveFrame) {
            // Цепочка устарела — обычно из-за поворота экрана.
            // Пересоздали её, значит обязаны заново перенести
            // размеры и угол в камеру и интерфейс.
            vk.onResize();
            applySurfaceGeometry();
        }
        // tC2..tC3 — запись команд, tC3..tD — отправка и показ.
        //
        // Держать их врозь пришлось после журнала с устройства:
        // «запись команд 10.5 мс» при шестидесяти трёх чанках и
        // 1884 индексах — это не запись. Число повторяло время
        // GPU (10.9 мс) кадр в кадр, а значит процессор стоял и
        // ждал GPU, и стоял он ВНУТРИ этого отрезка. Отрезок
        // накрывал и запись, и vkQueueSubmit с vkQueuePresentKHR,
        // то есть ровно те два места, где ожидание и живёт.
        auto tC3 = tC2;
        if (haveFrame) {
            if (render) render->render(vk);
            tC3 = std::chrono::steady_clock::now();
            vk.endFrame();
        }
        const auto tD = std::chrono::steady_clock::now();
        // Программный предел частоты: ждём до срока следующего
        // кадра. Отдельно от ожидания экрана — это разные причины.
        const f32 paceMs = pacer.wait();
        // tC1..tC2 — ожидание экрана, tC2..tD — запись команд.
        // Раньше и то и другое лежало в одном числе «рисование», а
        // это разные беды: первое означает, что мы упёрлись в
        // вертикальную синхронизацию или в GPU, второе — что
        // процессор не успевает записать кадр.

        auto ms = [](auto a, auto b) {
            return std::chrono::duration<f32, std::milli>(b - a).count();
        };
        dbg::Collector& dm = dbg::metrics();
        dm.add(dbg::FrameMs,   ms(tA, tD));
        dm.add(dbg::UpdateMs,  ms(tA, tB));
        dm.add(dbg::PrepareMs, ms(tB, tC));
        dm.add(dbg::WaitMs,    ms(tC1, tC2));
        dm.add(dbg::RecordMs,  ms(tC2, tC3));
        dm.add(dbg::SubmitMs,  ms(tC3, tD));
        dm.add(dbg::PaceMs,    paceMs);
        // Нет меток времени у GPU или их ещё не читали — замера нет
        // (N/A), а не ноль.
        if (vk.gpuTimingAvailable() && vk.lastGpuMs() > 0.f)
            dm.add(dbg::GpuMs, vk.lastGpuMs());
        // Развёртка ест ПОЛНОЕ время кадра: метка вокруг
        // командного буфера тайлеру не мешает, в отличие от
        // меток внутри прохода.
        if (render && render->passSweep().active() &&
            render->passSweep().tick(dt, vk.lastGpuMs())) {
            render->passSweep().report();
            // Замер сделан — держать игру открытой незачем, она
            // только греет телефон и портит следующий замер. Выход
            // идёт обычным путём, значит журнал по дороге попадает
            // в буфер обмена.
            if (cfg::settingsConst().exitAfterSweep) {
                LOGI("развёртка закончена — выходим");
                wantQuit = true;
            }
        }
        // Развёртка лестницы тикает в рендере (ей нужна догрузка мира) —
        // здесь только выход, когда таблица готова.
        if (render && render->takeLadderSweepDone() && cfg::settingsConst().exitAfterSweep) {
            LOGI("развёртка лестницы закончена — выходим");
            wantQuit = true;
        }
        // Снимки заметности — в каталог данных: глазами видно, что
        // меняет ступень и что кадр снят без интерфейса и в покое.
        if (render) {
            std::vector<u8> shot;
            u32 sw = 0, sh = 0;
            std::string name;
            if (render->takeLadderLookShot(shot, sw, sh, name)) {
                const std::string dir = internalDataPath + "/ladder_look";
                std::vector<u8> rgb((usize)sw * sh * 3);
                for (usize i = 0, n = (usize)sw * sh; i < n; ++i)
                    for (usize c = 0; c < 3; ++c) rgb[i * 3 + c] = shot[i * 4 + c];
                const std::string path = dir + "/" + name + ".png";
                if (!sys::makeDirs(dir.c_str()) || !::render::writePngFile(path.c_str(), rgb.data(), sw, sh))
                    LOGW("заметность лестницы: снимок %s не записан", path.c_str());
            }
            if (render->takeLadderLookDone() && cfg::settingsConst().exitAfterSweep) {
                LOGI("заметность лестницы снята — выходим");
                wantQuit = true;
            }
        }
        static_assert(vk::Context::GPU_PASSES == dbg::GpuPassLast - dbg::GpuPass0 + 1 &&
                      vk::Context::GPU_PASSES == dbg::DrawPassLast - dbg::DrawPass0 + 1,
                      "проходы сборщика — те же, что у vk::Context");
        // Проходы GPU — только когда метки по проходам включены
        // (gpu_pass_timing): без них нуль был бы не замером, а его
        // отсутствием.
        if (vk.passTiming() && vk.gpuTimingAvailable())
            for (u32 i = 0; i < vk::Context::GPU_PASSES; ++i)
                dm.add(dbg::GpuPass0 + i, vk.passMs((vk::Context::GpuPass)i));
        if (render) {
            for (u32 i = 0; i < vk::Context::GPU_PASSES; ++i)
                dm.add(dbg::DrawPass0 + i, (f32)render->stats().drawCalls[i]);
            dm.add(dbg::DrawCalls, (f32)render->stats().total());
        }

        // Окно сборщика: раз в секунду — состояния (очередь задач,
        // показанные кадры), снимок для окна отладки и сводка журнала.
        const f64 tNow = dbg::now();
        if (dm.due(tNow)) {
            sampleWindowStates(tNow);
            dm.tick(tNow);
            onMetricsWindow(now);
        }

        // Окно отладки: память — в фоне и только пока окно открыто;
        // строки — раз в окно сборщика и сразу при открытии.
        const bool debugOpen = ui && ui->debugWindowOpen();
        if (debugOpen) {
            sysSampler_.request(services_, tNow);
            if (!debugWasOpen_ || dm.snapshot().seq != debugFedSeq_) feedDebugWindow(tNow);
        }
        debugWasOpen_ = debugOpen;

        // Плашка вкладки «Графика»: та же оценка, тем же путём — память
        // в фоне, балл раз в окно сборщика и сразу при открытии.
        const bool scoreOpen = ui && ui->perfScoreWanted();
        if (scoreOpen) {
            sysSampler_.request(services_, tNow);
            if (!scoreWasOpen_ || dm.snapshot().seq != scoreFedSeq_) {
                dbg::GameState g;
                fillDebugState(g);
                const platform::SystemSampler::Sample sys = sysSampler_.latest();
                ui->setPerfScore(dbg::perfScore(dbg::Inputs{ dm.snapshot(), sys, g, tNow }));
                scoreFedSeq_ = dm.snapshot().seq;
            }
        }
        scoreWasOpen_ = scoreOpen;
    }

    // ---- Окно отладки ----
    platform::SystemSampler sysSampler_;
    platform::DeviceInfo deviceInfo_;
    bool deviceInfoRead_ = false;
    bool debugWasOpen_ = false;
    u64  debugFedSeq_ = 0;
    bool scoreWasOpen_ = false;
    u64  scoreFedSeq_ = 0;
    std::string gpuName_, gpuApi_;

    /// Строки окна отладки из снимка сборщика, памяти и состояния игры.
    /// Зовётся раз в секунду и только при открытом окне: обход реестра
    /// и очередей мира — не каждый кадр.
    void feedDebugWindow(f64 t) {
        dbg::GameState g;
        fillDebugState(g);
        const platform::SystemSampler::Sample sys = sysSampler_.latest();
        const dbg::Inputs in{ dbg::metrics().snapshot(), sys, g, t };
        std::array<dbg::Page, dbg::TAB_COUNT> pages{};
        for (u32 i = 0; i < dbg::TAB_COUNT; ++i) pages[i] = dbg::buildPage((dbg::Tab)i, in);
        ui->setDebugReport(dbg::buildHeader(in), dbg::perfScore(in), std::move(pages));
        debugFedSeq_ = dbg::metrics().snapshot().seq;
    }

    void fillDebugState(dbg::GameState& g) {
#ifdef VOXEL_BUILD_SHA
        g.build = VOXEL_BUILD_SHA;
#endif
#ifdef NDEBUG
        g.buildType = "release";
#else
        g.buildType = "debug";
#endif
        if (!deviceInfoRead_) {
            deviceInfo_ = services_.deviceInfo();
            deviceInfoRead_ = true;
        }
        g.device = deviceInfo_;
        if (gpuName_.empty() && vk.physicalDevice() != VK_NULL_HANDLE) {
            VkPhysicalDeviceProperties props{};
            vkGetPhysicalDeviceProperties(vk.physicalDevice(), &props);
            gpuName_ = props.deviceName;
            char api[48];
            std::snprintf(api, sizeof(api), "Vulkan %u.%u.%u",
                          VK_API_VERSION_MAJOR(props.apiVersion),
                          VK_API_VERSION_MINOR(props.apiVersion),
                          VK_API_VERSION_PATCH(props.apiVersion));
            gpuApi_ = api;
        }
        g.gpu = gpuName_;
        g.api = gpuApi_;
        g.present = vk.lastPresentName();
        g.swapImages = vk.swapchainImageCount();
        g.workers = jobs::gJobs.workerCount();
        g.gpuTiming = vk.gpuTimingAvailable();
        g.passTiming = vk.passTiming();
        const dbg::Stat& fps = dbg::metrics().snapshot()[dbg::PresentFps];
        if (fps.seen()) g.presentedFps = fps.last;
        // Цель оценки — цель частоты кадров (config::framePacing).
        g.targetFps = pacing_.targetFps;

        if (render) {
            g.drawnChunks = render->drawnChunks();
            g.consideredChunks = render->consideredChunks();
            g.culledChunks = render->culledChunks();
            g.emptyChunks = render->emptyChunks();
            g.waitingChunks = render->waitingChunks();
            g.drawnVertices = render->drawnVertices();
            g.drawnIndices = render->drawnIndices();
            g.mobInstances = entityLayer_.mobInstances();
            g.npcInstances = entityLayer_.npcInstances();
            g.itemInstances = entityLayer_.itemInstances();
            g.projInstances = entityLayer_.projInstances();
            const auto& gs = render->graphicsState();
            g.sceneW = gs.sceneExtent.width;  g.sceneH = gs.sceneExtent.height;
            g.screenW = gs.screenExtent.width; g.screenH = gs.screenExtent.height;
            g.scalePct = gs.scalePct;
            g.samples = gs.samples;
            g.shadowCascades = gs.shadowCascades;
            g.lights = gs.lights;
            const auto& gr = cfg::settingsConst().graphics;
            g.preset = cfg::toKey(gr.preset);
            // Автонастройка — сколько ступеней из скольких снято.
            if (gr.autoTune)
                g.preset += "/tune " + std::to_string(gs.tuneDepth) + "/" + std::to_string(gs.tuneSteps);
            // Страж 30 кадров (Р15) — при любом положении автонастройки.
            if (gs.floorDepth > 0)
                g.preset += "/floor " + std::to_string(gs.floorDepth);
            g.viewDistance = render->effectiveGraphics().viewDistance;
        }
        if (ui) g.uiVertices = ui->lastVertices();

        g.inWorld = world && player && !ui->atMainMenu;
        if (!g.inWorld) return;
        const glm::vec3 p = player->controller.state().position;
        g.posX = p.x; g.posY = p.y; g.posZ = p.z;
        auto chunkOf = [](f32 v) {
            const i32 b = (i32)std::floor(v);
            return b >= 0 ? b / world::CHUNK_SIZE : -((-b - 1) / world::CHUNK_SIZE) - 1;
        };
        g.chunkX = chunkOf(p.x); g.chunkY = chunkOf(p.y); g.chunkZ = chunkOf(p.z);
        g.seed = worldSeed;
        const world::BiomeId b = world->generator().biomeAt((i32)std::floor(p.x), (i32)std::floor(p.z));
        g.biome = world->generator().field().def(b).name;
        g.timeOfDay = dayCycle.timeOfDay();
        g.day = dayCycle.day();
        g.sky = world::skyName(weather.sky());
        g.precip = weather.precip();
        g.tickHz = simClock_.step() > 0.f ? 1.f / simClock_.step() : 0.f;
        g.worldSeconds = dayCycle.worldSeconds();
        const world::VoxelWorld::QueueStats q = world->queueStats();
        g.loadedChunks = q.loaded;
        g.generatedChunks = q.generated;
        g.queueGenerating = q.generating;
        g.queueMeshing = q.meshing;
        g.readyMeshes = q.readyMeshes;
        g.worldBytes = (i64)world->residentBytes();
        g.worldBudget = (i64)world->memoryBudget();

        g.entities = (u32)registry.aliveCount();
        g.mobs = (u32)registry.pool<mobs::MobTag>().size();
        g.npcs = (u32)registry.pool<npc::NpcTag>().size();
        g.items = (u32)registry.pool<items::ItemPickup>().size();
        g.projectiles = (u32)registry.pool<combat::Projectile>().size();

        const ecs::Entity self = player->entity();
        if (const auto* pr = registry.get<progression::Progression>(self)) g.level = (i32)pr->level;
        const ui::HudResources hr = ui::readHudResources(registry, self);
        g.hp = hr.hpCurrent; g.hpMax = hr.hpMax;
        g.stamina = hr.spCurrent; g.staminaMax = hr.spMax;
        g.mana = hr.mpCurrent; g.manaMax = hr.mpMax;
        g.resonance = player->resonance.value; g.resonanceMax = player->resonance.maxValue;
        if (player->equipped.weaponId != 0) {
            char w[32];
            std::snprintf(w, sizeof(w), "id %u, wear %u",
                          (unsigned)player->equipped.weaponId, (unsigned)player->equipped.wear);
            g.weapon = w;
        } else {
            g.weapon = "none";
        }
        if (ui && ui->target.name && *ui->target.name && ui->target.alpha > 0.f) g.target = ui->target.name;
        if (const auto* st = registry.get<combat::StatusEffects>(self)) {
            g.statusEffects = (st->burnTime > 0.f) + (st->slowTime > 0.f) +
                              (st->stunTime > 0.f) + (st->poisonTime > 0.f);
        }
        if (home_.valid) g.saveSlot = (i32)home_.slot;
    }

    /// «Copy logs» окна отладки: файл журнала целиком (начало и хвост,
    /// если велик), без файла — кольцо в памяти.
    void copyLogsToClipboard() {
        std::vector<crash::LogEntry> lines;
        crash::recentLog().copySince(0, lines);
        const std::string text = sys::logClipboardText(crash::logPath(), lines);
        const bool ok = !text.empty() && services_.copyToClipboard(text.c_str());
        if (ui) ui->noteLogsCopied(ok);
        LOGI("окно отладки: журнал в буфер обмена — %s, %zu байт", ok ? "да" : "нет", text.size());
    }

    /// Состояния, которые не идут потоком, — раз в окно сборщика:
    /// очередь и пропускная способность планировщика, показанные кадры.
    void sampleWindowStates(f64 t) {
        dbg::Collector& dm = dbg::metrics();
        const u64 done = jobs::gJobs.jobsDone();
        const u64 busy = jobs::gJobs.busyNanos();
        const u64 presented = vk.framesPresented();
        dm.addAt(dbg::JobQueue, (f32)jobs::gJobs.queued(), t);
        if (jobSampleAt_ >= 0.0 && t > jobSampleAt_) {
            const f64 span = t - jobSampleAt_;
            dm.addAt(dbg::JobsPerSec, (f32)((f64)(done - jobDoneAt_) / span), t);
            const u32 workers = jobs::gJobs.workerCount();
            if (workers > 0)
                dm.addAt(dbg::JobBusyPct,
                         (f32)(100.0 * (f64)(busy - jobBusyAt_) / (span * 1e9 * (f64)workers)), t);
            dm.addAt(dbg::PresentFps, (f32)((f64)(presented - presentedAt_) / span), t);
        }
        jobSampleAt_ = t;
        jobDoneAt_ = done;
        jobBusyAt_ = busy;
        presentedAt_ = presented;
    }

    /// Окно сборщика закрыто: слить его в сводку журнала и, если
    /// пора, напечатать её.
    void onMetricsWindow(std::chrono::steady_clock::time_point now) {
        static constexpr u32 LOGGED[] = {
            dbg::UpdateMs, dbg::PrepareMs, dbg::WaitMs, dbg::RecordMs, dbg::SubmitMs,
            dbg::PaceMs, dbg::GpuMs, dbg::TicksPerFrame,
            dbg::GpuPass0, dbg::GpuPass0 + 1, dbg::GpuPass0 + 2, dbg::GpuPass0 + 3,
            dbg::GpuPass0 + 4, dbg::GpuPass0 + 5,
            dbg::DrawPass0, dbg::DrawPass0 + 1, dbg::DrawPass0 + 2, dbg::DrawPass0 + 3,
            dbg::DrawPass0 + 4, dbg::DrawPass0 + 5,
            dbg::SimTickMs, dbg::SimPlayerMs, dbg::SimMobsMs, dbg::SimNpcsMs,
            dbg::SimHazardsMs, dbg::SimItemsMs, dbg::SimCombatMs, dbg::SimProgressMs,
            dbg::SimWorldMs,
        };
        for (u32 id : LOGGED) statAcc_[id].merge(dbg::metrics().lastWindow(id));
        ++statWindows_;

        // Сводка раз в три окна. Без неё «чёрный экран» не отличить от
        // «кадры идут, но в них нечего показать»: по числу показанных
        // кадров, положению камеры и числу нарисованных чанков видно,
        // какая именно это беда. Первые отчёты — каждое окно:
        // приложение могут свернуть через пару секунд, и редкая
        // сводка ничего не успеет сказать.
        if (statWindows_ < (statReports < 10 ? 1u : 3u)) return;
        auto avg = [&](u32 id) { return (double)statAcc_[id].stat(1.0).avg; };
        const f32 statSec = std::chrono::duration<f32>(now - statWall).count();
        {
            ++statReports;
            const u64 presented = vk.framesPresented();
            const f32 fps = (f32)(presented - lastPresented) / statSec;
            lastPresented = presented;
            statWall = now;
            const glm::vec3 cam = render ? render->camera().position()
                                             : glm::vec3(0.f);
            LOGI("кадры: показано %llu (%.1f/с), показ: %s, цепочка %llu | камера %.1f %.1f %.1f "
                 "| чанки: загружено %zu, нарисовано %u, индексов %u, "
                 "дыр %u (ждут меша %u) "
                 "| мобы %u, NPC %u, предметы %u, снаряды %u (из них осадки %u, осколки %u) "
                 "| интерфейс: вершин %u, нарисовано %u, экран %d "
                 "| тактов на кадр %.2f "
                 "| мс: логика %.1f, подготовка %.1f, рисование %.1f "
                 "(ожидание экрана %.1f, запись команд %.1f, "
                 "отправка и показ %.1f, GPU %s%.1f)",
                 (unsigned long long)presented, (double)fps,
                 vk.lastPresentName(),
                 (unsigned long long)vk.swapchainRebuilds(),
                 (double)cam.x, (double)cam.y, (double)cam.z,
                 world ? world->loadedChunks() : (usize)0,
                 render ? render->drawnChunks() : 0u,
                 render ? render->drawnIndices() : 0u,
                 render ? render->emptyChunks() : 0u,
                 render ? render->waitingChunks() : 0u,
                 render ? entityLayer_.mobInstances() : 0u,
                 render ? entityLayer_.npcInstances() : 0u,
                 // Выпавшие предметы и снаряды в сводке не
                 // печатались вовсе. А это кубы 0.35 блока,
                 // которые рисуются поверх уже готового ландшафта:
                 // по картинке сотня таких кубиков неотличима от
                 // артефакта рендера, по числу — сразу видна.
                 render ? entityLayer_.itemInstances() : 0u,
                 // Снаряды здесь — весь поток свечения: заклинания и
                 // вспышки ударов, но ещё осколки и осадки. В журнале
                 // с Redmi Note 13 в меню стояло «снаряды 1049» — это
                 // был дождь, и без разбивки число читалось как беда.
                 render ? entityLayer_.projInstances() : 0u,
                 render ? entityLayer_.precipInstances() : 0u,
                 render ? entityLayer_.particleInstances() : 0u,
                 ui ? ui->lastVertices() : 0u,
                 ui ? ui->lastDrawn() : 0u,
                 ui ? (int)ui->screen : -1,
                 avg(dbg::TicksPerFrame),
                 avg(dbg::UpdateMs), avg(dbg::PrepareMs),
                 // Рисование — ожидание экрана, запись и показ: средние
                 // за одни и те же кадры складываются.
                 avg(dbg::WaitMs) + avg(dbg::RecordMs) + avg(dbg::SubmitMs),
                 avg(dbg::WaitMs), avg(dbg::RecordMs),
                 avg(dbg::SubmitMs),
                 vk.gpuTimingAvailable() ? "" : "нет:",
                 avg(dbg::GpuMs));
            // Такт по системам — когда такты были (в меню и ролике их
            // нет). «Логика» строкой выше — это такты кадра и то, что
            // идёт кадром, и сама по себе не говорит, кто её съел: в
            // журнале с Redmi Note 13 она росла с 0,3 до 5 мс на такт
            // за первые полминуты игры и дальше не падала, а чья это
            // доля — по журналу было не узнать. Среднее за такт.
            if (statAcc_[dbg::SimTickMs].stat(1.0).count > 0) {
                // Логика вне тактов — разность средних, и она верна, только
                // когда каждый кадр окна дошёл до тактов: в меню и ролике
                // update() выходит раньше, UpdateMs пишется, а TicksPerFrame
                // — нет, и в окне перехода меню ↔ игра разность занижена
                // вплоть до нуля. Там — прочерк, а не неверное число.
                const dbg::Stat tk = statAcc_[dbg::TicksPerFrame].stat(1.0);
                const dbg::Stat up = statAcc_[dbg::UpdateMs].stat(1.0);
                char rest[96] = "— (в окне есть кадры без тактов)";
                if (tk.count == up.count) {
                    const double perFrame = avg(dbg::UpdateMs) -
                                            avg(dbg::TicksPerFrame) * avg(dbg::SimTickMs);
                    std::snprintf(rest, sizeof(rest), "%.1f мс на кадр",
                                  perFrame > 0.0 ? perFrame : 0.0);
                }
                LOGI("такт (мс): весь %.2f | игрок %.2f, мобы %.2f, жители %.2f, "
                     "ловушки %.2f, предметы %.2f, бой %.2f, развитие %.2f, мир %.2f "
                     "| логика вне тактов %s",
                     avg(dbg::SimTickMs), avg(dbg::SimPlayerMs), avg(dbg::SimMobsMs),
                     avg(dbg::SimNpcsMs), avg(dbg::SimHazardsMs), avg(dbg::SimItemsMs),
                     avg(dbg::SimCombatMs), avg(dbg::SimProgressMs), avg(dbg::SimWorldMs),
                     rest);
            }
            // Раскладка кадра по проходам. Отдельной строкой, а не
            // в общей: в одну она не влезает, а читают её тогда,
            // когда общая уже сказала «GPU занят» и остался вопрос
            // «чем именно».
            //
            // Мобильный GPU плиточный, и метка ВНУТРИ прохода
            // рендера показывает, когда GPU дошёл до этой точки в
            // потоке команд, а не сколько он красил именно этот
            // проход: фрагментная работа всех проходов перемешана
            // по плиткам. Поэтому числа годятся как порядок
            // величин и как сдвиг между сборками, но цену прохода
            // меряют вычитанием — render_passes в settings.cfg
            // выключает проход, и разность полного времени кадра
            // и есть его цена.
            //
            // Меток по проходам по умолчанию нет (gpu_pass_timing), и
            // тогда времени у проходов нет вовсе — печатаются только
            // команды. Раньше на его месте стоял «0.00»: в журнале с
            // Redmi Note 13 каждый проход «стоил» ноль при GPU 12 мс,
            // и отсутствие замера читалось как замер.
            {
                const bool passTimed = vk.passTiming() && vk.gpuTimingAvailable();
                char buf[512];
                int off = std::snprintf(buf, sizeof(buf), passTimed
                    ? "проходы GPU (мс / команд): "
                    : "проходы GPU (команд; время по проходам не меряется — gpu_pass_timing): ");
                for (u32 i = 0; i < vk::Context::GPU_PASSES && off > 0 &&
                                off < (int)sizeof(buf); ++i) {
                    const char* name = vk::Context::passName((vk::Context::GpuPass)i);
                    const unsigned draws = (unsigned)(avg(dbg::DrawPass0 + i) + 0.5);
                    off += passTimed
                        ? std::snprintf(buf + off, sizeof(buf) - (usize)off, "%s %.2f/%u  ",
                                        name, avg(dbg::GpuPass0 + i), draws)
                        : std::snprintf(buf + off, sizeof(buf) - (usize)off, "%s %u  ",
                                        name, draws);
                }
                LOGI("%s| чанки: рассмотрено %u, отсечено %u, "
                     "нарисовано %u, вершин %u, маска проходов 0x%02X",
                     buf,
                     render ? render->consideredChunks() : 0u,
                     render ? render->culledChunks() : 0u,
                     render ? render->drawnChunks() : 0u,
                     render ? render->drawnVertices() : 0u,
                     (unsigned)cfg::settingsConst().renderPasses);
            }
            // Настройки графики и то, во что они обошлись в этом
            // кадре. Без этой строки замер на устройстве нельзя
            // сопоставить с настройками: «20 мс» при MSAA 4x и
            // трёх каскадах теней и при Low — разные истории.
            if (render) {
                // Действующие настройки — с автонастройкой: ими и
                // нарисован кадр.
                const auto& g  = render->effectiveGraphics();
                const auto& gs = render->graphicsState();
                LOGI("графика: пресет %s%s | угол %.0f° | сцена %ux%u (%u%%) на экране %ux%u, "
                     "%s%s | сглаживание %s, отсчётов %u | тени %s: каскадов %u, карта %u, "
                     "чанков %u, растений %u, существ и вещей %u | свет %u | растительность %s, живая вода %s, небо %s, "
                     "частицы %s, углы %s, существа %s, детали %s до %d м | синхронизация %s, цель %.0f "
                     "кадров, ожидание предела %.1f мс | дальность %d | пересборок конвейеров %u",
                     cfg::toKey(g.preset),
                     (std::string(g.autoTune ? ", автонастройка " + std::to_string(gs.tuneDepth) + "/" +
                                                   std::to_string(gs.tuneSteps) : "") +
                      (gs.floorDepth ? ", страж 30 кадров " + std::to_string(gs.floorDepth) : "")).c_str(),
                     (double)g.fov,
                     gs.sceneExtent.width, gs.sceneExtent.height, gs.scalePct,
                     gs.screenExtent.width, gs.screenExtent.height,
                     gs.offscreen ? "своя картинка" : "прямо в кадр",
                     g.dynamicRes != cfg::DynamicResolution::Off ? ", динамическое" : "",
                     cfg::toKey(g.antiAliasing), gs.samples,
                     cfg::toKey(g.shadows), gs.shadowCascades, gs.shadowMapSize,
                     gs.shadowChunks, gs.shadowFlora, gs.shadowModels, gs.lights,
                     cfg::toKey(g.vegetation), g.liveWater() ? "вкл" : "выкл", cfg::toKey(g.sky),
                     cfg::toKey(g.particles), cfg::toKey(g.ao),
                     cfg::toKey(g.entityDistance), cfg::toKey(g.objectDetailNow()), g.lodDistance,
                     g.vsync ? "вкл" : "выкл", (double)pacing_.targetFps, avg(dbg::PaceMs),
                     g.viewDistance, gs.pipelineRebuilds);
            }

            for (u32 id : LOGGED) statAcc_[id] = dbg::Accum{};
            statWindows_ = 0;
        }
    }
};

#if defined(__ANDROID__)
// ============================================================
// Ответ системного выбора файла из MainActivity (Java).
//
// Имя собирается по правилам JNI из пакета и класса игры: любая правка
// имени класса в Java обязана прийти и сюда, иначе метод не свяжется и
// игра упадёт при первом же выборе файла. Потому обёртка и живёт в
// игре: класс активности — её, а движок принимает только путь
// (sys::onFilePicked).
// ============================================================
extern "C" JNIEXPORT void JNICALL
Java_com_dpsmpx_galdhold_MainActivity_nativeWorldPicked(JNIEnv* env, jclass, jstring path) {
    if (!path) {
        sys::onFilePicked(nullptr);
        return;
    }
    // Строку не отдали (нехватка памяти) — как отмена: ожидание
    // выбора обязано кончиться в любом случае.
    const char* chars = env->GetStringUTFChars(path, nullptr);
    sys::onFilePicked(chars);
    if (chars) env->ReleaseStringUTFChars(path, chars);
}

// ============================================================
// Точка входа. Вызывается из android_native_app_glue (код на C),
// поэтому имя не должно искажаться C++-манглингом. Цикл событий и
// кадров — у платформы (platform::runAndroid), игра — Engine.
// ============================================================
extern "C" void android_main(android_app* app) {
    // Первым делом — журнал: всё, что случится раньше, увидеть нельзя.
    crash::init("Galdhold",
                app->activity ? app->activity->internalDataPath : nullptr, BUILD_STAMP,
                BUILD_VERSION);

    LOGI("================================================");
    LOGI(" Galdhold: android_main (Phase 1-15)");
#ifdef VOXEL_BUILD_SHA
    LOGI(" сборка: %s", VOXEL_BUILD_SHA);
    LOGI(" версия: %s", BUILD_VERSION);
#endif
    LOGI("================================================");
    if (crash::logPath()[0]) LOGI("журнал: %s", crash::logPath());


    // Содержимое игры — до первого мира: движок знает только воздух.
    // Файлы контента лежат в APK, их читают через менеджер ассетов.
    platform::AndroidPlatform platform;
    platform.assets.reset(app->activity ? app->activity->assetManager : nullptr);
    content::registerAll(platform.assets);

    Engine eng(platform.host());
    platform::runAndroid(app, platform, eng);
}

#else

// ============================================================
// Без окна: кадры игры на поверхности без экрана (lavapipe в
// hostcheck). Главное меню с миром под ним — тот же кадр, что на
// телефоне: сцена в свою картинку, сведение, существа, интерфейс.
// Ответ — сколько ошибок назвал слой проверки Vulkan; журнал для
// этого не нужен, его может выключить настройка.
// ============================================================
static int runWithoutWindow(const std::vector<std::string>& assets,
                            const std::string& data, u32 frames, u32 loseDeviceAt,
                            bool settingsSweep) {
    sys::makeDir(data.c_str());   // есть — не беда
    platform::HeadlessPlatform platform(assets, data, 1280, 720);
    crash::init("Galdhold", data.c_str(), BUILD_STAMP, BUILD_VERSION);
    LOGI("Galdhold без окна: %u кадров, данные: %s", frames, data.c_str());
    content::registerAll(platform.assets);

    Engine eng(platform.host());
#ifdef VOXEL_TEST_HOOKS
    eng.loseDeviceAtFrame = loseDeviceAt;
    eng.settingsSweep = settingsSweep;
#else
    (void)loseDeviceAt;
    (void)settingsSweep;
#endif
    const u32 played = platform::runHeadless(platform, eng, frames);
    const u32 errors = vk::validationErrorCount();
    std::printf("без окна: кадров %u из %u, ошибок слоя проверки %u%s%s\n",
                played, frames, errors, errors ? ", первая: " : "",
                errors ? vk::firstValidationError() : "");
    if (errors) return 3;
    // Развёртка с выходом по завершении кончает прогон раньше срока — и
    // это штатный конец; без развёртки exit_after_sweep раньше срока не
    // выводит. Ключ развёртки лестницы к этому месту уже снят, поэтому
    // смотрим только на выход. Итог развёртки — в журнале.
    bool sweepExit = cfg::settingsConst().exitAfterSweep;
#ifdef VOXEL_TEST_HOOKS
    // Развёртка настроек кончается сама — и это тоже штатный конец.
    sweepExit = sweepExit || eng.settingsSweepDone;
#endif
    return (played == frames || (sweepExit && played > 0)) ? 0 : 4;
}

// ============================================================
// Точка входа на компьютере (SDL3): Linux — рабочий инструмент,
// Windows — продукт (решение Р2). Первый довод — каталог ассетов с
// шейдерами; без него — assets рядом с программой (архив
// tools/windows/build.sh), а нет его — build/desktop/assets
// (tools/desktop/run.sh).
//
//   galdhold [ассеты]                         — окно SDL3
//   galdhold --headless N --assets КАТАЛОГ… --data КАТАЛОГ
//                                             — N кадров без окна
//   … --lose-device-at K                      — только в сборке без
//                                               окна для проверок
//                                               (VOXEL_TEST_HOOKS):
//                                               потеря устройства
//                                               каждые K кадров
//   … --settings-sweep                        — там же: развёртка
//                                               настроек (ROADMAP 4.2)
// ============================================================
int main(int argc, char** argv) {
    u32 headless = 0;
    u32 loseDeviceAt = 0;
    bool settingsSweep = false;
    std::vector<std::string> assetDirs;
    std::string dataDir = "build/headless-data";
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless") == 0 && i + 1 < argc)
            headless = (u32)std::max(1, std::atoi(argv[++i]));
        else if (std::strcmp(argv[i], "--assets") == 0 && i + 1 < argc)
            assetDirs.push_back(argv[++i]);
        else if (std::strcmp(argv[i], "--data") == 0 && i + 1 < argc)
            dataDir = argv[++i];
#ifdef VOXEL_TEST_HOOKS
        else if (std::strcmp(argv[i], "--lose-device-at") == 0 && i + 1 < argc)
            loseDeviceAt = (u32)std::max(1, std::atoi(argv[++i]));
        else if (std::strcmp(argv[i], "--settings-sweep") == 0)
            settingsSweep = true;
#endif
        else
            assetDirs.push_back(argv[i]);
    }
    if (assetDirs.empty()) {
#if !defined(VOXEL_NO_SDL)
        const std::string dir = platform::programDir();
        if (!dir.empty() && sys::isDir((dir + "/assets").c_str()))
            assetDirs.push_back(dir + "/assets");
#endif
        if (assetDirs.empty()) assetDirs.push_back("build/desktop/assets");
    }
    if (headless) return runWithoutWindow(assetDirs, dataDir, headless, loseDeviceAt, settingsSweep);

#if defined(VOXEL_NO_SDL)
    std::fprintf(stderr, "собрано без SDL3: только --headless N\n");
    return 2;
#else
    const std::string& assetsDir = assetDirs.front();
    // Файл-замок в каталоге данных: одна копия игры (sys::holdExclusive).
    // В облако Steam его класть незачем.
    constexpr const char* INSTANCE_LOCK = "instance.lock";
    platform::SdlPlatform platform({ assetsDir });
    if (!platform.init("Galdhold", 1280, 720, "", "Galdhold", INSTANCE_LOCK)) {
        if (platform.alreadyRunning()) {
            // Вторая копия: две писали бы одни настройки и сохранения
            // (Н15). Окна у неё нет — словами, на языке игрока, и выход.
            const std::string data = platform.services.dataDir();
            crash::init("Galdhold", nullptr, BUILD_STAMP, BUILD_VERSION);   // журнал первой копии не трогаем
            cfg::settings().load(data + "/settings.cfg");
            cfg::L().setLanguage(cfg::settingsConst().language);
            platform.services.showFatalError("Galdhold", cfg::T(cfg::StrKey::Start_AlreadyRunning));
            return 0;
        }
        if (!platform.vulkanMissing()) return 1;
        // Vulkan для окна нет — окна игры не будет. Каталог данных
        // уже известен: туда журнал, оттуда — язык игрока.
        const std::string data = platform.services.dataDir();
        crash::init("Galdhold", data.c_str(), BUILD_STAMP, BUILD_VERSION);
        LOGI(" Galdhold: компьютер (SDL3), сборка %s", crash::build());
        LOGE("Vulkan: недоступен — игра не запустится");
        cfg::settings().load(data + "/settings.cfg");
        crash::setEnabled(cfg::settingsConst().logEnabled);
        cfg::L().setLanguage(cfg::settingsConst().language);
        tellNoVulkan(platform.services);
        return 1;
    }

    // Журнал — в каталог данных, как на телефоне.
    const std::string data = platform.services.dataDir();
    crash::init("Galdhold", data.c_str(), BUILD_STAMP, BUILD_VERSION);
    LOGI("================================================");
    LOGI(" Galdhold: компьютер (SDL3)");
#ifdef VOXEL_BUILD_SHA
    LOGI(" сборка: %s", VOXEL_BUILD_SHA);
    LOGI(" версия: %s", BUILD_VERSION);
#endif
    LOGI(" ассеты: %s, данные: %s", assetsDir.c_str(), data.c_str());
    LOGI("================================================");

    // Содержимое игры — до первого мира: движок знает только воздух.
    // Файлы контента tools/desktop/run.sh кладёт в тот же каталог
    // ассетов, что и шейдеры, — как в APK.
    content::registerAll(platform.assets);

    Engine eng(platform.host());
    platform::runSdl(platform, eng);
    return 0;
#endif
}

#endif
