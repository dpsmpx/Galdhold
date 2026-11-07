/**
 * @file render_system.cpp
 * @brief Рендер: меширование чанков, отсечение, инстансинг, камера.
 */
#include "render_system.h"
#include "voxel_pipeline.h"
#include "graphics_ubo.h"
#include "../core/log.h"
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

namespace render {

bool RenderSystem::init(vk::Context& ctx, const platform::Assets* mgr,
                        config::EngineSettings& settings, SceneLayer* layer) {
    dev_ = ctx.device();
    assets_ = mgr;
    settings_ = &settings;
    effective_ = settings.graphics;
    layer_ = layer;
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
    if (!floraRenderer_.init(ctx, mgr, descriptors_.layout())) {
        LOGW("FloraRenderer не инициализирован");
    }
    if (layer_ && !layer_->init(ctx, mgr, descriptors_.layout())) {
        LOGW("Слой сцены не инициализирован");
    }

    LOGI("RenderSystem готов (Phase 13)");
    return true;
}

void RenderSystem::prepareFrame(vk::Context& ctx,
                                world::VoxelWorld& world,
                                ecs::Registry& registry,
                                f32 timeSec, f32 dt, f32 alpha)
{
    timeSec_ = timeSec;
    camera_.driftClouds(dt);

    const auto ready = world.pollMeshesReady(render::ChunkRenderer::MAX_MESH_UPLOADS_PER_FRAME);
    chunkRenderer_.uploadChunks(ctx, world, ready);
    // Снимкам заметности нужен мир целиком: не только без выгрузки
    // мешей в этом кадре, но и без чанков в генерации и меширании —
    // иначе они придут посреди цепочки. Очереди обходятся под замком,
    // поэтому — только пока она идёт.
    if (look_.active()) {
        const world::VoxelWorld::QueueStats q = world.queueStats();
        lookStreaming_ = q.generating > 0 || q.meshing > 0 || q.readyMeshes > 0;
    }

    // Настройки графики — до всего, что от них зависит. Кадр, в котором
    // догружается мир, для замера не годится: он дороже обычного.
    applyGraphics(ctx, dt, !ready.empty());
    const config::GraphicsSettings& g = effective_;

    floraRenderer_.setQuality(floraQuality(g.vegetation, g.objectDetailNow(), g.lodDistance,
                                           g.floraFar, g.shadowFlora));
    camera_.setFov(g.fov);
    // Толщу воды мешер считает только для живой воды (мутность по
    // глубине): сменилась — меши заново.
    if (g.liveWater() != world::meshWaterDepth()) {
        world::setMeshWaterDepth(g.liveWater());
        world.remeshAll(camera_.position());
    }

    // ---- Источники света ----
    //
    // Собираются здесь, а не в шейдере и не в мире: шейдеру нужен
    // готовый короткий список ближних, а мир о свете не знает вовсе.
    // Блоки-светильники перебираются не каждый кадр — они не
    // двигаются; факел в руке и огонь добавляет потребитель каждый
    // кадр (setTransientLights), потому что они двигаются.
    // Источники света из настроек: Off — ни перебора блоков, ни цикла в
    // шейдере (lightInfo.x = 0); Low — три ближних; High — все восемь.
    // Солнце к ним не относится и светит всегда.
    //
    // Террейну свет светильников и огня мира запечён в сетку чанков
    // (ROADMAP 3.5.10): Off — мешер его не считает (сетки заново), а
    // видно его до дальности света — по «Детализации объектов». Список
    // ближних террейн и растения берут только для несомого света; модели
    // — весь (светильники вокруг игрока для них по-прежнему ищет scan),
    // но лишь те источники, от которых их не закрывает стена
    // (ModelLighting, SceneLayerFrame::lighting). Поэтому список — до
    // моделей слоя.
    const glm::vec3 lightEye = camera_.position();
    const f32 lightRange = config::meshLightRange(g.lights, g.objectDetailNow());
    if ((lightRange > 0.f) != world::meshLight()) {
        world::setMeshLight(lightRange > 0.f);
        world.remeshAll(lightEye);
    }
    camera_.setMeshLightRange(lightRange, config::MESH_LIGHT_FADE);
    const u32 lightBudget = std::min<u32>(config::lightBudget(g.lights), MAX_GPU_LIGHTS);
    modelLighting_ = ModelLighting{};
    modelLighting_.world  = &world;
    modelLighting_.lights = frameLights_;
    if (lightBudget == 0) {
        camera_.setLights(nullptr, 0);
    } else {
        lights_.beginFrame();
        lights_.scan(world, lightEye, dt);
        // Отбирать ближние здесь незачем — nearest() ниже выберет их
        // вместе со светильниками мира по одному правилу. Несомый
        // дальше дальности света не светит и террейну.
        for (const PointLight& l : transientLights_) {
            const glm::vec2 d(l.pos.x - lightEye.x, l.pos.z - lightEye.z);
            if (!l.inMesh && glm::dot(d, d) > lightRange * lightRange) continue;
            lights_.addTransient(l);
        }

        const u32 n = lights_.nearest(lightEye, frameLights_, lightBudget);
        camera_.setLights(frameLights_, n, lights_.carriedIn(n));
        modelLighting_.count = n;
    }
    gfx_.lights = camera_.lightCount();

    // Модели слоя — до теней: тень рисуется по этому кадру, а не по
    // прошлому.
    if (layer_) {
        SceneLayerFrame lf;
        lf.registry = &registry;
        lf.timeSec  = timeSec_;
        lf.alpha    = alpha;
        // Дальность существ — только рисование: за ней они живут как жили.
        lf.range.eye     = camera_.position();
        lf.range.maxDist = config::entityDrawDistance(g.entityDistance);
        lf.cameraInEyes  = camera_.firstPerson();
        lf.eyeYaw        = camera_.yaw();
        lf.eyePitch      = camera_.pitch();
        lf.lighting      = &modelLighting_;
        layer_->prepare(ctx, lf);
    }

    const glm::vec3 camPos = camera_.position();

    // Применяем настройки viewDistance к миру
    world.setViewDistance(g.viewDistance);

    // Туман привязан к дальности прорисовки, а не к постоянным числам.
    // Иначе он кончается там, где мир ещё есть (или наоборот), и край
    // загруженных чанков виден обрывом на фоне чистого неба. Дальность
    // — та, до которой мир подгружает на деле: потолок памяти может
    // держать её ближе настройки (VoxelWorld::streamRadius).
    const i32 vd = world.streamRadius();
    const f32 vdBlocks = (f32)vd * (f32)world::CHUNK_SIZE;
    camera_.setFog(vdBlocks * 0.55f, vdBlocks * 0.94f);
    camera_.setFarPlane(Camera::farPlaneFor(vd));
    // Отладочный вид террейна из settings.cfg: debug_shading = 1..6.
    // Пока идёт развёртка, вид задаёт она: одна из её ступеней меряет
    // ландшафт с ранним выходом из фрагментного шейдера, и разность с
    // обычной ступенью даёт цену всей математики фрагмента.
    camera_.setDebugShading(passSweep_.active()
                            ? (i32)passSweep_.shading()
                            : settings_->debugShading);
    // Порядок непрозрачных чанков задаёт только развёртка, и только
    // ради замера: в игре он всегда от ближнего к дальнему, чтобы
    // работал ранний тест глубины.
    chunkRenderer_.setFarFirst(passSweep_.farFirst());
    // Расстояния мир и рендер меряют от ОДНОЙ величины — от
    // положения камеры. Раньше мир мерил от чанка, в котором стоит
    // игрок, а рендер — от камеры до центра чанка, и порядок
    // загрузки расходился с порядком отрисовки на половину чанка.
    world.setCameraPosition(camPos);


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
    const config::GraphicsSettings& g = effective_;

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
            // «Дальше предела» (тяжёлая нагрузка) — тени дальше самых
            // дальних ступеней: растягивается последний каскад.
            const f32 dist = config::shadowDistance(shadowQuality_);
            shadowSetup_ = computeShadowCascades(v, camera_.sunDir(),
                                                 config::shadowCascades(shadowQuality_),
                                                 dist, shadowMap_.size(),
                                                 g.farView() ? dist * config::SHADOW_FAR_SCALE : dist);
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
    //    заливки той же площади (polygon --gpubench, кадр 2306x1080:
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
                                         : settings_->renderPasses;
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
            chunkRenderer_.lastDrawCalls() + floraRenderer_.drawCount();
    } else {
        // Отбор всё равно нужен: по нему считаются видимые чанки, и
        // без него выключение прохода меняло бы не только рисование,
        // но и числа в сводке.
        chunkRenderer_.cullOnly(fr, camera_.position());
    }
    ctx.markPass(Pass::Terrain);

    // Модели слоя — существа, предметы, снаряды: непрозрачные, до неба.
    if (on(Pass::Entities) && layer_)
        stats_.drawCalls[(u32)Pass::Entities] = layer_->renderOpaque(ctx, ds, fr);
    ctx.markPass(Pass::Entities);

    if (on(Pass::Sky)) {
        skybox_.render(ctx, ds);
        stats_.drawCalls[(u32)Pass::Sky] = 1;
    }
    ctx.markPass(Pass::Sky);

    // Полупрозрачное: прозрачные модели, вода, затем свечение —
    // осадки, осколки, вспышки и заклинания. Всё это смешиванием,
    // поэтому идёт после неба: то, что нарисовано раньше, небо
    // закрашивает. Прозрачные модели — до воды: глубину
    // они пишут, и гладь перед ними ложится поверх. Свечение — после
    // воды: капля перед водной гладью видна поверх неё, а не под ней.
    if (on(Pass::Water)) {
        const u32 models = layer_ ? layer_->renderBlended(ctx, ds) : 0u;
        chunkRenderer_.renderBlended(ctx, voxelBlendPipeline_.handle(),
                                     voxelPipeline_.layout(), ds);
        const u32 glow = layer_ ? layer_->renderTransparent(ctx, ds) : 0u;
        stats_.drawCalls[(u32)Pass::Water] = models + chunkRenderer_.lastBlendedCalls() + glow;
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
        if (compositeSceneGen_ != ctx.scene().generation()) {
            composite_.bindScene(ctx.scene().colorView(), ctx.scene().sampler());
            compositeSceneGen_ = ctx.scene().generation();
        }
        composite_.draw(ctx.currentCmd(), ctx.extent(), ctx.sceneExtent(),
                        ctx.scene().allocExtent(),
                        g.antiAliasing == config::AntiAliasing::Fxaa);
    }

    // Снимки заметности — без интерфейса: он не от графики, а цифры
    // в нём меняются от кадра к кадру.
    if (on(Pass::Ui) && overlay_ && !look_.active())
        stats_.drawCalls[(u32)Pass::Ui] = overlay_(ctx);
    ctx.markPass(Pass::Ui);
}

// ============================================================
// Настройки графики
// ============================================================

void RenderSystem::applyGraphics(vk::Context& ctx, f32 dt, bool uploading) {
    config::GraphicsSettings& gs = settings_->graphics;
    // Настоящий интервал кадра: dt игры обрезан для мира, а рывок стражу
    // нужен целиком (setFrameInterval). Не задан — dt.
    const f32 interval = frameInterval_ > 0.f ? frameInterval_ : dt;
    frameInterval_ = 0.f;
    // Для решений автонастройки негоден кадр-рывок: он говорит о паузе,
    // а не о цене графики. Развёртке лестницы нужна только догрузка: на
    // lavapipe любой кадр дольше четверти секунды. Страж судит и рывки,
    // и догрузку — долей времени ниже 30 кадров (AutoTune::SHARE_DOWN),
    // поэтому ему рывок не «занят», а догрузка — отдельно.
    const bool hitch = interval > 0.25f;
    const bool busy = uploading || hitch;

    // ---- Автонастройка: снижение выбранного по замеру ----
    //
    // Выбор игрока не трогается: кадр рисуется действующими
    // настройками — выбранными без первых tuneDepth ступеней лестницы.
    // Игрок поменял параметр пресета или выбрал «Максимум» с теми же
    // значениями (у него свои ступени) — лестница строится заново, и
    // снижение начинается с нуля: это новый выбор. Меряется время GPU
    // по меткам; без них — интервал кадра, и тогда только вниз и только
    // заметно сверх бюджета: при синхронизации с экраном и пределе
    // частоты интервал равен бюджету, и это не нехватка.
    if (!tuneStarted_ || !config::sameLadder(gs, tunedFrom_)) {
        // Развёртка мерила прежнюю лестницу: её таблица уже ни о чём.
        if (tuneStarted_ && ladderSweep_.active()) {
            ladderSweep_.stop();
            ladderSweepDone_ = true;
            settings_->graphicsLadderSweep = false;
            LOGE("развёртка лестницы: ПРОВАЛ — прервана, графику сменили; таблицы нет");
        }
        if (tuneStarted_) gs.tuneDepth = 0;
        ladder_ = config::tuneLadder(gs);
        gs.tuneDepth = std::clamp(gs.tuneDepth, 0, (i32)ladder_.size());
        tune_.reset((u32)gs.tuneDepth, (u32)ladder_.size());
        floor_.reset(0, (u32)ladder_.size());
        floorDepth_ = 0;
        tunedFrom_ = gs;
        tuneStarted_ = true;
    }
    if (lookPending_) {
        lookPending_ = false;
        lookAsked_ = false;
        lookNoCapture_ = 0;
        ctx.setFrameCapture(true);
        look_.start(ladder_, lookScenes_);
        LOGI("заметность лестницы: ступеней в лестнице: %zu, сцен: %u, снимков в сцене: %u; "
             "интерфейса нет", ladder_.size(), look_.scenes(), look_.shotsPerScene());
    }
    if (ladderSweepPending_) {
        ladderSweepPending_ = false;
        ladderSweep_.start((u32)ladder_.size());
        LOGI("развёртка лестницы: ступеней в лестнице: %zu, кругов змейкой: %u, отрезок не короче "
             "%.2f с и %u кадров", ladder_.size(), LadderSweep::ROUNDS, (double)LadderSweep::SLICE_SEC,
             LadderSweep::SLICE_FRAMES);
    }
    // Развёртки меряют кадр при заданных ими настройках, тяжёлая
    // нагрузка (исключение Р15) держит ровно выбранное: автонастройка и
    // страж на это время молчат (frameJudges; автонастройка при
    // тяжёлой нагрузке — решение автора 12 октября 2026, DECISIONS.md, Р15).
    const bool sweeping = passSweep_.active() || ladderSweep_.active() || look_.active();
    const FrameJudges judges = frameJudges(gs, sweeping, floorOn_);
    if (judges.tune) {
        const f32 budget = frameBudgetMs(targetFps_);
        const bool timed = ctx.gpuTimingAvailable() && ctx.lastGpuMs() > 0.f;
        const f32 ms = timed ? ctx.lastGpuMs() : dt * 1000.f;
        if (tune_.addFrame(ms, budget, dt, busy, timed, !timed)) {
            const i32 was = gs.tuneDepth;
            gs.tuneDepth = (i32)tune_.depth();
            tuneChanged_ = true;
            tuneNotice_ += gs.tuneDepth - was;
            ++gfx_.tuneChanges;
            const config::TuneStep& st = ladder_[(usize)std::max(was, gs.tuneDepth) - 1];
            LOGI("Графика: автонастройка — ступень %d из %zu (%s %s, медиана %s %.1f мс при бюджете %.1f мс)",
                 gs.tuneDepth, ladder_.size(), gs.tuneDepth > was ? "снижен" : "возвращён",
                 config::tuneKnobName(st.knob), timed ? "GPU" : "кадра",
                 (double)tune_.lastWindowMs(), (double)budget);
        }
    } else if (gs.tuneDepth != 0 && !ladderSweep_.active()) {
        // Выключил — выбранная графика как есть. Развёртка лестницы
        // глубину игрока не трогает: она ставит свою поверх и уходит.
        gs.tuneDepth = 0;
        tune_.reset(0, (u32)ladder_.size());
        tuneChanged_ = true;
    }
    // ---- Не меньше 30 кадров (Р15) ----
    //
    // Страховка снизу при любом положении автонастройки: показанных
    // кадров меньше 30 в секунду (средний интервал за окно, два окна
    // подряд — AutoTune::FloorRule; догрузка дольше окна — в замере) или
    // за последнюю минуту 30% времени и больше ушло на кадры медленнее
    // 30 — с догрузкой любой длины и с рывками (AutoTune::SHARE_DOWN)
    // — ступень вниз по
    // той же лестнице. Меряется интервал показанного кадра, а не время
    // GPU: порог — о том, что видит игрок, и кадр, упёршийся в
    // процессор, ниже 30 тоже опускаться не должен. Экран, который сам
    // держит кадр на 30, — не нехватка: интервал при нём ровно 33,3 мс,
    // а допуск — только на шум замера (AutoTune::FLOOR_DOWN_FRAC).
    // Назад, к выбранному, — когда интервал показывает запас
    // (AutoTune::UP_FRAC). Кадр рисуется по большей из глубин
    // автонастройки и стража; глубина стража в настройки не пишется:
    // выбор игрока в файле тот же.
    const u32 tuneDepth = gs.autoTune ? (u32)gs.tuneDepth : 0u;
    if (judges.floor) {
        const u32 was = floorDepth_;
        // Время GPU — чтобы отличить процессорную нехватку (PERF-002).
        const f32 gpuMs = ctx.gpuTimingAvailable() && ctx.lastGpuMs() > 0.f ? ctx.lastGpuMs() : 0.f;
        const u32 cpuWas = floor_.cpuShortWindows();
        const bool stepped = floor_.addFrame(interval * 1000.f, FLOOR_BUDGET_MS, interval, false, true,
                                             true, uploading, gpuMs);
        // Процессорная нехватка — в журнал, первая и раз в минуту: графику
        // страж за неё не снижает.
        if (floor_.cpuShortWindows() != cpuWas && floor_.cpuShortWindows() % 30 == 1)
            LOGI("Графика: меньше %.0f кадров, но упёрся процессор — GPU %.1f мс при кадре %.1f мс; "
                 "страж графику не снижает (окон таких %u)",
                 (double)FLOOR_FPS, (double)gpuMs, (double)floor_.lastWindowMs(), floor_.cpuShortWindows());
        if (stepped) {
            floorDepth_ = floor_.depth();
            ++gfx_.floorChanges;
            // Игроку говорят, только когда страж и правда упростил
            // кадр сверх автонастройки.
            const i32 lowered = (i32)std::max(floorDepth_, tuneDepth) -
                                (i32)std::max(was, tuneDepth);
            if (lowered > 0) floorNotice_ += lowered;
            LOGI("Графика: меньше %.0f кадров — страж %s до ступени %u из %zu (кадр в среднем %.1f мс, "
                 "ниже %.0f кадров — %.0f%% времени за минуту)",
                 (double)FLOOR_FPS, floorDepth_ > was ? "снизил" : "вернул", floorDepth_,
                 ladder_.size(), (double)floor_.lastWindowMs(), (double)FLOOR_FPS,
                 (double)(floor_.lastShare() * 100.f));
        }
    } else {
        // Страж молчит (развёртка, тяжёлая нагрузка, полигон): и глубину,
        // и замер — с нуля, чтобы после возврата не судить по старому
        // (например, по догрузке, начатой до выключения).
        floorDepth_ = 0;
        floor_.reset(0, (u32)ladder_.size());
    }
    u32 depth = std::max(tuneDepth, floorDepth_);
    if (ladderSweep_.active()) {
        // Кадр, который только что показан, рисовался прошлой глубиной;
        // метки GPU читаются с отставанием — его покрывает разгон отрезка.
        const bool timed = ctx.gpuTimingAvailable() && ctx.lastGpuMs() > 0.f;
        if (ladderSweep_.tick(dt, timed ? ctx.lastGpuMs() : dt * 1000.f, timed, uploading)) {
            ladderSweep_.report(ladder_);
            ladderSweepDone_ = true;
            // Один ключ — один замер: иначе развёртка шла бы на каждом
            // запуске, и всё это время страж 30 кадров молчал бы.
            // Сохраняет main — тем же путём, что глубину автонастройки.
            settings_->graphicsLadderSweep = false;
            tuneChanged_ = true;
        }
        depth = ladderSweep_.active() ? ladderSweep_.depth() : 0u;
    }
    effective_ = config::tuned(gs, ladder_, depth);
    // ---- Заметность ступеней (ROADMAP 3.5.2) ----
    //
    // Снимок, запрошенный прошлым кадром, — забрать; снимок готов —
    // следующая ступень рисуется уже этим кадром. Кадр покоя — снять.
    if (look_.active()) {
        vk::Context::FrameCapture cap;
        if (lookAsked_ && ctx.takeFrameCapture(cap)) {
            lookAsked_ = false;
            lookShotName_ = look_.shotName();
            if (look_.addShot(cap.rgba, cap.width, cap.height)) {
                look_.report();
                lookDone_ = true;
                settings_->graphicsLadderLook = false;
                tuneChanged_ = true;   // ключ снят — main сохранит
                ctx.setFrameCapture(false);
            }
            lookShot_ = std::move(cap.rgba);
            lookShotW_ = cap.width;
            lookShotH_ = cap.height;
        } else if (!lookAsked_ && look_.wantShot(interval, uploading || lookStreaming_)) {
            // Цепочку со снимками пересоздают — первые кадры она их не даёт.
            if (ctx.requestFrameCapture()) lookAsked_ = true;
            else if (++lookNoCapture_ > LadderLook::NO_CAPTURE_FRAMES) {
                look_.fail("цепочка показа не даёт снимков кадра");
                lookDone_ = true;
                settings_->graphicsLadderLook = false;
                tuneChanged_ = true;   // ключ снят — main сохранит
                ctx.setFrameCapture(false);
            }
        }
        if (look_.active()) effective_ = look_.settings(gs);
    }
    gfx_.tuneDepth = tuneDepth;
    gfx_.floorDepth = floorDepth_;
    gfx_.tuneSteps = (u32)ladder_.size();
    const config::GraphicsSettings& g = effective_;

    // ---- Цель сцены и MSAA ----
    const bool offscreen = config::needsSceneTarget(g) && composite_.valid();
    const u32 samples = config::msaaSamples(g.antiAliasing);
    if (ctx.configureScene(offscreen, samples, (u32)g.renderScale)) rebuildScenePipelines(ctx);
    if (!ctx.sceneOffscreen()) compositeSceneGen_ = 0;

    // ---- Динамическое разрешение ----
    //
    // Решает по времени GPU; масштаб не выше выбранного разрешения и не
    // ниже предела режима. Без него — ровно выбранное разрешение.
    u32 scale = (u32)g.renderScale;
    // Развёртки меряют заданное разрешение: динамическое на это время
    // молчит, иначе спрятало бы ступени разрешения.
    if (g.dynamicRes != config::DynamicResolution::Off && ctx.sceneOffscreen() && !sweeping) {
        dynRes_.configure(config::dynamicResMin(g), g.renderScale,
                          DynamicResolution::targetFrac(g.dynamicRes));
        if (ctx.gpuTimingAvailable() && !busy)
            scale = (u32)dynRes_.update(ctx.lastGpuMs(), frameBudgetMs(targetFps_), dt);
        else
            scale = (u32)dynRes_.scale();
    } else {
        // Выключено — забыть масштаб и сглаженное время: они считались
        // для прежних настроек, и включённое снова начинало бы не с
        // выбранного разрешения, а с того, где остановилось.
        dynRes_ = DynamicResolution{};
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
    std::vector<vk::GraphicsPipeline*> pipes = {
        &voxelPipeline_, &voxelBlendPipeline_,
        &skybox_.pipeline(), &blockOutline_.pipeline(),
        &floraRenderer_.pipeline(),
    };
    if (layer_) layer_->scenePipelines(pipes);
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
        // Модели слоя — теми же экземплярами, что и в проходе сцены
        // (SceneLayer::renderShadow).
        if (shadowModelPipe_.valid() && layer_)
            gfx_.shadowModels = layer_->renderShadow(cmd, shadowModelPipe_.handle(),
                                                     shadowModelPipe_.layout(), ds, i);
        shadowMap_.end(cmd);
    }
    gfx_.shadowCascades = shadowSetup_.count;
    gfx_.shadowFlora = floraRenderer_.shadowInstanceCount();
}

void RenderSystem::shutdown() {
    composite_.destroy();
    shadowTerrainPipe_.destroy();
    shadowFloraPipe_.destroy();
    shadowModelPipe_.destroy();
    shadowMap_.destroy();
    floraRenderer_.destroy();
    if (layer_) layer_->destroy();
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
