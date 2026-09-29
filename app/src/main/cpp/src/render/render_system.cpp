/**
 * @file render_system.cpp
 * @brief Рендер: меширование чанков, отсечение, инстансинг, камера.
 */
#include "render_system.h"
#include "../world/debug_scene.h"
#include "../world/fire.h"
#include "voxel_pipeline.h"
#include "graphics_ubo.h"
#include "../core/log.h"
#include "../config/settings.h"
#include "../items/item_models.h"
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>

namespace render {

bool RenderSystem::init(vk::Context& ctx, const platform::Assets* mgr) {
    dev_ = ctx.device();
    assets_ = mgr;
    shaders_.init(dev_, mgr);

    if (!descriptors_.create(ctx.device(), vk::Context::MAX_FRAMES)) {
        LOGE("DescriptorSet не создан");
        return false;
    }

    for (u32 i = 0; i < vk::Context::MAX_FRAMES; ++i) {
        if (!uboBuffers_[i].create(ctx.device(), ctx.physicalDevice(),
                                   sizeof(CameraUbo),
                                   vk::BufferUsage::Uniform, true)) return false;
        descriptors_.bindUbo(i, uboBuffers_[i].handle(), sizeof(CameraUbo));
    }

    {
        vk::PipelineDesc d = voxelPipelineDesc(ctx.renderPass(), descriptors_.layout(),
                                               ctx.depthFormat());
        if (!voxelPipeline_.create(dev_, shaders_, d)) return false;
        makeVoxelBlendDesc(d);
        if (!voxelBlendPipeline_.create(dev_, shaders_, d)) return false;
    }

    // Карта теней есть всегда — хотя бы заглушкой: шейдеры сцены её
    // объявляют, и набор дескрипторов обязан на что-то указывать.
    if (!configureShadows(ctx, config::ShadowQuality::Off)) {
        LOGE("Карта теней (заглушка) не создана");
        return false;
    }
    if (!composite_.init(dev_, shaders_, ctx.renderPass(), ctx.depthFormat()))
        LOGW("Сведение кадра не инициализировано — внутреннее разрешение и FXAA недоступны");

    if (!chunkRenderer_.init(dev_, ctx.physicalDevice())) return false;
    if (!skybox_.init(ctx, mgr, descriptors_.layout())) {
        LOGW("Skybox не инициализирован");
    }
    if (!blockOutline_.init(ctx, mgr, descriptors_.layout())) {
        LOGW("BlockOutline не инициализирован");
    }
    if (!mobRenderer_.init(ctx, mgr, descriptors_.layout())) {
        LOGW("MobRenderer не инициализирован");
    }
    if (!projRenderer_.init(ctx, mgr, descriptors_.layout())) {
        LOGW("ProjectileRenderer не инициализирован");
    }
    if (!npcRenderer_.init(ctx, mgr, descriptors_.layout())) {
        LOGW("NpcRenderer не инициализирован");
    }
    if (!itemRenderer_.init(ctx, mgr, descriptors_.layout())) {
        LOGW("ItemRenderer не инициализирован");
    }
    if (!floraRenderer_.init(ctx, mgr, descriptors_.layout())) {
        LOGW("FloraRenderer не инициализирован");
    }

    LOGI("RenderSystem готов (Phase 13)");
    return true;
}

void RenderSystem::prepareFrame(vk::Context& ctx,
                                world::ChunkManager& world,
                                ecs::Registry& registry,
                                f32 timeSec, f32 dt,
                                player::Player* player,
                                const physics::RayHit& targetHit,
                                f32 fps, f32 alpha)
{
    // В минимальной сцене время стоит: иначе трава качается по
    // fogParams.w и два кадра не совпадут никогда.
    timeSec_       = config::settingsConst().debugScene
                   ? world::SCENE_TIME_SEC : timeSec;
    currentPlayer_ = player;
    currentWorld_  = &world;
    currentFps_    = fps;

    // ---- Рамка блока под прицелом ----
    //
    // Выделяется то, что уйдёт целиком: у ствола — весь столб
    // (ChunkManager::fellRange, то же правило, по которому он и валится).
    outline_ = OutlineTarget{};
    if (targetHit.hit) {
        const glm::ivec3 b = targetHit.block;
        i32 y0 = b.y, y1 = b.y;
        world.fellRange(b.x, b.y, b.z, y0, y1);
        outline_.visible = true;
        outline_.min  = glm::vec3((f32)b.x, (f32)y0, (f32)b.z);
        outline_.size = glm::vec3(1.f, (f32)(y1 - y0 + 1), 1.f);
        // Поставленный факел обводится по своей модели: рамка во весь
        // блок вокруг тонкой палки читалась бы пустым кубом.
        glm::vec3 lo, hi;
        if (items::placedModelBox(targetHit.blockType, lo, hi)) {
            outline_.min  = glm::vec3((f32)b.x, (f32)b.y, (f32)b.z) + lo;
            outline_.size = hi - lo;
        }

        f32 progress = 0.f, pulse = 0.f, refused = 0.f;
        bool active = false;
        if (player) {
            const player::Mining& m = player->mining;
            // Набитое показываем только на том блоке, который и бьют.
            if (m.block == b && m.blockType == targetHit.blockType) {
                progress = m.progress;
                active   = m.active;
                // Стук гаснет за первую треть промежутка между стуками.
                if (active)
                    pulse = glm::clamp((m.hitTimer - player::MINE_HIT_PERIOD * 0.66f) /
                                       (player::MINE_HIT_PERIOD * 0.34f), 0.f, 1.f);
            }
            refused = player->mineRefused;
        }
        outlineStyle(outline_, progress, active, refused, pulse);
    }

    const auto ready = world.pollMeshesReady(render::ChunkRenderer::MAX_MESH_UPLOADS_PER_FRAME);
    chunkRenderer_.uploadChunks(ctx, world, ready);

    // Настройки графики — до всего, что от них зависит. Кадр, в котором
    // догружается мир, для замера не годится: он дороже обычного.
    applyGraphics(ctx, dt, !ready.empty() || dt > 0.25f);
    const config::GraphicsSettings& g = config::settingsConst().graphics;

    // Дальность существ — только рисование: за ней они живут как жили.
    {
        DrawRange range;
        range.eye = camera_.position();
        range.maxDist = config::entityDrawDistance(g.entityDistance);
        mobRenderer_.setDrawRange(range);
        npcRenderer_.setDrawRange(range);
        itemRenderer_.setDrawRange(range);
    }
    floraRenderer_.setQuality(floraQuality(g.vegetation, g.objectDetail));
    // Угол обзора — из настроек; в диагностической сцене прибит, иначе
    // кадр не сошёлся бы с tools/vkcheck.
    camera_.setFov(config::settingsConst().debugScene ? config::FOV_DEFAULT : g.fov);

    mobRenderer_.rebuild(registry, timeSec_, alpha);
    mobRenderer_.upload(ctx);

    // Модель игрока идёт в тот же поток экземпляров, что и NPC: один
    // конвейер и один буфер на всех двуногих.
    //
    // Видна она, когда камера не в глазах, — по камере, а не по
    // режиму игрока: в главном меню камера облетает игрока снаружи,
    // в каком бы виде он ни играл.
    npcRenderer_.rebuild(registry, timeSec_,
                         player && !camera_.firstPerson(), alpha);
    npcRenderer_.upload(ctx);

    projRenderer_.rebuild(registry, alpha);
    projRenderer_.upload(ctx);

    itemRenderer_.rebuild(registry, timeSec_, alpha);
    itemRenderer_.upload(ctx);

    const glm::vec3 camPos = camera_.position();

    // Применяем настройки viewDistance к миру
    const i32 vd = g.viewDistance;
    world.setViewDistance(vd);

    // Туман привязан к дальности прорисовки, а не к постоянным числам.
    // Иначе он кончается там, где мир ещё есть (или наоборот), и край
    // загруженных чанков виден обрывом на фоне чистого неба.
    const f32 vdBlocks = (f32)vd * (f32)world::CHUNK_SIZE;
    camera_.setFog(vdBlocks * 0.55f, vdBlocks * 0.94f);
    // Отладочный вид террейна из settings.cfg: debug_shading = 1..6.
    // Пока идёт развёртка, вид задаёт она: одна из её ступеней меряет
    // ландшафт с ранним выходом из фрагментного шейдера, и разность с
    // обычной ступенью даёт цену всей математики фрагмента.
    camera_.setDebugShading(passSweep_.active()
                            ? (i32)passSweep_.shading()
                            : config::settingsConst().debugShading);
    // Порядок непрозрачных чанков задаёт только развёртка, и только
    // ради замера: в игре он всегда от ближнего к дальнему, чтобы
    // работал ранний тест глубины.
    chunkRenderer_.setFarFirst(passSweep_.farFirst());
    // Расстояния мир и рендер меряют от ОДНОЙ величины — от
    // положения камеры. Раньше мир мерил от чанка, в котором стоит
    // игрок, а рендер — от камеры до центра чанка, и порядок
    // загрузки расходился с порядком отрисовки на половину чанка.
    world.setCameraPosition(camPos);

    // ---- Источники света ----
    //
    // Собираются здесь, а не в шейдере и не в мире: шейдеру нужен
    // готовый короткий список ближних, а мир о свете не знает вовсе.
    // Блоки-светильники перебираются не каждый кадр — они не
    // двигаются; факел в руке добавляется каждый кадр, потому что
    // двигается он постоянно.
    // Источники света из настроек: Off — ни перебора блоков, ни цикла в
    // шейдере (lightInfo.x = 0); Low — три ближних; High — все восемь.
    // Солнце к ним не относится и светит всегда.
    const u32 lightBudget = std::min<u32>(config::lightBudget(g.lights), MAX_GPU_LIGHTS);
    if (lightBudget == 0) {
        camera_.setLights(nullptr, 0);
    } else {
        lights_.beginFrame();
        lights_.scan(world, camPos, dt);

        // Факел в руке: активная ячейка пояса, если в ней светильник.
        if (player)
            lights_.addTransient(LightField::heldLight(
                player->selectedBlock(), player->controller.state().position));

        // Огонь: горящие пятна, горящие существа и струя из ладони.
        // Отбирать ближние здесь незачем — nearest() ниже выберет их
        // вместе с факелами по одному правилу.
        for (const world::FireGlow& fg : world::fires().glows()) {
            if (fg.power <= 0.f) continue;
            PointLight l;
            l.pos    = fg.pos;
            l.color  = glm::vec3(1.f, 0.62f, 0.28f);
            l.radius = fg.radius;
            l.power  = fg.power;
            lights_.addTransient(l);
        }

        PointLight chosen[MAX_GPU_LIGHTS];
        const u32 n = lights_.nearest(camPos, chosen, lightBudget);
        camera_.setLights(chosen, n);
    }
    gfx_.lights = camera_.lightCount();

    // Камера в буфер здесь НЕ пишется — см. render(). Эта функция
    // выполняется до vkWaitForFences на заборе текущего кадра, то есть
    // в момент, когда GPU ещё может читать буфер этого же слота из
    // кадра, отправленного двумя кадрами раньше.
}

void RenderSystem::render(vk::Context& ctx) {
    const u32 frame = ctx.frameInFlight();

    // Матрицы камеры пишем здесь, а не в prepareFrame.
    //
    // Буферов камеры столько же, сколько кадров в работе, и выбираются
    // они по номеру кадра. Значит слот, в который мы пишем сейчас,
    // последний раз читался кадром, отправленным двумя кадрами назад —
    // и дождаться его можно только на заборе. Забор ждёт beginFrame(),
    // а prepareFrame() выполняется ДО него.
    //
    // То есть процессор переписывал матрицы прямо во время того, как
    // GPU рисовал ими предыдущий кадр. Одна отправка читает буфер не
    // разом, а по мере выполнения команд: небо и ближние чанки
    // успевали взять старую матрицу, дальние — уже новую. Геометрия
    // переставала сходиться между собой, и сквозь ближние поверхности
    // становились видны внутренности дальних. Чем быстрее двигалась
    // камера, тем заметнее.
    //
    // render() вызывается только после успешного beginFrame(), то есть
    // после ожидания на заборе: здесь слот заведомо свободен.
    CameraUbo ubo = camera_.toUbo(timeSec_);
    const config::GraphicsSettings& g = config::settingsConst().graphics;

    // Каскады теней — под этот кадр. Ночью солнце не светит, и карта не
    // рисуется вовсе: освещение от неё всё равно умножается на ноль.
    shadowSetup_ = ShadowSetup{};
    if (shadowQuality_ != config::ShadowQuality::Off) {
        if (ubo.sunLight.w > 0.01f) {
            ShadowView v;
            v.eye      = camera_.position();
            v.forward  = camera_.forward();
            v.right    = glm::normalize(glm::cross(v.forward, glm::vec3(0.f, 1.f, 0.f)));
            v.up       = glm::cross(v.right, v.forward);
            v.tanHalfV = std::tan(glm::radians(camera_.fov()) * 0.5f);
            v.aspect   = camera_.aspect();
            v.nearZ    = camera_.nearPlane();
            shadowSetup_ = computeShadowCascades(v, camera_.sunDir(),
                                                 config::shadowCascades(shadowQuality_),
                                                 config::shadowDistance(shadowQuality_),
                                                 shadowMap_.size());
        }
    }
    applyGraphicsUbo(ubo, g, shadowSetup_, shadowMap_.size());
    // Пока небо считает направление луча по gl_FragCoord, ему нужен
    // размер ТОГО, во что оно рисуется: при пониженном разрешении это
    // часть картинки сцены, а не экран.
    {
        const VkExtent2D se = ctx.sceneExtent();
        ubo.screenSize.x = (f32)se.width;
        ubo.screenSize.y = (f32)se.height;
    }
    uboBuffers_[frame].write(&ubo, sizeof(CameraUbo));

    VkDescriptorSet ds = descriptors_.set(frame);
    math::Frustum fr = camera_.frustum();

    // Тени — до прохода сцены: это свои проходы в свою картинку.
    gfx_.shadowCascades = 0;
    gfx_.shadowChunks = 0;
    gfx_.shadowFlora = 0;
    gfx_.shadowModels = 0;
    if (shadowSetup_.count) renderShadows(ctx, ds);

    // Порядок кадра: сперва ВСЁ непрозрачное, потом небо, потом
    // полупрозрачное. Раньше он был другим — небо первым, вода сразу
    // за ландшафтом, сущности после воды, — и это стоило двух вещей
    // сразу.
    //
    // 1. Небо закрывает весь экран. Пока оно рисовалось первым и без
    //    проверки глубины, его шейдер считался для каждого пикселя, а
    //    ландшафт закрашивал под две трети посчитанного (доля
    //    измерена на кадре tools/vkcheck: 323777 пикселей геометрии
    //    из 504000). Шейдер неба при этом в десять раз дороже ровной
    //    заливки той же площади (tools/gpubench, кадр 2306x1080:
    //    8.08 мс против 0.78 мс). Теперь небо идёт последним из
    //    непрозрачного и с проверкой глубины: закрытые пиксели
    //    отбрасываются до фрагментного шейдера.
    //
    // 2. Вода не пишет глубину — иначе смешивание не складывается.
    //    Пока она рисовалась ДО мобов, NPC, предметов и травы, любая
    //    из этих сущностей, стоящая под водой, проходила проверку
    //    глубины (вода её не заняла) и оказывалась нарисованной
    //    ПОВЕРХ водной глади. Теперь вода идёт после них.
    // Проходы можно выключать по одному (render_passes в settings.cfg).
    // Это измерительный инструмент: цена прохода на плиточном GPU
    // честно меряется только вычитанием полного времени кадра — см.
    // комментарий к vk::Context::markPass.
    using Pass = vk::Context::GpuPass;
    // Пока идёт развёртка, маску задаёт она: иначе два источника
    // спорили бы за одно и то же поле, и замер сравнивал бы не то,
    // что думает.
    const u32 mask = passSweep_.active() ? passSweep_.mask()
                                         : config::settingsConst().renderPasses;
    auto on = [mask](Pass p) { return (mask & (1u << (u32)p)) != 0; };

    stats_ = FrameStats{};

    ctx.beginScenePass();

    if (on(Pass::Terrain)) {
        chunkRenderer_.renderOpaque(ctx, voxelPipeline_.handle(),
                                    voxelPipeline_.layout(),
                                    ds, fr, camera_.position());
        // Растения — сразу за ландшафтом, в том же проходе: они
        // непрозрачные и стоят на нём, а список видимых чанков только
        // что отобран.
        floraRenderer_.render(ctx, ds, chunkRenderer_, camera_.position());
        stats_.drawCalls[(u32)Pass::Terrain] =
            chunkRenderer_.lastDrawnChunks() + floraRenderer_.drawCount();
    } else {
        // Отбор всё равно нужен: по нему считаются видимые чанки, и
        // без него выключение прохода меняло бы не только рисование,
        // но и числа в сводке.
        chunkRenderer_.cullOnly(fr, camera_.position());
    }
    ctx.markPass(Pass::Terrain);

    if (on(Pass::Entities)) {
        npcRenderer_.render(ctx, ds);
        mobRenderer_.render(ctx, ds, fr);
        // Только модели: свечение — в полупрозрачном проходе, после
        // неба и воды (см. ProjectileRenderer::renderTransparent).
        projRenderer_.renderOpaque(ctx, ds);
        itemRenderer_.render(ctx, ds);
        // Существа — по вызову на модель части, а не один вызов на
        // всех: у каждой части свой меш.
        stats_.drawCalls[(u32)Pass::Entities] =
            npcRenderer_.drawCount() +
            mobRenderer_.drawCount() +
            projRenderer_.modelDrawCount() +
            itemRenderer_.drawCount();
    }
    ctx.markPass(Pass::Entities);

    if (on(Pass::Sky)) {
        skybox_.render(ctx, ds);
        stats_.drawCalls[(u32)Pass::Sky] = 1;
    }
    ctx.markPass(Pass::Sky);

    // Полупрозрачное: вода, затем свечение — осадки, осколки, вспышки
    // и заклинания. Всё это без записи глубины и смешиванием, поэтому
    // идёт после неба: то, что нарисовано раньше, небо закрашивает.
    // Свечение — после воды: капля перед водной гладью видна поверх
    // неё, а не под ней.
    if (on(Pass::Water)) {
        chunkRenderer_.renderBlended(ctx, voxelBlendPipeline_.handle(),
                                     voxelPipeline_.layout(), ds);
        projRenderer_.renderTransparent(ctx, ds);
        stats_.drawCalls[(u32)Pass::Water] = chunkRenderer_.lastBlendedChunks() +
                                             projRenderer_.glowDrawCount();
    }
    ctx.markPass(Pass::Water);

    if (on(Pass::Overlay)) {
        blockOutline_.render(ctx, ds, outline_);
        stats_.drawCalls[(u32)Pass::Overlay] = outline_.visible ? 1u : 0u;
    }
    ctx.markPass(Pass::Overlay);

    // Промежуточная картинка сцены — на экран, растянутой до родного
    // разрешения (и через FXAA, если выбран). Интерфейс — после, уже в
    // родном разрешении и без сглаживания сцены.
    if (ctx.sceneOffscreen()) {
        ctx.beginFinalPass();
        if (compositeBound_ != ctx.scene().colorView()) {
            composite_.bindScene(ctx.scene().colorView(), ctx.scene().sampler());
            compositeBound_ = ctx.scene().colorView();
        }
        composite_.draw(ctx.currentCmd(), ctx.extent(), ctx.sceneExtent(),
                        ctx.scene().allocExtent(),
                        g.antiAliasing == config::AntiAliasing::Fxaa);
    }

    if (on(Pass::Ui) && ui_ && currentPlayer_ && currentWorld_) {
        ui_->render(ctx, *currentPlayer_, *currentWorld_, currentFps_);
        stats_.drawCalls[(u32)Pass::Ui] = ui_->lastDrawCalls();
    }
    ctx.markPass(Pass::Ui);
}

// ============================================================
// Настройки графики
// ============================================================

void RenderSystem::applyGraphics(vk::Context& ctx, f32 dt, bool busy) {
    config::GraphicsSettings& gs = config::settings().graphics;

    // ---- Пресет Auto: уровень по замеру ----
    //
    // Меряется время GPU по меткам (без них — ничего: интервал кадра
    // упирается в экран и о запасе не говорит). Сменил уровень — поля
    // пресета переписаны, и main сохранит настройки.
    if (gs.preset == config::GraphicsPreset::Auto) {
        if (!autoStarted_) {
            auto_.reset(gs.autoResolved());
            autoStarted_ = true;
        }
        const f32 budget = frameBudgetMs(gs.frameRate);
        const bool timed = ctx.gpuTimingAvailable() && ctx.lastGpuMs() > 0.f;
        if (timed && auto_.addFrame(ctx.lastGpuMs(), budget, dt, busy)) {
            gs.autoLevel = (i32)auto_.level();
            config::applyPreset(gs);
            autoChanged_ = true;
            ++gfx_.autoChanges;
            LOGI("Графика: Auto — уровень %d (медиана GPU %.1f мс при бюджете %.1f мс)",
                 gs.autoLevel, (double)auto_.lastMedianMs(), (double)budget);
        }
    } else {
        autoStarted_ = false;
    }
    const config::GraphicsSettings& g = gs;

    // ---- Цель сцены и MSAA ----
    const bool offscreen = config::needsSceneTarget(g) && composite_.valid();
    const u32 samples = config::msaaSamples(g.antiAliasing);
    if (ctx.configureScene(offscreen, samples, (u32)g.renderScale)) rebuildScenePipelines(ctx);
    if (!ctx.sceneOffscreen()) compositeBound_ = VK_NULL_HANDLE;

    // ---- Динамическое разрешение ----
    //
    // Решает по времени GPU; масштаб не выше выбранного разрешения и не
    // ниже предела режима. Без него — ровно выбранное разрешение.
    u32 scale = (u32)g.renderScale;
    if (g.dynamicRes != config::DynamicResolution::Off && ctx.sceneOffscreen()) {
        dynRes_.configure(config::dynamicResMin(g), g.renderScale,
                          DynamicResolution::targetFrac(g.dynamicRes));
        if (ctx.gpuTimingAvailable() && !busy)
            scale = (u32)dynRes_.update(ctx.lastGpuMs(), frameBudgetMs(g.frameRate), dt);
        else
            scale = (u32)dynRes_.scale();
    }
    ctx.setSceneScale(scale);

    // ---- Тени ----
    if (!shadowConfigured_ || g.shadows != shadowQuality_) configureShadows(ctx, g.shadows);

    gfx_.offscreen    = ctx.sceneOffscreen();
    gfx_.samples      = ctx.sceneSamples();
    gfx_.sceneExtent  = ctx.sceneExtent();
    gfx_.screenExtent = ctx.extent();
    gfx_.scalePct     = ctx.sceneOffscreen() ? ctx.sceneScale() : 100u;
    gfx_.shadowMapSize = shadowQuality_ == config::ShadowQuality::Off ? 0u : shadowMap_.size();
    gfx_.fxaa         = ctx.sceneOffscreen() && g.antiAliasing == config::AntiAliasing::Fxaa;
}

void RenderSystem::rebuildScenePipelines(vk::Context& ctx) {
    // Конвейер привязан к проходу и числу отсчётов. Меши, буферы и
    // наборы дескрипторов остаются — пересобираются только конвейеры,
    // и только те, что рисуют в проход сцены (интерфейс и сведение
    // рисуют в проход экрана и от MSAA не зависят).
    ctx.waitIdle();
    const VkRenderPass rp = ctx.sceneRenderPass();
    const u32 samples = ctx.sceneSamples();
    vk::GraphicsPipeline* pipes[] = {
        &voxelPipeline_, &voxelBlendPipeline_,
        &skybox_.pipeline(), &blockOutline_.pipeline(),
        &floraRenderer_.pipeline(),
        &mobRenderer_.modelRenderer().pipeline(), &npcRenderer_.modelRenderer().pipeline(),
        &itemRenderer_.modelRenderer().pipeline(),
        &projRenderer_.glowPipeline(), &projRenderer_.modelRenderer().pipeline(),
    };
    u32 failed = 0;
    for (vk::GraphicsPipeline* p : pipes) {
        // Необязательный рендерер, не собравшийся при запуске, так и
        // остаётся без конвейера.
        if (!p->valid()) continue;
        if (!p->recreate(rp, samples)) ++failed;
    }
    ++gfx_.pipelineRebuilds;
    if (failed) LOGE("Графика: %u конвейеров сцены не пересобрались под %u отсчётов", failed, samples);
    else LOGI("Графика: конвейеры сцены пересобраны под %u отсчётов", samples);
}

bool RenderSystem::configureShadows(vk::Context& ctx, config::ShadowQuality q) {
    const u32 layers = config::shadowCascades(q);
    const u32 size   = config::shadowMapSize(q);
    ctx.waitIdle();
    shadowMap_.destroy();
    bool ok = layers ? shadowMap_.create(dev_, ctx.physicalDevice(), size, layers) : false;
    if (!ok) {
        if (layers) LOGE("Графика: карта теней %ux%u не создана — тени выключены", size, size);
        q = config::ShadowQuality::Off;
        if (!shadowMap_.create(dev_, ctx.physicalDevice(), 1, 1)) return false;
    }
    ctx.submitOneShot([this](VkCommandBuffer c) { shadowMap_.recordInit(c); });
    for (u32 i = 0; i < vk::Context::MAX_FRAMES; ++i)
        descriptors_.bindShadow(i, shadowMap_.arrayView(), shadowMap_.sampler());

    // Конвейеры глубины — один раз: проход карты у всех размеров один и
    // тот же по формату, а собранный под один проход конвейер годится
    // для любого совместимого.
    if (q != config::ShadowQuality::Off && !shadowTerrainPipe_.valid()) {
        const VkFormat f = shadowMap_.format();
        if (!shadowTerrainPipe_.create(dev_, shaders_,
                                       shadowTerrainDesc(shadowMap_.renderPass(),
                                                         descriptors_.layout(), f)) ||
            !shadowFloraPipe_.create(dev_, shaders_,
                                     shadowFloraDesc(shadowMap_.renderPass(),
                                                     descriptors_.layout(), f)) ||
            !shadowModelPipe_.create(dev_, shaders_,
                                     shadowModelDesc(shadowMap_.renderPass(),
                                                     descriptors_.layout(), f))) {
            LOGE("Графика: конвейеры теней не собрались — тени выключены");
            shadowMap_.destroy();
            shadowMap_.create(dev_, ctx.physicalDevice(), 1, 1);
            ctx.submitOneShot([this](VkCommandBuffer c) { shadowMap_.recordInit(c); });
            for (u32 i = 0; i < vk::Context::MAX_FRAMES; ++i)
                descriptors_.bindShadow(i, shadowMap_.arrayView(), shadowMap_.sampler());
            q = config::ShadowQuality::Off;
        }
    }
    shadowQuality_ = q;
    shadowConfigured_ = true;
    if (q != config::ShadowQuality::Off)
        LOGI("Графика: тени — каскадов %u, карта %ux%u, дальность %.0f блоков",
             layers, size, size, (double)config::shadowDistance(q));
    return true;
}

void RenderSystem::renderShadows(vk::Context& ctx, VkDescriptorSet ds) {
    if (!shadowTerrainPipe_.valid() || !shadowMap_.valid()) return;
    VkCommandBuffer cmd = ctx.currentCmd();
    const glm::mat4 rot = shadowLightRotation(camera_.sunDir());
    // Растения — одна сборка на все каскады: дальше последнего каскада
    // их тень всё равно не видна.
    const f32 reach = shadowSetup_.cascades[shadowSetup_.count - 1].splitFar;
    floraRenderer_.prepareShadow(chunkRenderer_, camera_.position(), reach);
    for (u32 i = 0; i < shadowSetup_.count; ++i) {
        const ShadowCascade& c = shadowSetup_.cascades[i];
        shadowMap_.begin(cmd, i);
        gfx_.shadowChunks += chunkRenderer_.renderShadow(cmd, shadowTerrainPipe_.handle(),
                                                         shadowTerrainPipe_.layout(), ds, i,
                                                         rot, c.center, c.radius);
        if (shadowFloraPipe_.valid())
            floraRenderer_.renderShadow(cmd, shadowFloraPipe_.handle(),
                                        shadowFloraPipe_.layout(), ds, i);
        // Существа и предметы — теми же экземплярами, что и в проходе
        // сцены: мобы, жители (с игроком) и вещи на земле. Снаряды
        // малы и быстры — тень им не нужна. Отбора по каскаду нет:
        // сущностей в кадре десятки, а не тысячи, как растений, и
        // лишняя пара вызовов дешевле отдельной сборки.
        if (shadowModelPipe_.valid()) {
            const VkPipeline mp = shadowModelPipe_.handle();
            const VkPipelineLayout ml = shadowModelPipe_.layout();
            mobRenderer_.modelRenderer().renderShadow(cmd, mp, ml, ds, i);
            npcRenderer_.modelRenderer().renderShadow(cmd, mp, ml, ds, i);
            itemRenderer_.modelRenderer().renderShadow(cmd, mp, ml, ds, i);
        }
        shadowMap_.end(cmd);
    }
    gfx_.shadowCascades = shadowSetup_.count;
    gfx_.shadowFlora = floraRenderer_.shadowInstanceCount();
    gfx_.shadowModels = shadowModelPipe_.valid()
        ? mobRenderer_.modelRenderer().instanceCount() +
          npcRenderer_.modelRenderer().instanceCount() +
          itemRenderer_.modelRenderer().instanceCount()
        : 0;
}

void RenderSystem::shutdown() {
    composite_.destroy();
    shadowTerrainPipe_.destroy();
    shadowFloraPipe_.destroy();
    shadowModelPipe_.destroy();
    shadowMap_.destroy();
    floraRenderer_.destroy();
    itemRenderer_.destroy();
    npcRenderer_.destroy();
    projRenderer_.destroy();
    mobRenderer_.destroy();
    blockOutline_.destroy();
    skybox_.destroy();
    chunkRenderer_.shutdown();
    for (auto& b : uboBuffers_) b.destroy();
    descriptors_.destroy();
    voxelBlendPipeline_.destroy();
    voxelPipeline_.destroy();
    shaders_.destroyAll();
    dev_ = VK_NULL_HANDLE;
}

} // namespace render
