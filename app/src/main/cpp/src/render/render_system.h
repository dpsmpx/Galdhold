/**
 * @file render_system.h
 * @brief Рендер: меширование чанков, отсечение, инстансинг, камера.
 */
#pragma once
#include "../core/types.h"
#include "../vk/vk_context.h"
#include "../vk/vk_descriptors.h"
#include "../vk/vk_pipeline.h"
#include "../vk/vk_shader.h"
#include "../vk/vk_texture.h"
#include "../vk/vk_buffer.h"
#include "../ecs/registry.h"
#include "../world/voxel_world.h"
#include "camera.h"
#include "lights.h"
#include "ladder_look.h"
#include "ladder_sweep.h"
#include "pass_sweep.h"
#include "chunk_renderer.h"
#include "skybox.h"
#include "block_outline.h"
#include "scene_layer.h"
#include "flora_renderer.h"
#include "shadow_map.h"
#include "shadow_cascades.h"
#include "composite.h"
#include "frame_budget.h"
#include "../config/engine_settings.h"
#include "../platform/assets.h"
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace render {

/// Кадр движка: ландшафт, растения, небо, вода, контур блока, тени,
/// сведение. Что ещё стоит в мире, рисует слой потребителя
/// (SceneLayer), а интерфейс — его же рисовальщик поверх всего
/// (setOverlay).
class RenderSystem {
public:
    /// `settings` — настройки графики и отладки кадра; рендер их читает,
    /// а автонастройка пишет в них глубину снижения (takeTuneChange
    /// скажет, что их пора сохранить). Рисует рендер не выбранными, а
    /// действующими настройками — выбранными со снижением
    /// (effectiveGraphics). `layer` — слой потребителя, может не быть.
    bool init(vk::Context& ctx, const platform::Assets* mgr,
              config::EngineSettings& settings, SceneLayer* layer = nullptr);
    void shutdown();

    /// Настоящий интервал показанного кадра, секунд, — до prepareFrame.
    /// Игра обрезает dt для мира (рывок не должен телепортировать), а
    /// стражу 30 кадров рывок нужен целиком (AutoTune::SHARE_DOWN). Не
    /// задан — страж берёт dt кадра.
    void setFrameInterval(f32 seconds) { frameInterval_ = seconds; }

    /// alpha — доля между тактами симуляции: слой рисует свои модели
    /// между прошлым и текущим тактом (ecs/interpolation.h). 1 —
    /// положения последнего такта; так рисуется всё, что живёт не
    /// тактами (ролик, стенды).
    void prepareFrame(vk::Context& ctx,
                      world::VoxelWorld& world,
                      ecs::Registry& registry,
                      f32 timeSec, f32 dt, f32 alpha = 1.f);

    void render(vk::Context& ctx);

    /// Рамка под прицелом на этот кадр (outlineStyle — её вид). Что
    /// обводить, решает потребитель: у дерева — весь ствол, у факела —
    /// его модель. Зовётся ДО prepareFrame.
    void setOutline(const OutlineTarget& o) { outline_ = o; }

    /// Источники света, которые знает только потребитель: факел в
    /// руке, огонь. Блоки-светильники мира рендер находит сам.
    /// Зовётся ДО prepareFrame.
    void setTransientLights(const PointLight* lights, u32 count) {
        transientLights_.assign(lights, lights + count);
    }

    /// Рисовальщик поверх кадра — интерфейс. Зовётся последним, в
    /// родном разрешении; возвращает число вызовов рисования.
    void setOverlay(std::function<u32(vk::Context&)> overlay) { overlay_ = std::move(overlay); }

    void forgetChunk(world::ChunkCoord coord) {
        chunkRenderer_.forgetChunk(coord);
    }

    /// Забыть найденные светильники: следующий кадр переберёт мир
    /// заново. Список обновляется по таймеру, и без этого факел,
    /// поставленный чужой рукой (ролик презентации), загорался бы с
    /// опозданием, а при смене мира светили бы факелы прежнего.
    void invalidateLights() { lights_.clear(); }

    Camera& camera() { return camera_; }

    /// Источники света вокруг игрока. Спрашивают проверки: «светит ли
    /// факел» иначе можно узнать только глазами на устройстве.
    const LightField& lights() const { return lights_; }

    /// Счётчики кадра по проходам. Время GPU лежит не здесь, а в
    /// vk::Context (метки ставит сам GPU); тут — то, что знает
    /// процессор: сколько команд рисования он записал.
    struct FrameStats {
        u32 drawCalls[vk::Context::GPU_PASSES] = {};
        u32 total() const {
            u32 n = 0;
            for (u32 d : drawCalls) n += d;
            return n;
        }
    };
    const FrameStats& stats() const { return stats_; }

    /// Развёртка по проходам: выключает их по одному и печатает
    /// таблицу цен. Кормится временем GPU из главного цикла.
    PassSweep& passSweep() { return passSweep_; }
    /// Развёртка лестницы графики: кадр на каждой ступени лестницы
    /// выбранной графики и итог — нет ли ступени, после которой кадр
    /// дороже. Начинается со следующего кадра (лестница строится по
    /// настройкам этого кадра); автонастройка и страж на это время
    /// молчат.
    void startLadderSweep() { ladderSweepPending_ = true; }
    const LadderSweep& ladderSweep() const { return ladderSweep_; }
    /// Развёртка лестницы закончилась в этом кадре — таблица в журнале.
    bool takeLadderSweepDone() { const bool d = ladderSweepDone_; ladderSweepDone_ = false; return d; }
    /// Заметность ступеней лестницы (render::LadderLook) в `scenes`
    /// сценах: начинается со следующего кадра. Сцену ставит игра
    /// (takeLadderLookScene), мир на время снимков стоит — это делает
    /// главный цикл по ladderLookFrozen(), — интерфейс не рисуется.
    void startLadderLook(u32 scenes) { lookPending_ = true; lookScenes_ = scenes; }
    const LadderLook& ladderLook() const { return look_; }
    bool ladderLookFrozen() const { return look_.worldFrozen(); }
    /// Началась сцена `scene` — её ставит игра; true один раз.
    bool takeLadderLookScene(u32& scene) {
        if (!look_.active() || !look_.takeSceneStart()) return false;
        scene = look_.scene();
        return true;
    }
    /// Заметность снята в этом кадре — таблица в журнале.
    bool takeLadderLookDone() { const bool d = lookDone_; lookDone_ = false; return d; }
    /// Снимок, сделанный в этом кадре, — забрать (RGBA, строки сверху
    /// вниз): главный цикл пишет его в каталог данных.
    bool takeLadderLookShot(std::vector<u8>& rgba, u32& w, u32& h, std::string& name) {
        if (lookShot_.empty()) return false;
        rgba.swap(lookShot_);
        lookShot_.clear();
        w = lookShotW_;
        h = lookShotH_;
        name = lookShotName_;
        return true;
    }
    /// Номер картинки сцены, на которую смотрит сведение (0 — ни на
    /// какую). Проверки сверяют его с vk::SceneTarget::generation.
    u64 compositeSceneGeneration() const { return compositeSceneGen_; }

    u32 drawnChunks()   const { return chunkRenderer_.lastDrawnChunks(); }
    u32 consideredChunks() const { return chunkRenderer_.lastConsideredChunks(); }
    u32 culledChunks()  const { return chunkRenderer_.lastCulledChunks(); }
    u32 drawnVertices() const { return chunkRenderer_.lastDrawnVertices(); }
    u32 drawnIndices()  const { return chunkRenderer_.lastDrawnIndices(); }
    /// Чанки в кадре, которым нечем рисоваться, — это и есть дыры.
    u32 emptyChunks()   const { return chunkRenderer_.lastEmptyChunks(); }
    u32 waitingChunks() const { return chunkRenderer_.lastWaitingChunks(); }
    u32 floraInstances() const { return floraRenderer_.instanceCount(); }

    /// ---- Настройки графики: что действует в этом кадре ----
    ///
    /// Для журнала и для проверок: сколько на самом деле стоит кадр
    /// при выбранных настройках — внутреннее разрешение, число
    /// отсчётов, каскады, сколько чанков и растений ушло в тени.
    struct GraphicsState {
        bool       offscreen = false;   ///< сцена в свою картинку
        u32        samples = 1;         ///< MSAA
        VkExtent2D sceneExtent{};       ///< сколько точек рисует сцена
        VkExtent2D screenExtent{};      ///< кадр экрана (интерфейс)
        u32        scalePct = 100;      ///< текущий масштаб (с динамическим)
        u32        shadowCascades = 0;  ///< каскадов нарисовано в этом кадре
        u32        shadowMapSize = 0;
        u32        shadowChunks = 0;    ///< чанков во всех каскадах
        u32        shadowFlora = 0;     ///< экземпляров растений в тенях
        u32        shadowModels = 0;    ///< экземпляров моделей (мобы, жители, предметы) в тенях
        u32        lights = 0;          ///< источников в шейдере
        bool       fxaa = false;
        u32        pipelineRebuilds = 0;///< пересборок конвейеров сцены
        u32        tuneChanges = 0;     ///< смен глубины автонастройкой
        u32        tuneDepth = 0;       ///< ступеней снято сейчас
        u32        tuneSteps = 0;       ///< ступеней в лестнице выбранных настроек
        /// Сколько ступеней держит снятыми страж 30 кадров (Р15): поверх
        /// выбранного, при любом положении автонастройки; кадр рисуется
        /// по большей из двух глубин.
        u32        floorDepth = 0;
        u32        floorChanges = 0;    ///< смен глубины стражем
    };
    const GraphicsState& graphicsState() const { return gfx_; }

    /// Автонастройка сменила глубину в этом кадре: настройки
    /// поменялись сами, и их надо сохранить (это делает main — он знает
    /// путь).
    bool takeTuneChange() { const bool c = tuneChanged_; tuneChanged_ = false; return c; }
    /// Решение самой автонастройки за этот кадр: сколько ступеней
    /// снято (> 0) или возвращено (< 0); 0 — не было. Выключение
    /// автонастройки игроком сюда не попадает: это его действие, о нём
    /// говорить незачем.
    i32 takeTuneNotice() { const i32 d = tuneNotice_; tuneNotice_ = 0; return d; }
    /// Страж 30 кадров (Р15) упростил кадр: на сколько ступеней (> 0)
    /// он снизил действующую графику в этом кадре; 0 — не снижал.
    i32 takeFloorNotice() { const i32 d = floorNotice_; floorNotice_ = 0; return d; }
    /// Страж 30 кадров — включён всегда, кроме инструментов, которые
    /// меряют цену настроек (полигон): он снижал бы то, что меряется.
    void setFrameFloor(bool on) { floorOn_ = on; }
    /// Цель частоты кадров (config::framePacing): по ней бюджет кадра
    /// автонастройки и динамического разрешения. Её знает тот, кто знает
    /// экран, — игра и полигон; рендеру экран не виден.
    void setTargetFps(f32 fps) { targetFps_ = fps > 0.f ? fps : 60.f; }
    f32  targetFps() const { return targetFps_; }
    /// Действующие настройки графики: выбранные игроком со снижением
    /// автонастройки. Ими рисуется кадр; их же читает всё, что зависит
    /// от качества (частицы, дальность существ).
    const config::GraphicsSettings& effectiveGraphics() const { return effective_; }
    u32 floraQuads() const { return floraRenderer_.quadCount(); }

private:
    vk::ShaderCache       shaders_;
    vk::DescriptorSet     descriptors_;
    vk::GraphicsPipeline  voxelPipeline_;
    /// Тот же формат вершин и те же шейдеры, но со смешиванием и без
    /// записи глубины: вода и лёд идут вторым проходом поверх мира.
    vk::GraphicsPipeline  voxelBlendPipeline_;
    vk::Buffer            uboBuffers_[vk::Context::MAX_FRAMES];

    ChunkRenderer         chunkRenderer_;
    Skybox                skybox_;
    BlockOutline          blockOutline_;
    FloraRenderer         floraRenderer_;

    Camera                camera_;
    LightField            lights_;
    /// Источники кадра — те, что ушли в камеру, — и какие из них видят
    /// модели (SceneLayerFrame::lighting).
    PointLight            frameLights_[MAX_GPU_LIGHTS]{};
    ModelLighting         modelLighting_{};

    SceneLayer*           layer_ = nullptr;
    config::EngineSettings* settings_ = nullptr;
    std::function<u32(vk::Context&)> overlay_;
    std::vector<PointLight> transientLights_;

    // ---- Графика ----
    /// Настройки в кадр: цель сцены, пересборка конвейеров при смене
    /// MSAA, карта теней, динамическое разрешение, автонастройка.
    void applyGraphics(vk::Context& ctx, f32 dt, bool uploading);
    void rebuildScenePipelines(vk::Context& ctx);
    bool configureShadows(vk::Context& ctx, config::ShadowQuality q);
    void renderShadows(vk::Context& ctx, VkDescriptorSet ds);

    ShadowMap             shadowMap_;          ///< заглушка 1x1, когда теней нет
    vk::GraphicsPipeline  shadowTerrainPipe_;
    vk::GraphicsPipeline  shadowFloraPipe_;
    /// Мобы, жители и предметы на земле: без него существа стояли на
    /// солнце без тени, и казалось, что они парят над землёй.
    vk::GraphicsPipeline  shadowModelPipe_;
    ShadowSetup           shadowSetup_{};
    config::ShadowQuality shadowQuality_ = config::ShadowQuality::Off;
    bool                  shadowConfigured_ = false;
    CompositePass         composite_;
    /// На какую картинку сцены смотрит дескриптор сведения — по её
    /// номеру (vk::SceneTarget::generation), не по VkImageView.
    u64                   compositeSceneGen_ = 0;
    DynamicResolution     dynRes_;
    AutoTune              tune_;
    /// Выбранные настройки, под которые построена лестница: игрок
    /// поменял параметр пресета — лестница строится заново с нуля.
    config::GraphicsSettings tunedFrom_{};
    std::vector<config::TuneStep> ladder_;
    config::GraphicsSettings effective_{};
    bool                  tuneStarted_ = false;
    bool                  tuneChanged_ = false;
    i32                   tuneNotice_ = 0;
    /// Страж 30 кадров (Р15): та же лестница, свой замер — интервал
    /// показанных кадров. Глубина в настройки не пишется.
    AutoTune              floor_{AutoTune::FloorRule{}};
    f32                   frameInterval_ = 0.f;   ///< setFrameInterval, на один кадр
    u32                   floorDepth_ = 0;
    i32                   floorNotice_ = 0;
    bool                  floorOn_ = true;
    f32                   targetFps_ = 60.f;
    GraphicsState         gfx_{};
    const platform::Assets*        assets_ = nullptr;

    f32                   timeSec_ = 0.f;
    /// Рамка этого кадра: что выделено (у ствола — весь столб) и
    /// какими цветами — по удару по блоку.
    OutlineTarget         outline_{};
    FrameStats            stats_{};
    PassSweep             passSweep_{};
    LadderSweep           ladderSweep_{};
    bool                  ladderSweepPending_ = false;
    bool                  ladderSweepDone_ = false;
    LadderLook            look_{};
    bool                  lookPending_ = false;
    u32                   lookScenes_ = 1;
    bool                  lookStreaming_ = false;   ///< мир догружается — не покой
    bool                  lookDone_ = false;
    bool                  lookAsked_ = false;    ///< снимок запрошен, ждём кадр
    u32                   lookNoCapture_ = 0;    ///< кадров, когда цепочка не дала снимка
    std::vector<u8>       lookShot_;
    u32                   lookShotW_ = 0, lookShotH_ = 0;
    std::string           lookShotName_;

    VkDevice              dev_ = VK_NULL_HANDLE;
};

} // namespace render
