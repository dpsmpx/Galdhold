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
#include "../physics/raycast.h"
#include "../player/player.h"
#include "../world/chunk_manager.h"
#include "camera.h"
#include "lights.h"
#include "pass_sweep.h"
#include "chunk_renderer.h"
#include "skybox.h"
#include "block_outline.h"
#include "mob_renderer.h"
#include "projectile_renderer.h"
#include "npc_renderer.h"
#include "item_renderer.h"
#include "flora_renderer.h"
#include "shadow_map.h"
#include "shadow_cascades.h"
#include "composite.h"
#include "frame_budget.h"
#include "../config/graphics.h"
#include "../ui/ui_system.h"
#include "../platform/assets.h"

namespace render {


class RenderSystem {
public:
    bool init(vk::Context& ctx, const platform::Assets* mgr);
    void shutdown();

    /// alpha — доля между тактами симуляции: существа, предметы и
    /// снаряды рисуются между прошлым и текущим тактом
    /// (ecs/interpolation.h). 1 — положения последнего такта; так
    /// рисуется всё, что живёт не тактами (ролик, стенды).
    void prepareFrame(vk::Context& ctx,
                      world::ChunkManager& world,
                      ecs::Registry& registry,
                      f32 timeSec, f32 dt,
                      player::Player* player,
                      const physics::RayHit& targetHit,
                      f32 fps, f32 alpha = 1.f);

    void render(vk::Context& ctx);

    void setUiSystem(ui::UiSystem* u) { ui_ = u; }

    /// Осадки на этот кадр. Зовётся ДО prepareFrame.
    void setPrecip(const BoxInstance* data, u32 count) {
        projRenderer_.setPrecip(data, count);
    }

    /// Осколки на этот кадр. Зовётся ДО prepareFrame.
    void setParticles(const BoxInstance* data, u32 count) {
        projRenderer_.setParticles(data, count);
    }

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

    u32 drawnChunks()   const { return chunkRenderer_.lastDrawnChunks(); }
    u32 consideredChunks() const { return chunkRenderer_.lastConsideredChunks(); }
    u32 culledChunks()  const { return chunkRenderer_.lastCulledChunks(); }
    u32 drawnVertices() const { return chunkRenderer_.lastDrawnVertices(); }
    u32 drawnIndices()  const { return chunkRenderer_.lastDrawnIndices(); }
    /// Чанки в кадре, которым нечем рисоваться, — это и есть дыры.
    u32 emptyChunks()   const { return chunkRenderer_.lastEmptyChunks(); }
    u32 waitingChunks() const { return chunkRenderer_.lastWaitingChunks(); }
    u32 mobInstances()  const { return mobRenderer_.instanceCount(); }
    u32 projInstances() const { return projRenderer_.instanceCount(); }
    u32 precipInstances() const { return projRenderer_.precipCount(); }
    u32 particleInstances() const { return projRenderer_.particleCount(); }
    u32 npcInstances()  const { return npcRenderer_.instanceCount(); }
    u32 itemInstances() const { return itemRenderer_.instanceCount(); }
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
        u32        autoChanges = 0;     ///< смен уровня пресетом Auto
    };
    const GraphicsState& graphicsState() const { return gfx_; }

    /// Пресет Auto сменил уровень в этом кадре: настройки поменялись
    /// сами, и их надо сохранить (это делает main — он знает путь).
    bool takeAutoChange() { const bool c = autoChanged_; autoChanged_ = false; return c; }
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
    MobRenderer           mobRenderer_;
    ProjectileRenderer    projRenderer_;
    NpcRenderer           npcRenderer_;
    ItemRenderer          itemRenderer_;
    FloraRenderer         floraRenderer_;

    Camera                camera_;
    LightField            lights_;

    ui::UiSystem*         ui_ = nullptr;

    // ---- Графика ----
    /// Настройки в кадр: цель сцены, пересборка конвейеров при смене
    /// MSAA, карта теней, динамическое разрешение, пресет Auto.
    void applyGraphics(vk::Context& ctx, f32 dt, bool busy);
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
    VkImageView           compositeBound_ = VK_NULL_HANDLE;
    DynamicResolution     dynRes_;
    AutoQuality           auto_;
    bool                  autoStarted_ = false;
    bool                  autoChanged_ = false;
    GraphicsState         gfx_{};
    const platform::Assets*        assets_ = nullptr;

    player::Player*       currentPlayer_ = nullptr;
    world::ChunkManager*  currentWorld_ = nullptr;
    f32                   currentFps_ = 0.f;
    f32                   timeSec_ = 0.f;
    /// Рамка этого кадра: что выделено (у ствола — весь столб) и
    /// какими цветами — по удару по блоку.
    OutlineTarget         outline_{};
    FrameStats            stats_{};
    PassSweep             passSweep_{};

    VkDevice              dev_ = VK_NULL_HANDLE;
};

} // namespace render
