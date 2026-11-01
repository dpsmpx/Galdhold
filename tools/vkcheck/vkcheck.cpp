/**
 * @file vkcheck.cpp
 * @brief Настоящий Vulkan на хосте: те же шейдеры и тот же конвейер,
 *        что в APK, только без устройства и без экрана.
 *
 * Зачем отдельный инструмент. Программный растеризатор (был прежде
 * отдельным офлайн-инструментом) проверяет мешер и ничего не знает ни
 * про SPIR-V, ни про формат вершины, ни про состояние конвейера. То
 * есть ровно про ту половину рендера, где ошибки и живут, он молчит.
 * Здесь наоборот: берутся
 * настоящие .spv из assets, настоящий vk::GraphicsPipeline, настоящий
 * проход рендера и настоящая раскладка вершин, а кадр рисуется в
 * память через программную реализацию Vulkan (lavapipe).
 *
 * Слой проверки включён всегда: каждое его сообщение — провал.
 */
#include "vk/vk_context.h"
#include "vk/vk_buffer.h"
#include "vk/vk_pipeline.h"
#include "vk/vk_shader.h"
#include "vk/vk_descriptors.h"
#include "render/mesh_builder.h"
#include "render/camera.h"
#include "render/lights.h"
#include "render/voxel_pipeline.h"
#include "render/flora_models.h"
#include "render/flora_renderer.h"
#include "render/creature_models.h"
#include "render/precip_instances.h"
#include "render/outline_mesh.h"
#include "render/shadow_map.h"
#include "render/shadow_cascades.h"
#include "render/composite.h"
#include "render/graphics_ubo.h"
#include "vk/vk_scene_target.h"
#include "config/graphics.h"
#include "entity/showcase.h"
#include "entity/locomotion.h"
#include "items/item_def.h"
#include "items/item_models.h"
#include "world/flora.h"
#include "world/day_cycle.h"
#include "world/chunk.h"
#include "world/block_types.h"
#include "platform/dir_assets.h"
#include "data/toml.h"
#include "world/terrain.h"
#include "world/features.h"
#include "world/start_marker.h"
#include "present/scene.h"
#include "core/orientation.h"
#include "present/script.h"
#include "../presentstate/present_state.h"
#include "combat/weapon.h"
#include "combat/swing.h"
#include "entity/mob_rigs.h"
#include "mobs/mob_def.h"
#include "npc/npc_def.h"
#include "npc/npc_rig.h"
#include "player/player_rig.h"

#include <chrono>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <cmath>
#include <cstdlib>
#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

// ------------------------------------------------------------
// Ассеты: ShaderCache читает их через platform::Assets — на хосте из
// каталога assets (platform::DirAssets), тем же путём загрузки
// шейдера, что и в игре.
// ------------------------------------------------------------
static std::string g_assetRoot = "app/src/main/assets/";
static std::string g_debugRoot;   ///< шейдеры самого инструмента

extern "C" {
// Журнал Android на хосте: строки идут в stdout. Настоящие стволы
// hostcheck брать нельзя — там заглушен и весь Vulkan.
int __android_log_print(int, const char* tag, const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    std::printf("  [%s] ", tag);
    std::vprintf(fmt, ap);
    std::printf("\n");
    va_end(ap);
    return 0;
}

}

// ------------------------------------------------------------
namespace {

int g_validationErrors = 0;

VKAPI_ATTR VkBool32 VKAPI_CALL dbgCb(
        VkDebugUtilsMessageSeverityFlagBitsEXT sev,
        VkDebugUtilsMessageTypeFlagsEXT,
        const VkDebugUtilsMessengerCallbackDataEXT* d, void*)
{
    if (sev & (VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT |
               VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)) {
        ++g_validationErrors;
        std::printf("  [слой] %s: %s\n",
                    d->pMessageIdName ? d->pMessageIdName : "?", d->pMessage);
    }
    return VK_FALSE;
}

#define VKOK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { \
    std::printf("vkcheck: %s -> %d (%s:%d)\n", #x, (int)r_, __FILE__, __LINE__); \
    return 1; } } while (0)

u32 memType(VkPhysicalDevice p, u32 bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(p, &mp);
    for (u32 i = 0; i < mp.memoryTypeCount; ++i)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
    return 0xFFFFFFFFu;
}

// Освещение кадра без --time. Числа — те, что стояли всегда, чтобы
// прежние снимки повторялись байт в байт; время кадра — ноль.
constexpr f32 SUN_X = 0.35f, SUN_Y = 0.78f, SUN_Z = 0.25f;
constexpr f32 SKY_R = 0.55f, SKY_G = 0.72f, SKY_B = 0.92f;
constexpr f32 SKY_LIGHT      = 1.0f;
constexpr f32 TIME_OF_DAY    = 0.3f;
constexpr f32 FRAME_TIME_SEC = 0.0f;

} // namespace

int main(int argc, char** argv) {
    // Содержимое игры — до первого мира: только то, что снимку нужно
    // (у инструмента свой список исходников, звука в нём нет).
    world::registerBlockTypes();
    render::registerFloraContent();
    // Оружие, предметы, виды мобов и жителей — из файлов контента, как
    // в игре (ролик рисует их; ссылаются они друг на друга по именам).
    {
        const platform::DirAssets gameData({ "app/src/main/data" });
        data::Errors err;
        combat::WeaponRegistry::load(gameData, err);
        items::ItemRegistry::load(gameData, err);
        mobs::MobRegistry::load(gameData, err);
        npc::NpcRegistry::load(gameData, err);
        if (!err.ok()) {
            err.report("vkcheck");
            return 1;
        }
    }
    int   W = 900, H = 560;
    u64   seed = 12648430;
    float px = 33.6f, pz = -2.7f, height = 5.f, yaw = 1.2f, pitch = -0.10f;
    int   viewDist = 7;          // чанков, как в настройках игры
    int   debugMode = -1;
    const char* cull = "";
    int   oneTri = -1;
    bool  assertSolid = false;
    // Зерно крапчатости блоков. По умолчанию — зерно мира, как в
    // игре. Отдельным ключом его можно развести с зерном мира и
    // получить ТОТ ЖЕ рельеф с другой крапчатостью: иначе «цвет
    // зависит от зерна» не отличить от «мир стал другим».
    u64   tintSeed = 0;
    bool  tintGiven = false;
    // С чем сверить получившийся кадр. Утверждения вида «два кадра
    // совпадают» и «два кадра различаются чуть-чуть» — про пару
    // кадров, и проверяются только попиксельно.
    const char* diffPath = nullptr;
    // Мобильный GPU исполняет mediump как 16-битное число, а
    // программная реализация — как 32-битное. Ключ включает настоящую
    // половинную точность: шейдеры подсовываются пропущенные через
    // spirv-opt --convert-relaxed-to-half, а устройство должно уметь
    // shaderFloat16.
    bool  fp16 = false;
    // Тот же отладочный вид, что включается в игре ключом
    // debug_shading: номер едет в свободной компоненте screenSize.z,
    // и шейдер игры разбирает его сам.
    int   shading = 0;
    // Время суток, [0,1): 0 — полночь, 0.5 — полдень. Без ключа
    // солнце стоит там же, где стояло всегда, и прежние снимки
    // повторяются байт в байт.
    float timeOfDay = 0.f;
    bool  timeGiven = false;
    // Витрина существ: весь ряд моделей — мобы, жители, игрок, — те же
    // меши и тот же конвейер, что в игре. --showcase <фаза шага>.
    bool  showcase = false;
    float showcasePhase = 0.f;
    float showcaseZ = 6.f;
    // Камера витрины относительно середины первого ряда: отступ назад,
    // высота, наклон и сдвиг вбок; с какой модели начинать ряд.
    float showBack = 8.5f, showUp = 3.2f, showPitch = -0.22f, showSide = 0.f;
    int   showFirst = 0;
    bool  camGiven = false;
    int   bestTri = -1, bestMesh = -1;
    float bestArea = 0.f;
    u32   bestFace = 0;
    const char* out = "build/vkcheck/frame.ppm";
    float cloud = 0.f, rain = 0.f, rainbow = 0.f, windX = 0.f, windZ = 0.f;
    bool  weatherGiven = false;
    // Небо по умолчанию НЕ рисуется: фон заливается ровным цветом,
    // иначе счёт «пикселей, отличных от фона» потерял бы смысл. Но
    // сам шейдер неба — самый дорогой в кадре и единственный, где
    // живут тучи и радуга, и посмотреть на него было нечем.
    bool  drawSky = false;
    // Факел в руке. Светит из точки камеры; без ключа источников нет
    // вовсе, и прежние снимки повторяются байт в байт.
    float torch = 0.f;
    // Поставленные факелы: столбцы (x, z), факел встаёт на землю —
    // рисуется моделью предмета, как в игре (--torch-at x z, можно
    // несколько раз).
    std::vector<glm::ivec2> torchAt;
    // Знак начала пути (--start-marker village|well): межа к стартовой
    // деревне или полевой колодец — тем же планом, что у игры, у
    // точки появления этого зерна; камера — из-за спины на знак.
    const char* startMarker = nullptr;
    // Факел на стене (--torch-wall x z): за ним, в столбце z + 1,
    // встаёт каменная стена в три блока шириной и четыре высотой —
    // лицом к камере витрины, что смотрит в +Z; факел — у неё, на
    // третьем блоке над землёй, без пола под собой: висит в скобе
    // (world::torchWall).
    std::vector<glm::ivec2> torchWallAt;
    // Брошенный предмет (--drop номер): лежит на земле перед витриной,
    // как подбираемое в игре (render::ItemRenderer) — моделью предмета,
    // парит на PICKUP_HOVER.
    int dropItem = 0;
    // Что держат в руке первые три фигуры витрины (номер предмета):
    // по умолчанию меч; факел держат стоймя.
    int holdItem = 0;
    // Растения: модели, сборка кадра и шейдер — те же, что в игре.
    // Выключаются ключом --flora 0: сравнить «до» и «после».
    bool  drawFlora = true;
    // Взгляд прямо на светило: небо проверяется глазами, и искать
    // солнце перебором yaw/pitch незачем.
    const char* look = "";
    // Замер кадра целиком: команда отправляется N раз, берётся лучшее
    // время от отправки до забора. Считает процессор (lavapipe) —
    // переносится доля, а не миллисекунды.
    int   repeat = 1;
    // Осадки: сетка капель перед камерой, тем же конвейером свечения и
    // тем же построением инстансов, что в игре, и в том же месте кадра —
    // после неба и воды. --precip-before-sky рисует их там, где они
    // стояли до исправления (до неба): проверка обязана видеть разницу.
    const char* precip = "";
    // Рамка блока под прицелом: --outline x y z, та же геометрия и тот
    // же конвейер, что в игре (render/outline_mesh.h). --outline-mine —
    // набитая доля удара, --outline-refused — вспышка отказа.
    bool outlineGiven = false;
    glm::ivec3 outlineAt{0};
    int outlineH = 1;
    float outlineMine = 0.f;
    bool outlineRefused = false;
    bool outlineAim = false;   ///< рамка на блок в центре кадра
    bool  precipBeforeSky = false;
    // Режимы графики — тем же кодом, что в игре (config/graphics.h).
    // По умолчанию — как игра рисовала до раздела «Графика»: прежние
    // кадры повторяются байт в байт. Значения по умолчанию у игры —
    // пресет High (тени, MSAA); база замера своя и задана здесь явно,
    // а режимы включаются ключами.
    config::GraphicsSettings gfx;
    gfx.shadows      = config::ShadowQuality::Off;
    gfx.antiAliasing = config::AntiAliasing::Off;
    // Кадр презентации: мир ролика с правками сцены, камера, небо и
    // погода — из сценария в момент t (present/script.h). Те же числа,
    // что у игры, — ради них сценарий и сцена и живут без мира и
    // видеокарты. --present <t> или --present-shot <кадр> <доля>.
    //
    // --present-state <файл> — кадр прогретого живого мира ролика
    // (DECISIONS Р22): его пишет tools/presentstate — камера и небо,
    // блоки, которыми мир разошёлся с генератором (добытое, факелы), и
    // существа, герой, лежащие предметы, собранные рендерами игры.
    bool  presentMode = false;
    float presentT = 0.f;
    std::string presentStatePath;
    present_state::State presentState;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> const char* { return (i + 1 < argc) ? argv[++i] : "0"; };
        if      (a == "--size")   { W = atoi(next()); H = atoi(next()); }
        else if (a == "--seed")   seed = (u64)strtoull(next(), nullptr, 10);
        else if (a == "--pos")    { px = (float)atof(next()); pz = (float)atof(next()); camGiven = true; }
        else if (a == "--height") { height = (float)atof(next()); camGiven = true; }
        else if (a == "--yaw")    { yaw = (float)atof(next()); camGiven = true; }
        else if (a == "--pitch")  { pitch = (float)atof(next()); camGiven = true; }
        else if (a == "--viewdist") viewDist = atoi(next());
        else if (a == "--out")    out = next();
        else if (a == "--assets") g_assetRoot = std::string(next()) + "/";
        else if (a == "--debug-assets") g_debugRoot = std::string(next()) + "/";
        else if (a == "--debug") debugMode = atoi(next());
        else if (a == "--cull")  cull = next();
        else if (a == "--onetri") oneTri = atoi(next());
        else if (a == "--assert-solid") assertSolid = true;
        else if (a == "--tintseed") { tintSeed = (u64)strtoull(next(), nullptr, 10); tintGiven = true; }
        else if (a == "--diff")     diffPath = next();
        else if (a == "--fp16") fp16 = true;
        else if (a == "--shading") shading = atoi(next());
        else if (a == "--time")    { timeOfDay = (float)atof(next()); timeGiven = true; }
        // Погода: её видно только глазами, а глаза здесь — настоящий
        // кадр. Без этого тучи и радуга проверялись бы только тем,
        // что шейдер собрался.
        else if (a == "--sky")     drawSky = atoi(next()) != 0;
        else if (a == "--cloud")   { cloud = (float)atof(next()); weatherGiven = true; }
        else if (a == "--rain")    { rain = (float)atof(next()); weatherGiven = true; }
        else if (a == "--rainbow") { rainbow = (float)atof(next()); weatherGiven = true; }
        else if (a == "--wind")    { windX = (float)atof(next()); windZ = (float)atof(next()); weatherGiven = true; }
        // Свет от факела видно только глазами, а глаза здесь — кадр.
        else if (a == "--torch")   torch = (float)atof(next());
        else if (a == "--start-marker") startMarker = next();
        else if (a == "--torch-at") { const int x = atoi(next()); torchAt.push_back({ x, atoi(next()) }); }
        else if (a == "--torch-wall") { const int x = atoi(next()); torchWallAt.push_back({ x, atoi(next()) }); }
        else if (a == "--drop")    dropItem = atoi(next());
        else if (a == "--hold")    holdItem = atoi(next());
        else if (a == "--flora")   drawFlora = atoi(next()) != 0;
        else if (a == "--look")    look = next();
        else if (a == "--repeat")  repeat = std::max(1, atoi(next()));
        else if (a == "--showcase") { showcase = true; showcasePhase = (float)atof(next()); }
        else if (a == "--showcase-z") showcaseZ = (float)atof(next());
        else if (a == "--showcase-view") {
            showBack = (float)atof(next()); showUp = (float)atof(next());
            showPitch = (float)atof(next()); showSide = (float)atof(next());
        }
        else if (a == "--showcase-first") showFirst = atoi(next());
        else if (a == "--precip") precip = next();
        else if (a == "--outline") {
            outlineGiven = true;
            outlineAt.x = atoi(next()); outlineAt.y = atoi(next()); outlineAt.z = atoi(next());
        }
        else if (a == "--outline-aim")     { outlineGiven = true; outlineAim = true; }
        else if (a == "--outline-h")       outlineH = std::max(1, atoi(next()));
        else if (a == "--outline-mine")    outlineMine = (float)atof(next());
        else if (a == "--outline-refused") outlineRefused = true;
        // Уровень графики целиком — тем же набором, что пресет игры
        // (config::applyPreset): опорные кадры (tools/vkcheck/refs.py)
        // снимают сцену на каждом уровне. Ключи режимов после него
        // меняют набор дальше.
        else if (a == "--preset") {
            const char* v = next();
            if (!config::fromKey(v, gfx.preset) || gfx.preset == config::GraphicsPreset::Custom) {
                std::printf("vkcheck: пресет %s? (low, medium, high)\n", v); return 2;
            }
            config::applyPreset(gfx);
        }
        else if (a == "--shadows") {
            const char* v = next();
            if (!config::fromKey(v, gfx.shadows)) { std::printf("vkcheck: тени %s?\n", v); return 2; }
        }
        else if (a == "--msaa") {
            const int m = atoi(next());
            gfx.antiAliasing = m >= 4 ? config::AntiAliasing::Msaa4
                             : m >= 2 ? config::AntiAliasing::Msaa2 : config::AntiAliasing::Off;
        }
        else if (a == "--fxaa") { if (atoi(next())) gfx.antiAliasing = config::AntiAliasing::Fxaa; }
        else if (a == "--scale") gfx.renderScale = atoi(next());
        else if (a == "--sky-quality") {
            const char* v = next();
            if (!config::fromKey(v, gfx.sky)) { std::printf("vkcheck: небо %s?\n", v); return 2; }
        }
        else if (a == "--live-water") {
            // Живая вода — тумблер тяжёлой нагрузки: с ним и кнопка.
            gfx.heavyLiveWater = atoi(next()) != 0;
            gfx.heavyLoad = gfx.heavyLiveWater;
        }
        else if (a == "--ao") {
            const char* v = next();
            if (!config::fromKey(v, gfx.ao)) { std::printf("vkcheck: углы %s?\n", v); return 2; }
        }
        else if (a == "--brightness") gfx.brightness = (float)atof(next());
        else if (a == "--fov") gfx.fov = (float)atof(next());
        else if (a == "--precip-before-sky") precipBeforeSky = true;
        else if (a == "--present") { presentMode = true; presentT = (float)atof(next()); }
        else if (a == "--present-state") { presentMode = true; presentStatePath = next(); }
        else if (a == "--present-shot") {
            presentMode = true;
            const u32 k = (u32)std::max(0, atoi(next()));
            const float f = (float)atof(next());
            const u32 n = present::shotCount();
            presentT = present::shotStart(k % n) + present::shots()[k % n].hold * f;
        }
        else { std::printf("vkcheck: неизвестный ключ %s\n", a.c_str()); return 2; }
    }

    gfx.clamp();

    // Мир ролика: зерно и середина сцены — его, небо рисуется всегда
    // (в ролике оно в каждом кадре).
    present::Sample presentS;
    if (presentMode) {
        presentS = present::sample(presentT);
        presentT = std::fmod(std::max(presentT, 0.f), present::totalDuration());
        if (!presentStatePath.empty()) {
            if (!present_state::read(presentStatePath, presentState)) {
                std::printf("vkcheck: не прочитать кадр живого мира %s\n", presentStatePath.c_str());
                return 2;
            }
            const present_state::State& st = presentState;
            presentS = present::Sample{};
            presentS.shot = st.shot;
            presentS.local = st.local;
            presentS.eye = { st.eye[0], st.eye[1], st.eye[2] };
            presentS.yaw = st.yaw;
            presentS.pitch = st.pitch;
            presentS.timeOfDay = st.timeOfDay;
            presentS.cloud = st.cloud;
            presentS.rain = st.rain;
            presentS.rainbow = st.rainbow;
            std::printf("vkcheck: живой мир ролика — кадр %u, %.1f с показа; блоков иначе, чем у "
                        "генератора, %zu; мешей %zu, экземпляров %zu\n",
                        st.shot, (double)st.local, st.cells.size(), st.meshes.size(), st.instances.size());
        }
        seed = present::SCENE_SEED;
        px = present::CENTER_X;
        pz = present::CENTER_Z;
        drawSky = true;
        camGiven = true;
        std::printf("vkcheck: презентация — t %.2f из %.2f, кадр %u%s, доля ролика %.3f\n",
                    (double)presentT, (double)present::totalDuration(), presentS.shot,
                    presentS.transition ? " (переход)" : "", (double)presentS.progress);
    }

    // ---- инстанс со слоем проверки ----
    const char* layers[] = { "VK_LAYER_KHRONOS_validation" };
    const char* exts[]   = { VK_EXT_DEBUG_UTILS_EXTENSION_NAME };

    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "vkcheck";
    app.apiVersion       = VK_API_VERSION_1_1;   // та же версия, что просит игра

    VkDebugUtilsMessengerCreateInfoEXT dbg{
        VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    dbg.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                          VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    dbg.messageType     = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                          VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                          VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    dbg.pfnUserCallback = dbgCb;

    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo        = &app;
    ici.enabledLayerCount       = 1;
    ici.ppEnabledLayerNames     = layers;
    ici.enabledExtensionCount   = 1;
    ici.ppEnabledExtensionNames = exts;
    ici.pNext                   = &dbg;

    VkInstance inst;
    VKOK(vkCreateInstance(&ici, nullptr, &inst));
    {
        auto mk = (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(
            inst, "vkCreateDebugUtilsMessengerEXT");
        VkDebugUtilsMessengerEXT m;
        if (mk) mk(inst, &dbg, nullptr, &m);
    }

    u32 n = 0;
    vkEnumeratePhysicalDevices(inst, &n, nullptr);
    if (!n) { std::printf("vkcheck: нет устройств Vulkan\n"); return 1; }
    std::vector<VkPhysicalDevice> devs(n);
    vkEnumeratePhysicalDevices(inst, &n, devs.data());
    VkPhysicalDevice phys = devs[0];
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(phys, &props);
    std::printf("vkcheck: %s (API %u.%u)\n", props.deviceName,
                VK_VERSION_MAJOR(props.apiVersion), VK_VERSION_MINOR(props.apiVersion));

    u32 qn = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(phys, &qn, nullptr);
    std::vector<VkQueueFamilyProperties> qs(qn);
    vkGetPhysicalDeviceQueueFamilyProperties(phys, &qn, qs.data());
    u32 fam = 0;
    for (u32 i = 0; i < qn; ++i) if (qs[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { fam = i; break; }

    float prio = 1.f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = fam; qci.queueCount = 1; qci.pQueuePriorities = &prio;
    VkPhysicalDeviceFeatures feats{};
    feats.samplerAnisotropy = VK_TRUE;
    feats.fillModeNonSolid  = VK_TRUE;
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1; dci.pQueueCreateInfos = &qci;
    dci.pEnabledFeatures = &feats;
    VkPhysicalDeviceShaderFloat16Int8FeaturesKHR f16{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES_KHR};
    const char* f16Exts[] = { VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME };
    if (fp16) {
        f16.shaderFloat16 = VK_TRUE;
        dci.pNext = &f16;
        dci.enabledExtensionCount   = 1;
        dci.ppEnabledExtensionNames = f16Exts;
    }
    VkDevice dev;
    VKOK(vkCreateDevice(phys, &dci, nullptr, &dev));
    VkQueue queue;
    vkGetDeviceQueue(dev, fam, 0, &queue);

    // ---- цели вывода: те же форматы, что на устройстве ----
    const VkFormat COLOR = VK_FORMAT_R8G8B8A8_UNORM;
    const VkFormat DEPTH = VK_FORMAT_D32_SFLOAT;

    auto makeImage = [&](VkFormat fmt, VkImageUsageFlags usage, VkImageAspectFlags aspect,
                         VkImage& img, VkDeviceMemory& mem, VkImageView& view) -> bool {
        VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ii.imageType = VK_IMAGE_TYPE_2D; ii.format = fmt;
        ii.extent = { (u32)W, (u32)H, 1 };
        ii.mipLevels = 1; ii.arrayLayers = 1;
        ii.samples = VK_SAMPLE_COUNT_1_BIT; ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.usage = usage; ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (vkCreateImage(dev, &ii, nullptr, &img) != VK_SUCCESS) return false;
        VkMemoryRequirements req; vkGetImageMemoryRequirements(dev, img, &req);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = memType(phys, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (vkAllocateMemory(dev, &ai, nullptr, &mem) != VK_SUCCESS) return false;
        vkBindImageMemory(dev, img, mem, 0);
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = img; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = fmt;
        vi.subresourceRange.aspectMask = aspect;
        vi.subresourceRange.levelCount = 1; vi.subresourceRange.layerCount = 1;
        return vkCreateImageView(dev, &vi, nullptr, &view) == VK_SUCCESS;
    };

    VkImage colorImg, depthImg; VkDeviceMemory colorMem, depthMem;
    VkImageView colorView, depthView;
    if (!makeImage(COLOR, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT, colorImg, colorMem, colorView)) return 1;
    if (!makeImage(DEPTH, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                   VK_IMAGE_ASPECT_DEPTH_BIT, depthImg, depthMem, depthView)) return 1;

    // ---- проход рендера: ровно тот, что строит vk::Context ----
    VkRenderPass rp;
    if (!vk::createVoxelRenderPass(dev, COLOR, DEPTH, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, &rp)) {
        std::printf("vkcheck: проход рендера не создан\n"); return 1;
    }

    VkImageView atts[2] = { colorView, depthView };
    VkFramebufferCreateInfo fbi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fbi.renderPass = rp; fbi.attachmentCount = 2; fbi.pAttachments = atts;
    fbi.width = (u32)W; fbi.height = (u32)H; fbi.layers = 1;
    VkFramebuffer fb;
    VKOK(vkCreateFramebuffer(dev, &fbi, nullptr, &fb));

    // ---- конвейер: настоящие шейдеры и настоящее описание ----
    platform::DirAssets assets({ g_assetRoot, g_debugRoot });
    vk::ShaderCache shaders;
    shaders.init(dev, &assets);
    vk::DescriptorSet desc;
    if (!desc.create(dev, 1)) { std::printf("vkcheck: дескрипторы\n"); return 1; }

    vk::Buffer ubo;
    if (!ubo.create(dev, phys, sizeof(render::CameraUbo), vk::BufferUsage::Uniform, true)) return 1;
    desc.bindUbo(0, ubo.handle(), sizeof(render::CameraUbo));

    // ---- карта теней: та же, что в игре; без теней — заглушка ----
    const u32 shadowLayers = config::shadowCascades(gfx.shadows);
    const u32 shadowSize   = config::shadowMapSize(gfx.shadows);
    render::ShadowMap shadowMap;
    if (!shadowMap.create(dev, phys, shadowLayers ? shadowSize : 1u, shadowLayers ? shadowLayers : 1u)) {
        std::printf("vkcheck: карта теней не создана\n");
        return 1;
    }
    desc.bindShadow(0, shadowMap.arrayView(), shadowMap.sampler());
    vk::GraphicsPipeline shadowTerrainPipe, shadowFloraPipe, shadowModelPipe;
    if (shadowLayers) {
        if (!shadowTerrainPipe.create(dev, shaders, render::shadowTerrainDesc(
                shadowMap.renderPass(), desc.layout(), shadowMap.format())) ||
            !shadowFloraPipe.create(dev, shaders, render::shadowFloraDesc(
                shadowMap.renderPass(), desc.layout(), shadowMap.format())) ||
            !shadowModelPipe.create(dev, shaders, render::shadowModelDesc(
                shadowMap.renderPass(), desc.layout(), shadowMap.format()))) {
            std::printf("vkcheck: конвейеры теней\n");
            return 1;
        }
    }

    // ---- кадр сцены: своя картинка, как в игре, когда она нужна ----
    //
    // Внутреннее разрешение, MSAA и FXAA рисуют сцену в промежуточную
    // картинку (vk::SceneTarget) и сводят её в кадр (render::CompositePass)
    // — теми же классами, что и игра. Без них — прямо в кадр, как раньше.
    const bool offscreen = config::needsSceneTarget(gfx);
    vk::SceneTarget scene;
    if (offscreen && !scene.create(dev, phys, COLOR, DEPTH, { (u32)W, (u32)H },
                                   (u32)gfx.renderScale, config::msaaSamples(gfx.antiAliasing))) {
        std::printf("vkcheck: ПРОВАЛ — картинка сцены не создана\n");
        return 1;
    }
    const VkRenderPass sceneRp = offscreen ? scene.renderPass() : rp;
    const u32 sceneSamples = offscreen ? scene.samples() : 1u;
    const VkExtent2D sceneExt = offscreen ? scene.extentFor((u32)gfx.renderScale)
                                          : VkExtent2D{ (u32)W, (u32)H };
    render::CompositePass composite;
    if (offscreen) {
        if (!composite.init(dev, shaders, rp, DEPTH)) {
            std::printf("vkcheck: ПРОВАЛ — сведение кадра не создано\n");
            return 1;
        }
        composite.bindScene(scene.colorView(), scene.sampler());
    }
    std::printf("vkcheck: графика — сцена %ux%u (%d%%) на кадре %dx%d, %s, отсчётов %u, "
                "FXAA %d, тени %s (каскадов %u, карта %u), небо %s, живая вода %s, углы %s, "
                "яркость %.2f, угол %.0f\n",
                sceneExt.width, sceneExt.height, gfx.renderScale, W, H,
                offscreen ? "своя картинка" : "прямо в кадр", sceneSamples,
                gfx.antiAliasing == config::AntiAliasing::Fxaa ? 1 : 0,
                config::toKey(gfx.shadows), shadowLayers, shadowLayers ? shadowSize : 0u,
                config::toKey(gfx.sky), gfx.liveWater() ? "да" : "нет", config::toKey(gfx.ao),
                (double)gfx.brightness, (double)gfx.fov);

    vk::GraphicsPipeline opaquePipe, blendPipe;
    {
        vk::PipelineDesc d = render::voxelPipelineDesc(sceneRp, desc.layout(), DEPTH);
        d.samples = sceneSamples;
        if (!std::strcmp(cull, "none"))  d.cullMode = VK_CULL_MODE_NONE;
        if (!std::strcmp(cull, "front")) d.cullMode = VK_CULL_MODE_FRONT_BIT;
        if (!std::strcmp(cull, "back"))  d.cullMode = VK_CULL_MODE_BACK_BIT;
        if (!std::strcmp(cull, "ccw"))   d.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        char dbgName[64];
        if (debugMode >= 0) {
            std::snprintf(dbgName, sizeof(dbgName), "shaders/debug%d.frag.spv", debugMode);
            d.fragName = dbgName;   // вершинный шейдер остаётся игровым
        }
        if (!opaquePipe.create(dev, shaders, d)) { std::printf("vkcheck: конвейер\n"); return 1; }
        render::makeVoxelBlendDesc(d);
        if (!blendPipe.create(dev, shaders, d)) { std::printf("vkcheck: конвейер (вода)\n"); return 1; }
    }

    // Небо — тот же конвейер, что у render::Skybox: полноэкранный
    // треугольник, проверка глубины без записи.
    vk::GraphicsPipeline skyPipe;
    if (drawSky) {
        vk::PipelineDesc d{};
        d.renderPass   = sceneRp;
        d.samples      = sceneSamples;
        d.descLayout   = desc.layout();
        d.vertName     = "shaders/sky.vert.spv";
        d.fragName     = "shaders/sky.frag.spv";
        d.depthFormat  = DEPTH;
        d.cullMode     = VK_CULL_MODE_NONE;
        d.depthTest    = true;
        d.depthWrite   = false;
        d.blend        = false;
        d.bindings     = nullptr;
        d.bindingCount = 0;
        d.attrs        = nullptr;
        d.attrCount    = 0;
        if (!skyPipe.create(dev, shaders, d)) {
            std::printf("vkcheck: конвейер неба\n");
            return 1;
        }
    }

    // ---- мир: тот же генератор и тот же мешер ----
    world::blocks();
    world::TerrainGenerator gen(seed);
    // Знак — тем же путём, что при создании мира в игре
    // (game::WorldSession::build): точка появления по настоящим вокселям, потом план.
    world::StartMarker marker;
    if (startMarker) {
        world::SpawnVoxelProbe probe(gen, seed);
        world::StartPoint start = world::startPointOf(gen, seed, probe);
        const glm::vec3 sp = start.spawn;
        marker = std::move(start.marker);
        // Колодец — как в мире без стартовой деревни: план без неё.
        if (!std::strcmp(startMarker, "well"))
            marker = world::startMarkerPlan(gen, seed, sp, nullptr,
                                            [&probe](i32 x, i32 y, i32 z) { return probe.block(x, y, z); });
        std::printf("vkcheck: появление (%.1f %.1f %.1f), знак %s в (%d %d %d), блоков %zu\n",
                    (double)sp.x, (double)sp.y, (double)sp.z, world::startMarkerKindName(marker.kind),
                    marker.at.x, marker.at.y, marker.at.z, marker.blocks.size());
        if (!camGiven && marker.kind != world::StartMarkerKind::None) {
            glm::vec2 u{ (float)marker.at.x + 0.5f - sp.x, (float)marker.at.z + 0.5f - sp.z };
            u = glm::length(u) > 0.01f ? glm::normalize(u) : glm::vec2(0.f, 1.f);
            px = sp.x - u.x * 4.f;
            pz = sp.z - u.y * 4.f;
            yaw = std::atan2(u.x, u.y);
            height = 3.f;
            pitch = -0.18f;
        }
    }
    present::Edits presentEdits;
    if (presentMode) presentEdits = present::buildEdits();
    // Радиус в чанках — как дальность прорисовки в игре.
    const int R = viewDist;
    // lb — свет светильников у вершин (render::VoxelLight), второй поток
    // конвейера террейна; у чанка без света — нули, как в игре.
    struct Mesh { vk::Buffer vb, lb, ib; u32 opaque = 0, total = 0; glm::vec3 origin{0}; };
    std::vector<Mesh> meshes;
    std::vector<std::shared_ptr<world::Chunk>> chunks;
    std::vector<world::TerrainGenerator::Column> cols;
    const i32 pcx = (i32)std::floor(px / (float)world::CHUNK_SIZE);
    const i32 pcz = (i32)std::floor(pz / (float)world::CHUNK_SIZE);
    for (i32 cz = pcz - R; cz <= pcz + R; ++cz)
        for (i32 cx = pcx - R; cx <= pcx + R; ++cx) {
            auto c = std::make_shared<world::Chunk>();
            c->coord = { cx, 0, cz };
            world::computeChunkColumns(gen, cx, cz, cols);
            world::generateChunkVoxels(*c, gen, cols.data(), seed);
            // Высоты поверхности — как их пишет ChunkManager: из тех
            // же колонок. По ним ролик ставит актёров на землю.
            for (i32 x = 0; x < world::CHUNK_SIZE; ++x)
                for (i32 z = 0; z < world::CHUNK_SIZE; ++z)
                    c->surfaceY[(usize)x * world::CHUNK_SIZE + z] =
                        (i16)cols[(usize)x * world::CHUNK_SIZE + z].surface;
            // Площадки сцены — той же функцией, что источник правок
            // мира ролика в игре.
            if (presentMode) present::applyEdits(presentEdits, world::ChunkCoord{ cx, cz }, *c);
            c->generated.store(true);
            chunks.push_back(c);
        }
    auto findChunk = [&](i32 cx, i32 cz) -> const world::Chunk* {
        for (auto& c : chunks) if (c->coord.x == cx && c->coord.z == cz) return c.get();
        return nullptr;
    };
    // Блок мира по мировым координатам — для правок до мешера.
    auto worldCell = [&](i32 x, i32 y, i32 z) -> u16* {
        if (y < 0 || y >= world::CHUNK_SIZE_Y) return nullptr;
        const i32 cx = (i32)std::floor((float)x / (float)world::CHUNK_SIZE);
        const i32 cz = (i32)std::floor((float)z / (float)world::CHUNK_SIZE);
        for (auto& ch : chunks)
            if (ch->coord.x == cx && ch->coord.z == cz)
                return &ch->draft()[(usize)world::chunkIndex(x - cx * world::CHUNK_SIZE, y,
                                                             z - cz * world::CHUNK_SIZE)];
        return nullptr;
    };
    auto groundOf = [&](i32 x, i32 z) -> i32 {
        for (i32 y = world::CHUNK_SIZE_Y - 2; y > 0; --y) {
            const u16* v = worldCell(x, y, z);
            if (v && *v != world::AIR) return y;
        }
        return -1;
    };
    // Факелы — на первый воздух над землёй своего столбца, до мешера.
    for (const glm::ivec2& t : torchAt) {
        const i32 g = groundOf(t.x, t.y);
        if (g < 0) continue;
        *worldCell(t.x, g + 1, t.y) = world::TORCH;
        std::printf("vkcheck: факел в (%d %d %d)\n", t.x, g + 1, t.y);
    }
    for (const glm::ivec2& t : torchWallAt) {
        const i32 g = groundOf(t.x, t.y);
        if (g < 0) continue;
        for (i32 dx = -1; dx <= 1; ++dx)
            for (i32 y = g - 1; y <= g + 4; ++y)
                if (u16* v = worldCell(t.x + dx, y, t.y + 1)) *v = world::STONE;
        if (u16* v = worldCell(t.x, g + 3, t.y)) *v = world::TORCH;
        std::printf("vkcheck: факел на стене в (%d %d %d), стена с +Z\n", t.x, g + 3, t.y);
    }
    for (const world::MarkerBlock& b : marker.blocks)
        if (u16* v = worldCell(b.x, b.y, b.z)) *v = b.block;
    // Живой мир ролика: чем он разошёлся с генератором и сценой.
    for (const present_state::Cell& c : presentState.cells)
        if (u16* v = worldCell(c.x, c.y, c.z)) *v = c.block;
    // Соседи чанка — для моделей у края: факел висит и на стене
    // соседнего чанка (WorldSource::models читает соседей так же).
    auto neighborsOf = [&](const world::Chunk& c) {
        world::ChunkNeighbors nb;
        nb.nx = findChunk(c.coord.x - 1, c.coord.z);
        nb.px = findChunk(c.coord.x + 1, c.coord.z);
        nb.nz = findChunk(c.coord.x, c.coord.z - 1);
        nb.pz = findChunk(c.coord.x, c.coord.z + 1);
        nb.nxnz = findChunk(c.coord.x - 1, c.coord.z - 1);
        nb.pxnz = findChunk(c.coord.x + 1, c.coord.z - 1);
        nb.nxpz = findChunk(c.coord.x - 1, c.coord.z + 1);
        nb.pxpz = findChunk(c.coord.x + 1, c.coord.z + 1);
        return nb;
    };

    // ---- презентация: блоки мира ролика — для света факелов ----
    //
    // Актёров у сцены нет (DECISIONS Р22): твари, жители и герой живут
    // в мире ролика сами. Без --present-state кадр — мир с площадками
    // показа; с ним — прогретый живой мир (tools/presentstate).
    auto worldVoxel = [&](i32 x, i32 y, i32 z) -> u16 {
        if (y < 0 || y >= world::CHUNK_SIZE_Y) return world::AIR;
        const i32 cx = (i32)std::floor((float)x / (float)world::CHUNK_SIZE);
        const i32 cz = (i32)std::floor((float)z / (float)world::CHUNK_SIZE);
        const world::Chunk* c = findChunk(cx, cz);
        if (!c) return world::AIR;
        return c->atIndex(world::chunkIndex(x - cx * world::CHUNK_SIZE, y, z - cz * world::CHUNK_SIZE));
    };

    std::vector<world::Quad> quads;
    std::vector<render::VoxelVertex> verts;
    std::vector<render::VoxelLight> vlight, vlightFull;
    std::vector<u32> idx;
    usize totalQuads = 0, litChunks = 0, litVerts = 0, allVerts = 0;
    // Толщу воды мешер считает для живой воды — как RenderSystem в игре.
    world::setMeshWaterDepth(gfx.liveWater());
    // Свет светильников в сетке — как RenderSystem: «Источники света:
    // Off» — его нет (ROADMAP 3.5.10).
    world::setMeshLight(config::meshLightRange(gfx.lights, gfx.objectDetailNow()) > 0.f);
    // Статистика по ВСЕМ чанкам: то, что реально уходит на GPU.
    usize aoHist[4] = {}, skyHist[8] = {}, faceHist[8] = {}, vertTotal = 0;
    usize bySky[6][8] = {};
    std::map<u32, usize> colorHist;
    for (auto& c : chunks) {
        world::ChunkNeighbors nb{};
        nb.nx = findChunk(c->coord.x - 1, c->coord.z);
        nb.px = findChunk(c->coord.x + 1, c->coord.z);
        nb.nz = findChunk(c->coord.x, c->coord.z - 1);
        nb.pz = findChunk(c->coord.x, c->coord.z + 1);
        nb.nxnz = findChunk(c->coord.x - 1, c->coord.z - 1);
        nb.pxnz = findChunk(c->coord.x + 1, c->coord.z - 1);
        nb.nxpz = findChunk(c->coord.x - 1, c->coord.z + 1);
        nb.pxpz = findChunk(c->coord.x + 1, c->coord.z + 1);
        world::MeshLightIo lio;
        world::buildGreedyMesh(*c, nb, quads, &lio);
        u32 opaque = 0;
        render::LitRange litRange;
        render::buildChunkVertices(*c, quads, verts, idx, opaque, nullptr, &vlight, &litRange);
        totalQuads += quads.size();
        if (!vlight.empty()) ++litChunks;
        allVerts += verts.size();
        litVerts += vlight.size();
        // Игра рисует освещённые квады отдельным куском со своим потоком
        // (ChunkRenderer::drawMesh); здесь — проще: поток на все вершины,
        // нули у прочих. Картинка та же.
        vlightFull.assign(verts.size(), render::VoxelLight{});
        std::copy(vlight.begin(), vlight.end(), vlightFull.begin() + litRange.firstVertex);
        for (const auto& v : verts) {
            ++aoHist[(v.packed >> 23) & 3u];
            ++skyHist[(v.packed >> 25) & 7u];
            ++faceHist[(v.packed >> 20) & 7u];
            ++bySky[(v.packed >> 20) & 7u][(v.packed >> 25) & 7u];
            ++colorHist[((u32)v.r << 16) | ((u32)v.g << 8) | v.b];
            ++vertTotal;
        }
        if (idx.empty()) continue;

        Mesh m;
        m.origin = { (float)c->coord.x * world::CHUNK_SIZE, 0.f,
                     (float)c->coord.z * world::CHUNK_SIZE };
        m.opaque = opaque;
        m.total  = (u32)idx.size();
        if (!m.vb.create(dev, phys, verts.size() * sizeof(render::VoxelVertex),
                         vk::BufferUsage::Vertex, true)) return 1;
        if (!m.lb.create(dev, phys, verts.size() * sizeof(render::VoxelLight),
                         vk::BufferUsage::Vertex, true)) return 1;
        if (!m.ib.create(dev, phys, idx.size() * sizeof(u32),
                         vk::BufferUsage::Index, true)) return 1;
        m.vb.write(verts.data(), verts.size() * sizeof(render::VoxelVertex));
        m.lb.write(vlightFull.data(), vlightFull.size() * sizeof(render::VoxelLight));
        m.ib.write(idx.data(), idx.size() * sizeof(u32));
        meshes.push_back(std::move(m));
    }
    std::printf("vkcheck: чанков %zu, квадов %zu, мешей %zu, со светом светильников %zu "
                "(вершин со светом %zu из %zu)\n",
                chunks.size(), totalQuads, meshes.size(), litChunks, litVerts, allVerts);
    {
        std::printf("  вершин всего %zu\n", vertTotal);
        std::printf("  AO   :"); for (int i = 0; i < 4; ++i) std::printf(" %zu", aoHist[i]);
        std::printf("\n  небо :"); for (int i = 0; i < 8; ++i) std::printf(" %zu", skyHist[i]);
        std::printf("\n  грань:"); for (int i = 0; i < 6; ++i) std::printf(" %zu", faceHist[i]);
        std::printf("\n");
        static const char* FACE_NAME[6] = { "+X", "-X", "+Y", "-Y", "+Z", "-Z" };
        for (int f = 0; f < 6; ++f) {
            std::printf("  %s небо:", FACE_NAME[f]);
            for (int k = 0; k < 8; ++k) std::printf(" %zu", bySky[f][k]);
            std::printf("\n");
        }
        std::vector<std::pair<usize,u32>> top;
        for (auto& [c, k] : colorHist) top.push_back({ k, c });
        std::sort(top.rbegin(), top.rend());
        std::printf("  цвета вершин, по убыванию:\n");
        for (usize i = 0; i < top.size() && i < 8; ++i)
            std::printf("    #%06X  %zu (%.1f%%)\n", top[i].second, top[i].first,
                        100.0 * (double)top[i].first / (double)vertTotal);
    }

    // Положение глаз и пиксели на единицу нужны траве раньше, чем
    // настраивается камера: порог по экранному размеру считается при
    // наборе инстансов, как и в игре.
    const float eyeY = (float)gen.surfaceHeight((i32)px, (i32)pz) + height;
    const float pxPerUnit = (float)H * 0.5f / std::tan(glm::radians(70.f) * 0.5f);

    // ---- камера: тот же класс, что в игре ----
    render::Camera cam;
    // То же, что делает игра каждый кадр: крапчатость блоков берётся
    // из зерна мира.
    cam.setWorldSeed(tintGiven ? tintSeed : seed);
    cam.setAspect((float)W / (float)H);
    cam.setViewport((u32)W, (u32)H);
    // Те же числа, что ставит RenderSystem::prepareFrame при дальности
    // прорисовки 7 чанков — иначе туман в проверке гуще, чем в игре.
    {
        // Дальность берётся из ключа, а не из вшитой семёрки: игра
        // считает туман по своей настройке, и они обязаны совпадать.
        const float vdBlocks = (float)viewDist * (float)world::CHUNK_SIZE;
        cam.setFog(vdBlocks * 0.55f, vdBlocks * 0.94f);
    }
    // Освещение без --time — неподвижное: солнце, небо и время кадра
    // одни и те же от запуска к запуску, и прежние снимки повторяются
    // байт в байт.
    cam.setSunDir(glm::vec3(SUN_X, SUN_Y, SUN_Z));
    cam.setSky(glm::vec3(SKY_R, SKY_G, SKY_B), SKY_LIGHT, TIME_OF_DAY);
    // Камера — классом движка (setDebugCamera, как у полигона), а
    // матрицы считает Camera::toUbo.
    //
    // Раньше здесь матрица вида собиралась вручную рядом с классом
    // камеры — второй владелец на хосте, и разойтись с игрой они могли
    // молча. --height отсчитывается от рельефа.
    glm::vec3 eye{ px, eyeY, pz };

    // Витрина: ряды моделей на земле перед камерой. Земля ищется в
    // самих чанках: у ролика на них свои площадки.
    auto groundTop = [&](float x, float z) -> float {
        const i32 wx = (i32)std::floor(x), wz = (i32)std::floor(z);
        const i32 cx = (i32)std::floor((float)wx / (float)world::CHUNK_SIZE);
        const i32 cz = (i32)std::floor((float)wz / (float)world::CHUNK_SIZE);
        const world::Chunk* c = findChunk(cx, cz);
        if (!c) return 0.f;
        const i32 lx = wx - cx * world::CHUNK_SIZE, lz = wz - cz * world::CHUNK_SIZE;
        for (i32 y = world::CHUNK_SIZE_Y - 1; y > 0; --y)
            if (c->atIndex(world::chunkIndex(lx, y, lz)) != world::AIR) return (float)(y + 1);
        return 0.f;
    };
    glm::vec3 showAnchor{ 0.f };
    if (showcase) {
        showAnchor = { eye.x, 0.f, eye.z + showcaseZ };
        showAnchor.y = groundTop(showAnchor.x, showAnchor.z);
        if (!camGiven) {
            eye   = showAnchor + glm::vec3(showSide, showUp, -showBack);
            yaw   = 0.f;
            pitch = showPitch;
        }
    }
    if (presentMode) {
        eye   = presentS.eye;
        yaw   = presentS.yaw;
        pitch = presentS.pitch;
        timeOfDay = presentS.timeOfDay;
        timeGiven = true;
        cloud = presentS.cloud; rain = presentS.rain; rainbow = presentS.rainbow;
        windX = present::WIND_X; windZ = present::WIND_Z;
        weatherGiven = true;
        std::printf("vkcheck: презентация — глаз %.1f %.1f %.1f, yaw %.3f, pitch %.3f\n",
                    (double)eye.x, (double)eye.y, (double)eye.z, (double)yaw, (double)pitch);
    }
    cam.setDebugCamera(eye, yaw, pitch);

    // Свет суток берётся из того же DayCycle, что у игры, а не из
    // своих чисел: иначе снимок инструмента освещён не так, как кадр
    // на устройстве, и сравнивать их бессмысленно.
    if (timeGiven) {
        world::DayCycle dc;
        dc.reset(timeOfDay, 0);
        cam.setSunDir(dc.sunDirection());
        cam.setSky(dc.skyColor(), dc.skyLight(), dc.timeOfDay());
        const glm::vec3 sd = dc.sunDirection();
        std::printf("vkcheck: время суток %.3f, солнце %.2f %.2f %.2f, "
                    "свет неба %.2f\n",
                    (double)dc.timeOfDay(), (double)sd.x, (double)sd.y,
                    (double)sd.z, (double)dc.skyLight());
    }

    if (!std::strcmp(look, "sun") || !std::strcmp(look, "moon")) {
        // forward = (cos p · sin y, sin p, cos p · cos y), см. Camera::forward.
        glm::vec3 d = glm::vec3(cam.toUbo(FRAME_TIME_SEC).sunDir);
        if (!std::strcmp(look, "moon")) d = -d;
        yaw   = std::atan2(d.x, d.z);
        pitch = std::asin(glm::clamp(d.y, -1.f, 1.f));
        cam.setDebugCamera(eye, yaw, pitch);
        std::printf("vkcheck: взгляд на %s — yaw %.3f, pitch %.3f\n", look,
                    (double)yaw, (double)pitch);
    }

    if (weatherGiven) {
        cam.setWeather(cloud, rain, rainbow, 0.f, glm::vec2(windX, windZ));
        std::printf("vkcheck: погода — тучи %.2f, осадки %.2f, радуга %.2f, "
                    "ветер %.1f %.1f\n",
                    (double)cloud, (double)rain, (double)rainbow,
                    (double)windX, (double)windZ);
    }

    if (torch > 0.f) {
        // Ровно тот же источник, что даёт игре факел в руке: берётся
        // из определения блока, а не выписан числами заново.
        render::PointLight l = render::LightField::heldLight(
            world::TORCH, eye - glm::vec3(0.f, render::LightField::HAND_HEIGHT, 0.f));
        l.power *= torch;
        // Несомый: террейн считает его попиксельно (lightInfo.y).
        cam.setLights(&l, 1, 1);
        std::printf("vkcheck: факел — сила %.2f, радиус %.1f, цвет %.2f %.2f %.2f\n",
                    (double)l.power, (double)l.radius,
                    (double)l.color.r, (double)l.color.g, (double)l.color.b);
    }

    // Ролик: свет — факелы мира ролика, теми же правилами, что
    // LightField в игре: ближние восемь.
    if (presentMode) {
        // Перебор — тот же, что у LightField::scan: коробка вокруг
        // глаза, а не весь мир. Лава в глубине в кадр не светит и в игре.
        std::vector<render::PointLight> ls;
        const i32 ex = (i32)std::floor(eye.x), ey = (i32)std::floor(eye.y),
                  ez = (i32)std::floor(eye.z);
        const i32 RXZ = render::LightField::SCAN_RADIUS_XZ, RY = render::LightField::SCAN_RADIUS_Y;
        for (i32 y = std::max(0, ey - RY); y <= std::min(world::CHUNK_SIZE_Y - 1, ey + RY); ++y)
            for (i32 z = ez - RXZ; z <= ez + RXZ; ++z)
                for (i32 x = ex - RXZ; x <= ex + RXZ; ++x) {
                    const u16 b = worldVoxel(x, y, z);
                    if (b == world::AIR) continue;
                    const render::PointLight l = render::LightField::lightOfBlock(b, { x, y, z });
                    if (l.power > 0.f) ls.push_back(l);
                }
        std::sort(ls.begin(), ls.end(), [&](const render::PointLight& p, const render::PointLight& q) {
            return glm::length(p.pos - eye) < glm::length(q.pos - eye);
        });
        const u32 nl = (u32)std::min<usize>(ls.size(), render::MAX_GPU_LIGHTS);
        cam.setLights(ls.data(), nl);
        std::printf("vkcheck: презентация — светильников рядом %zu, в кадр %u\n", ls.size(), nl);
    }

    // Угол обзора и каскады теней — тем же расчётом, что в игре.
    cam.setFov(gfx.fov);
    // Дальность света в сетке — как в игре (RenderSystem::prepareFrame).
    cam.setMeshLightRange(config::meshLightRange(gfx.lights, gfx.objectDetailNow()),
                          config::MESH_LIGHT_FADE);
    render::ShadowSetup shadowSetup;
    if (shadowLayers && cam.toUbo(FRAME_TIME_SEC).sunLight.w > 0.01f) {
        render::ShadowView sv;
        sv.eye      = cam.position();
        sv.forward  = cam.forward();
        sv.right    = glm::normalize(glm::cross(sv.forward, glm::vec3(0.f, 1.f, 0.f)));
        sv.up       = glm::cross(sv.right, sv.forward);
        sv.tanHalfV = std::tan(glm::radians(cam.fov()) * 0.5f);
        sv.aspect   = (float)W / (float)H;
        sv.nearZ    = cam.nearPlane();
        shadowSetup = render::computeShadowCascades(sv, cam.sunDir(), shadowLayers,
                                                    config::shadowDistance(gfx.shadows),
                                                    shadowSize);
    }

    render::CameraUbo u = cam.toUbo(FRAME_TIME_SEC);
    render::applyGraphicsUbo(u, gfx, shadowSetup, shadowLayers ? shadowSize : 0u);
    // Небо считает луч по gl_FragCoord: размер — того, во что оно
    // рисуется (при пониженном разрешении — часть картинки сцены).
    u.screenSize = glm::vec4((float)sceneExt.width, (float)sceneExt.height, (float)shading, 0.f);
    ubo.write(&u, sizeof(u));

    // ---- растения: те же модели, та же сборка кадра, тот же шейдер ----
    //
    // Меши здесь лежат в памяти, видимой процессору, — копировать через
    // промежуточный буфер инструменту незачем. Всё остальное — как в
    // render::FloraRenderer: отбор по вокселям (floraStillStands),
    // FloraBatch, один вызов на меш.
    vk::GraphicsPipeline floraPipe;
    vk::Buffer floraVb, floraIb, floraInst;
    struct FloraRange { u32 first = 0, count = 0; i32 vertexOffset = 0; };
    std::vector<FloraRange> floraRanges;
    render::FloraBatch floraBatch;
    render::FloraBatch floraShadowBatch;
    vk::Buffer floraShadowInst;
    if (drawFlora) {
        const std::vector<render::VoxelMesh> fm = render::buildFloraMeshes();
        std::vector<render::VoxelModelVertex> fv;
        std::vector<u32> fi, fq;
        for (const auto& m : fm) {
            floraRanges.push_back({ (u32)fi.size(), (u32)m.indices.size(), (i32)fv.size() });
            fq.push_back(m.quadCount());
            fv.insert(fv.end(), m.vertices.begin(), m.vertices.end());
            fi.insert(fi.end(), m.indices.begin(), m.indices.end());
        }
        if (!floraVb.create(dev, phys, fv.size() * sizeof(render::VoxelModelVertex),
                            vk::BufferUsage::Vertex, true) ||
            !floraIb.create(dev, phys, fi.size() * sizeof(u32), vk::BufferUsage::Index, true))
            return 1;
        floraVb.write(fv.data(), fv.size() * sizeof(render::VoxelModelVertex));
        floraIb.write(fi.data(), fi.size() * sizeof(u32));

        vk::PipelineDesc d{};
        d.renderPass   = sceneRp;
        d.samples      = sceneSamples;
        d.descLayout   = desc.layout();
        d.vertName     = "shaders/flora.vert.spv";
        d.fragName     = "shaders/mob.frag.spv";
        d.depthFormat  = DEPTH;
        d.cullMode     = VK_CULL_MODE_BACK_BIT;
        d.depthTest    = true;
        d.depthWrite   = true;
        d.blend        = false;
        d.bindings     = render::FLORA_BINDINGS;
        d.bindingCount = 2;
        d.attrs        = render::FLORA_ATTRS;
        d.attrCount    = render::FLORA_ATTR_COUNT;
        if (!floraPipe.create(dev, shaders, d)) { std::printf("vkcheck: конвейер растений\n"); return 1; }

        usize records = 0;
        std::vector<world::FloraInstance> standing;
        std::vector<world::CornerLight> standingLight;
        world::ChunkLight floraField;
        floraBatch.begin(eye);
        for (auto& c : chunks) {
            records += c->flora.size();
            standing.clear();
            const world::ChunkNeighbors nb = neighborsOf(*c);
            auto voxel = [&](i32 x, i32 y, i32 z) -> u16 {
                return world::sampleVoxel(*c, nb, x, y, z);
            };
            world::collectBlockModels(voxel, standing);   // факелы — как в игре
            for (const auto& f : c->flora)
                if (world::floraStillStands(f, voxel)) standing.push_back(f);
            // Свет светильников у растений — из поля света чанка, как в
            // игре (MeshLightIo::floraLight, ROADMAP 3.5.10).
            standingLight.clear();
            if (world::meshLight() && floraField.compute(*c, nb, nullptr, {}))
                for (const auto& f : standing) standingLight.push_back(floraField.standing(f.lx, f.y, f.lz));
            floraBatch.addChunk({ (float)c->coord.x * world::CHUNK_SIZE, 0.f,
                                  (float)c->coord.z * world::CHUNK_SIZE }, standing, &standingLight);
        }
        floraBatch.finish(&fq);
        const auto& fin = floraBatch.instances();
        if (!fin.empty()) {
            if (!floraInst.create(dev, phys, fin.size() * sizeof(render::FloraGpuInstance),
                                  vk::BufferUsage::Vertex, true)) return 1;
            floraInst.write(fin.data(), fin.size() * sizeof(render::FloraGpuInstance));
        }
        // Деревья и подлесок в карту теней — той же сборкой, что в игре.
        if (shadowSetup.count) {
            floraShadowBatch.beginShadow(eye, shadowSetup.cascades[shadowSetup.count - 1].splitFar);
            for (auto& c : chunks) {
                standing.clear();
                const world::ChunkNeighbors nb = neighborsOf(*c);
                auto voxel = [&](i32 x, i32 y, i32 z) -> u16 {
                    return world::sampleVoxel(*c, nb, x, y, z);
                };
                world::collectBlockModels(voxel, standing);
                for (const auto& f : c->flora)
                    if (world::floraStillStands(f, voxel)) standing.push_back(f);
                floraShadowBatch.addChunk({ (float)c->coord.x * world::CHUNK_SIZE, 0.f,
                                            (float)c->coord.z * world::CHUNK_SIZE }, standing);
            }
            floraShadowBatch.finish(&fq);
            const auto& sin = floraShadowBatch.instances();
            if (!sin.empty()) {
                if (!floraShadowInst.create(dev, phys, sin.size() * sizeof(render::FloraGpuInstance),
                                            vk::BufferUsage::Vertex, true)) return 1;
                floraShadowInst.write(sin.data(), sin.size() * sizeof(render::FloraGpuInstance));
            }
        }
        {
            // Разбор по ступеням и видам: куда уходят квады.
            usize q[render::FLORA_LODS] = {}, n[render::FLORA_LODS] = {};
            std::map<std::string, std::pair<usize, usize>> byKind;
            for (const auto& dr : floraBatch.draws()) {
                const u32 lod = dr.mesh % render::FLORA_LODS;
                q[lod] += (usize)dr.count * fq[dr.mesh];
                n[lod] += dr.count;
                u32 model = dr.mesh / render::FLORA_LODS, kind = 0;
                for (u32 k = 0; k < (u32)world::FloraKind::Count; ++k)
                    if (render::floraModelIndex((world::FloraKind)k, 0, 0) <= model) kind = k;
                auto& e = byKind[std::to_string(kind)];
                e.first += dr.count; e.second += (usize)dr.count * fq[dr.mesh];
            }
            std::printf("vkcheck: растения по ступеням (шт/квадов):");
            for (u32 l = 0; l < render::FLORA_LODS; ++l) std::printf(" %u — %zu/%zu", l, n[l], q[l]);
            std::printf("\n");
            for (auto& [k, e] : byKind)
                std::printf("  вид %s: %zu шт, %zu квадов\n", k.c_str(), e.first, e.second);
        }
        std::printf("vkcheck: растений в чанках %zu, в кадре %zu, вызовов %zu, квадов %u "
                    "(мешей %zu, вершин %zu)\n",
                    records, fin.size(), floraBatch.draws().size(), floraBatch.quads(),
                    fm.size(), fv.size());
    }

    // ---- существа: те же меши частей, та же поза, тот же конвейер ----
    vk::GraphicsPipeline creaturePipe;
    // Прозрачные модели (предмет льда) — своими конвейерами после неба,
    // тыльные грани, затем ближние: как VoxelModelRenderer::renderBlended.
    vk::GraphicsPipeline creatureBlendBack, creatureBlendFront;
    vk::Buffer creatureVb, creatureIb, creatureInst;
    struct CRange { u32 first = 0, count = 0; i32 vertexOffset = 0; };
    std::vector<CRange> cRanges;
    std::vector<render::VoxelModelRenderer::Draw> cDraws, cBlendDraws;
    if (showcase || presentMode) {
        items::items();
        render::CreatureModels set;
        render::ModelInstances inst;
        u32 n = 0;
        if (presentMode) {
            // Твари, жители и герой ролика живут в его мире сами
            // (DECISIONS Р22): их меши и позы собрали рендеры игры в
            // прогретом мире (--present-state), а без него их нет.
            inst = presentState.instances;
        } else {
        entity::ShowcaseSlot slots[entity::SHOWCASE_MAX];
        n = entity::buildShowcase(slots, entity::SHOWCASE_MAX,
                                  showcasePhase, showcasePhase > 0.f ? 0.6f : 0.f);
        // Сетка по пять в ряд, ряды уходят вдаль: мелкие спереди.
        u32 swordMesh = render::CreatureModels::NONE;
        const u16 sword = holdItem > 0 ? (u16)holdItem : items::items().itemForWeapon(1);
        for (u8 i = 0; i < n; ++i) {
            set.addRig(*slots[i].rig);
        }
        if (sword) swordMesh = set.addModel(items::itemModel(sword));
        for (u8 i = 0; i < n; ++i) {
            entity::Pose pose;
            anim::poseFor(*slots[i].rig, pose, slots[i].state);
            const int k = ((int)i - showFirst + (int)n) % (int)n;
            const float col = (float)(k % 5) - 2.f, row = (float)(k / 5);
            glm::vec3 at = showAnchor + glm::vec3(col * 2.3f, 0.f, row * 3.4f);
            at.y = groundTop(at.x, at.z);
            render::placeCreature(set, *slots[i].rig, pose, at, 3.14159265f, 0.f, inst);
            if (i < 3 && swordMesh != render::CreatureModels::NONE)
                render::placeHeld(swordMesh, items::itemModel(sword),
                                  entity::resolveGrip(*slots[i].rig, pose, at, 3.14159265f),
                                  0.f, inst, items::heldUpright(sword));
        }
        // Брошенный — перед средней фигурой первого ряда, ближе к камере.
        if (dropItem > 0 && !items::itemModel((u16)dropItem).cells.empty()) {
            const render::VoxelModel& m = items::itemModel((u16)dropItem);
            glm::vec3 at = showAnchor + glm::vec3(0.f, 0.f, -1.4f);
            at.y = groundTop(at.x, at.z);
            render::VoxelModelInstance one{};
            one.pos = at + glm::vec3(0.f, 0.10f, 0.f);   // render::PICKUP_HOVER
            one.scale = 1.f;
            one.rot = orient::yawQuat(0.6f);
            one.tintGpu = render::packInstanceColor(0xFFFFFFFFu);
            one.flash = 0.f;
            inst.push_back({ set.addModel(m), one });
        }
        }
        std::vector<render::VoxelModelVertex> cv;
        std::vector<u32> ci;
        usize quads = 0;
        const std::vector<render::VoxelMesh>& meshList =
            presentState.meshes.empty() ? set.meshes() : presentState.meshes;
        for (const auto& m : meshList) {
            cRanges.push_back({ (u32)ci.size(), (u32)m.indices.size(), (i32)cv.size() });
            cv.insert(cv.end(), m.vertices.begin(), m.vertices.end());
            ci.insert(ci.end(), m.indices.begin(), m.indices.end());
            quads += m.quadCount();
        }
        // Разложить по мешам — тем же правилом, что VoxelModelRenderer::batch:
        // экземпляры одной модели подряд, один вызов на модель.
        std::stable_sort(inst.begin(), inst.end(),
                         [](const auto& a, const auto& b) { return a.first < b.first; });
        std::vector<render::VoxelModelInstance> sorted;
        for (const auto& [mesh, one] : inst) {
            if (cDraws.empty() || cDraws.back().model != mesh)
                cDraws.push_back({ mesh, (u32)sorted.size(), 0 });
            ++cDraws.back().count;
            sorted.push_back(one);
        }
        if (!creatureVb.create(dev, phys, cv.size() * sizeof(render::VoxelModelVertex),
                               vk::BufferUsage::Vertex, true) ||
            !creatureIb.create(dev, phys, ci.size() * sizeof(u32), vk::BufferUsage::Index, true) ||
            !creatureInst.create(dev, phys, sorted.size() * sizeof(render::VoxelModelInstance),
                                 vk::BufferUsage::Vertex, true))
            return 1;
        creatureVb.write(cv.data(), cv.size() * sizeof(render::VoxelModelVertex));
        creatureIb.write(ci.data(), ci.size() * sizeof(u32));
        creatureInst.write(sorted.data(), sorted.size() * sizeof(render::VoxelModelInstance));

        vk::PipelineDesc d = render::voxModelPipelineDesc(sceneRp, desc.layout(), DEPTH);
        d.samples = sceneSamples;
        if (!creaturePipe.create(dev, shaders, d)) { std::printf("vkcheck: конвейер существ\n"); return 1; }
        // Прозрачные меши — из непрозрачных вызовов в свои, как в
        // VoxelModelRenderer::upload; в тень не идут. В игре прозрачные
        // меши бывают только у предметов на земле (ItemRenderer), здесь
        // правило — для любого меша витрины: лёд в руке не держат.
        const auto split = std::partition(cDraws.begin(), cDraws.end(),
            [&](const render::VoxelModelRenderer::Draw& dr) { return !meshList[dr.model].translucent; });
        cBlendDraws.assign(split, cDraws.end());
        cDraws.erase(split, cDraws.end());
        for (bool back : { true, false }) {
            vk::PipelineDesc b = render::voxModelBlendPipelineDesc(sceneRp, desc.layout(), DEPTH, back);
            b.samples = sceneSamples;
            if (!(back ? creatureBlendBack : creatureBlendFront).create(dev, shaders, b)) {
                std::printf("vkcheck: конвейер прозрачных моделей\n");
                return 1;
            }
        }
        std::printf("vkcheck: витрина — моделей %u, мешей %zu, квадов в мешах %zu, "
                    "экземпляров %zu, вызовов %zu\n",
                    (unsigned)n, set.meshes().size(), quads, sorted.size(), cDraws.size());
    }

    // ---- осадки: капли в инстансы и конвейер свечения, как в игре ----
    vk::GraphicsPipeline glowPipe;
    vk::Buffer cubeVb, cubeIb, glowInst;
    u32 glowCount = 0;
    if (*precip) {
        const bool snow = !std::strcmp(precip, "snow");
        if (!snow && std::strcmp(precip, "rain")) {
            std::printf("vkcheck: осадки бывают rain или snow, а не %s\n", precip);
            return 2;
        }
        // Сетка вдаль и вширь по всему полю зрения: капли ложатся и на
        // землю, и на небо. Разброс растёт с расстоянием — так сетка
        // заполняет кадр, а не столбик по центру.
        const glm::vec3 e = cam.position(), fw = cam.forward(), rt = cam.right();
        std::vector<world::Drop> drops;
        u32 h = 0x9E3779B9u;
        auto rnd = [&h]() {
            h ^= h << 13; h ^= h >> 17; h ^= h << 5;
            return (float)(h & 0xFFFFu) / 65535.f;
        };
        for (int k = 0; k < 10; ++k)
            for (int i = -8; i <= 8; ++i)
                for (int j = -4; j <= 4; ++j) {
                    const float dist = 2.5f + (float)k * 1.3f + rnd();
                    world::Drop d;
                    d.pos = e + fw * dist
                          + rt * (((float)i + rnd() - 0.5f) / 8.f * 1.1f * dist)
                          + glm::vec3(0.f, ((float)j + rnd() - 0.5f) / 4.f * 0.65f * dist, 0.f);
                    d.vel   = glm::vec3(0.f, snow ? -2.4f : -26.f, 0.f);
                    d.sway  = rnd() * 6.2831853f;
                    d.killY = -1e9f;
                    d.alive = true;
                    drops.push_back(d);
                }
        std::vector<render::BoxInstance> inst;
        render::precipInstances(drops, snow ? 1.f : 0.f, e, inst);
        glowCount = (u32)inst.size();
        if (!cubeVb.create(dev, phys, sizeof(render::UNIT_CUBE_V), vk::BufferUsage::Vertex, true) ||
            !cubeIb.create(dev, phys, sizeof(render::UNIT_CUBE_I), vk::BufferUsage::Index, true) ||
            !glowInst.create(dev, phys, std::max<usize>(1, inst.size()) * sizeof(render::BoxInstance),
                             vk::BufferUsage::Vertex, true))
            return 1;
        cubeVb.write(render::UNIT_CUBE_V, sizeof(render::UNIT_CUBE_V));
        cubeIb.write(render::UNIT_CUBE_I, sizeof(render::UNIT_CUBE_I));
        if (!inst.empty()) glowInst.write(inst.data(), inst.size() * sizeof(render::BoxInstance));
        vk::PipelineDesc d = render::glowPipelineDesc(sceneRp, desc.layout(), DEPTH);
        d.samples = sceneSamples;
        if (!glowPipe.create(dev, shaders, d)) { std::printf("vkcheck: конвейер свечения\n"); return 1; }
        std::printf("vkcheck: осадки — %s, капель %zu, инстансов %u, рисуются %s\n",
                    snow ? "снег" : "дождь", drops.size(), glowCount,
                    precipBeforeSky ? "ДО неба (порядок до исправления)"
                                    : "после неба и воды (как в игре)");
    }

    // ---- рамка блока: как в игре, последним проходом сцены ----
    vk::GraphicsPipeline outlinePipe;
    vk::Buffer outlineVb;
    u32 outlineVerts = 0;
    render::OutlineTarget outlineT;
    if (outlineAim) {
        // Первый непустой блок по лучу из глаза через центр кадра —
        // то же, что прицел игры, только шагом, а не обходом сетки:
        // инструменту точность до сантиметра не нужна.
        const glm::vec3 e = cam.position(), f = cam.forward();
        for (float t = 0.f; t < 64.f; t += 0.02f) {
            const glm::vec3 q = e + f * t;
            const i32 wx = (i32)std::floor(q.x), wy = (i32)std::floor(q.y),
                      wz = (i32)std::floor(q.z);
            if (wy < 0 || wy >= world::CHUNK_SIZE_Y) continue;
            const i32 cx = (i32)std::floor((float)wx / (float)world::CHUNK_SIZE);
            const i32 cz = (i32)std::floor((float)wz / (float)world::CHUNK_SIZE);
            const world::Chunk* c = findChunk(cx, cz);
            if (!c) continue;
            const u16 b = c->atIndex(world::chunkIndex(wx - cx * world::CHUNK_SIZE, wy,
                                                      wz - cz * world::CHUNK_SIZE));
            if (b == world::AIR || world::blocks().get(b).isLiquid()) continue;
            outlineAt = { wx, wy, wz };
            break;
        }
    }
    if (outlineGiven) {
        std::vector<render::OutlineVertex> ov;
        render::buildOutlineMesh(ov);
        outlineVerts = (u32)ov.size();
        if (!outlineVb.create(dev, phys, ov.size() * sizeof(render::OutlineVertex),
                              vk::BufferUsage::Vertex, true)) return 1;
        outlineVb.write(ov.data(), ov.size() * sizeof(render::OutlineVertex));
        vk::PipelineDesc d = render::outlinePipelineDesc(sceneRp, desc.layout(), DEPTH);
        d.samples = sceneSamples;
        if (!outlinePipe.create(dev, shaders, d)) { std::printf("vkcheck: конвейер рамки\n"); return 1; }
        outlineT.visible = true;
        outlineT.min  = glm::vec3(outlineAt);
        outlineT.size = glm::vec3(1.f, (f32)outlineH, 1.f);
        render::outlineStyle(outlineT, outlineMine, outlineMine > 0.f,
                             outlineRefused ? 1.f : 0.f, 0.f);
        std::printf("vkcheck: рамка вокруг (%d %d %d) высотой %d, удар %.2f%s\n",
                    outlineAt.x, outlineAt.y, outlineAt.z, outlineH, (double)outlineMine,
                    outlineRefused ? ", отказ" : "");
    }


    // Знак площади в координатах кадра — на тех же матрицах и тех же
    // треугольниках, что уходят на GPU. По спецификации Vulkan
    // (Basic Polygon Rasterization) лицевой считается отрицательная
    // площадь при VK_FRONT_FACE_CLOCKWISE и положительная при
    // COUNTER_CLOCKWISE. Верхняя грань (+Y) при взгляде сверху вниз
    // обращена к камере наружу: её знак и есть знак лицевой грани.
    {
        usize pos[6] = {}, neg[6] = {};
        std::vector<world::Quad> q2;
        std::vector<render::VoxelVertex> v2;
        std::vector<u32> i2;
        u32 op2 = 0;
        for (auto& c : chunks) {
            world::ChunkNeighbors nb{};
            nb.nx = findChunk(c->coord.x - 1, c->coord.z);
            nb.px = findChunk(c->coord.x + 1, c->coord.z);
            nb.nz = findChunk(c->coord.x, c->coord.z - 1);
            nb.pz = findChunk(c->coord.x, c->coord.z + 1);
            nb.nxnz = findChunk(c->coord.x - 1, c->coord.z - 1);
            nb.pxnz = findChunk(c->coord.x + 1, c->coord.z - 1);
            nb.nxpz = findChunk(c->coord.x - 1, c->coord.z + 1);
            nb.pxpz = findChunk(c->coord.x + 1, c->coord.z + 1);
            world::buildGreedyMesh(*c, nb, q2);
            render::buildChunkVertices(*c, q2, v2, i2, op2);
            const glm::vec3 org{ (float)c->coord.x * world::CHUNK_SIZE, 0.f,
                                 (float)c->coord.z * world::CHUNK_SIZE };
            auto fb = [&](const render::VoxelVertex& v) {
                const u32 p = v.packed;
                const glm::vec3 w = org + glm::vec3((float)(p & 63u),
                                                    (float)((p >> 6) & 255u),
                                                    (float)((p >> 14) & 63u));
                const glm::vec4 cl = u.viewProj * glm::vec4(w, 1.f);
                const glm::vec3 nd = glm::vec3(cl) / cl.w;
                return glm::vec2{ (nd.x * 0.5f + 0.5f) * (float)W,
                                  (nd.y * 0.5f + 0.5f) * (float)H };
            };
            for (u32 k = 0; k + 2 < op2; k += 3) {
                const auto& A = v2[i2[k]]; const auto& B = v2[i2[k+1]];
                const auto& C = v2[i2[k+2]];
                const u32 face = (A.packed >> 20) & 7u;
                if (face > 5) continue;
                const glm::vec4 ca = u.viewProj * glm::vec4(org + glm::vec3(
                    (float)(A.packed & 63u), (float)((A.packed >> 6) & 255u),
                    (float)((A.packed >> 14) & 63u)), 1.f);
                if (ca.w <= 0.f) continue;   // за камерой — знак не определён
                const glm::vec2 a = fb(A), b = fb(B), d2 = fb(C);
                const float area = 0.5f * ((a.x*b.y - b.x*a.y) + (b.x*d2.y - d2.x*b.y)
                                         + (d2.x*a.y - a.x*d2.y));
                if (area > 0.f) ++pos[face]; else if (area < 0.f) ++neg[face];
            }
        }
        // Самый крупный треугольник, целиком попавший на экран: на нём
        // и проводим очную ставку спецификации с драйвером.
        {
            usize mi = 0;
            for (auto& c : chunks) {
                world::ChunkNeighbors nb0{};
                nb0.nx = findChunk(c->coord.x - 1, c->coord.z);
                nb0.px = findChunk(c->coord.x + 1, c->coord.z);
                nb0.nz = findChunk(c->coord.x, c->coord.z - 1);
                nb0.pz = findChunk(c->coord.x, c->coord.z + 1);
                nb0.nxnz = findChunk(c->coord.x - 1, c->coord.z - 1);
                nb0.pxnz = findChunk(c->coord.x + 1, c->coord.z - 1);
                nb0.nxpz = findChunk(c->coord.x - 1, c->coord.z + 1);
                nb0.pxpz = findChunk(c->coord.x + 1, c->coord.z + 1);
                world::buildGreedyMesh(*c, nb0, q2);
                render::buildChunkVertices(*c, q2, v2, i2, op2);
                if (i2.empty()) continue;
                const glm::vec3 org{ (float)c->coord.x * world::CHUNK_SIZE, 0.f,
                                     (float)c->coord.z * world::CHUNK_SIZE };
                for (u32 t = 0; (t * 3 + 2) < op2; ++t) {
                    glm::vec2 sp[3];
                    bool okTri = true;
                    for (int k = 0; k < 3; ++k) {
                        const u32 pk = v2[i2[t*3+k]].packed;
                        const glm::vec3 w = org + glm::vec3((float)(pk & 63u),
                                                            (float)((pk >> 6) & 255u),
                                                            (float)((pk >> 14) & 63u));
                        const glm::vec4 cl = u.viewProj * glm::vec4(w, 1.f);
                        if (cl.w <= 0.01f) { okTri = false; break; }
                        const glm::vec3 nd = glm::vec3(cl) / cl.w;
                        sp[k] = { (nd.x * 0.5f + 0.5f) * (float)W,
                                  (nd.y * 0.5f + 0.5f) * (float)H };
                        if (sp[k].x < 0 || sp[k].x > (float)W ||
                            sp[k].y < 0 || sp[k].y > (float)H) { okTri = false; break; }
                    }
                    if (!okTri) continue;
                    const float area = 0.5f *
                        ((sp[0].x*sp[1].y - sp[1].x*sp[0].y) +
                         (sp[1].x*sp[2].y - sp[2].x*sp[1].y) +
                         (sp[2].x*sp[0].y - sp[0].x*sp[2].y));
                    if (std::fabs(area) > std::fabs(bestArea)) {
                        bestArea = area; bestTri = (int)t; bestMesh = (int)mi;
                        bestFace = (v2[i2[t*3]].packed >> 20) & 7u;
                    }
                }
                ++mi;
            }
            std::printf("  самый крупный видимый треугольник: меш %d, номер %d, "
                        "грань %u, площадь кадра %.1f\n",
                        bestMesh, bestTri, bestFace, (double)bestArea);
        }
        static const char* NM[6] = { "+X","-X","+Y","-Y","+Z","-Z" };
        std::printf("  знак площади в кадре (та же матрица, что у GPU):\n");
        for (int f = 0; f < 6; ++f)
            std::printf("    %s: >0 %zu, <0 %zu\n", NM[f], pos[f], neg[f]);
    }

    // ---- запись и отправка кадра ----
    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.queueFamilyIndex = fam;
    VkCommandPool pool; VKOK(vkCreateCommandPool(dev, &pci, nullptr, &pool));
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool = pool; cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; cai.commandBufferCount = 1;
    VkCommandBuffer cmd; VKOK(vkAllocateCommandBuffers(dev, &cai, &cmd));

    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = repeat > 1 ? 0u : (VkCommandBufferUsageFlags)VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VKOK(vkBeginCommandBuffer(cmd, &bi));

    // Карта теней: очистить «светом» и перевести в чтение — заглушка
    // так и остаётся, настоящая дальше перерисовывается проходами.
    shadowMap.recordInit(cmd);
    u32 shadowChunkDraws = 0, shadowModelDraws = 0;
    if (shadowSetup.count && shadowTerrainPipe.valid()) {
        VkDescriptorSet sset = desc.set(0);
        for (u32 ci = 0; ci < shadowSetup.count; ++ci) {
            shadowMap.begin(cmd, ci);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowTerrainPipe.handle());
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowTerrainPipe.layout(),
                                    0, 1, &sset, 0, nullptr);
            for (auto& m : meshes) {
                if (!m.opaque) continue;
                const render::ChunkPush push{ glm::vec4(m.origin, (float)ci) };
                vkCmdPushConstants(cmd, shadowTerrainPipe.layout(), VK_SHADER_STAGE_VERTEX_BIT,
                                   0, sizeof(push), &push);
                VkBuffer vb = m.vb.handle(); VkDeviceSize off = 0;
                vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &off);
                vkCmdBindIndexBuffer(cmd, m.ib.handle(), 0, VK_INDEX_TYPE_UINT32);
                vkCmdDrawIndexed(cmd, m.opaque, 1, 0, 0, 0);
                ++shadowChunkDraws;
            }
            if (shadowFloraPipe.valid() && floraShadowInst.handle()) {
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowFloraPipe.handle());
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowFloraPipe.layout(),
                                        0, 1, &sset, 0, nullptr);
                const glm::vec4 cpush((float)ci, 0.f, 0.f, 0.f);
                vkCmdPushConstants(cmd, shadowFloraPipe.layout(), VK_SHADER_STAGE_VERTEX_BIT,
                                   0, sizeof(cpush), &cpush);
                VkBuffer vbs[2] = { floraVb.handle(), floraShadowInst.handle() };
                VkDeviceSize offs[2] = { 0, 0 };
                vkCmdBindVertexBuffers(cmd, 0, 2, vbs, offs);
                vkCmdBindIndexBuffer(cmd, floraIb.handle(), 0, VK_INDEX_TYPE_UINT32);
                for (const auto& dr : floraShadowBatch.draws()) {
                    const FloraRange& r = floraRanges[dr.mesh];
                    vkCmdDrawIndexed(cmd, r.count, dr.count, r.first, r.vertexOffset, dr.first);
                }
            }
            // Существа витрины — тем же конвейером глубины, что в игре
            // (render::shadowModelDesc, voxmodel_shadow.vert).
            if (shadowModelPipe.valid() && creatureInst.handle()) {
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowModelPipe.handle());
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowModelPipe.layout(),
                                        0, 1, &sset, 0, nullptr);
                const glm::vec4 cpush((float)ci, 0.f, 0.f, 0.f);
                vkCmdPushConstants(cmd, shadowModelPipe.layout(), VK_SHADER_STAGE_VERTEX_BIT,
                                   0, sizeof(cpush), &cpush);
                VkBuffer vbs[2] = { creatureVb.handle(), creatureInst.handle() };
                VkDeviceSize offs[2] = { 0, 0 };
                vkCmdBindVertexBuffers(cmd, 0, 2, vbs, offs);
                vkCmdBindIndexBuffer(cmd, creatureIb.handle(), 0, VK_INDEX_TYPE_UINT32);
                for (const auto& dr : cDraws) {
                    const auto& r = cRanges[dr.model];
                    vkCmdDrawIndexed(cmd, r.count, dr.count, r.first, r.vertexOffset, dr.firstInstance);
                    ++shadowModelDraws;
                }
            }
            shadowMap.end(cmd);
        }
    }
    std::printf("vkcheck: проход теней — каскадов %u, чанков %u, растений %zu, "
                "вызовов существ %u\n",
                shadowSetup.count, shadowChunkDraws,
                shadowSetup.count ? floraShadowBatch.instances().size() : (usize)0,
                shadowModelDraws);

    // Небо шейдером здесь НЕ рисуется: инструмент про геометрию и свет
    // террейна, и лишний полноэкранный проход только мешал бы считать
    // пиксели. Фон — заливка цветом неба этого времени суток, чтобы
    // ночной снимок не выглядел дневным.
    VkClearValue clears[3];
    clears[0].color = {{ 0.45f, 0.62f, 0.85f, 1.0f }};
    if (timeGiven) {
        const glm::vec3 sc = cam.skyColor();
        clears[0].color = {{ sc.x, sc.y, sc.z, 1.0f }};
    }
    // Обратная глубина, как у игры (render::Camera::projection).
    clears[1].depthStencil = { 0.0f, 0 };
    clears[2] = clears[0];
    // Проход сцены: в свою картинку (своим размером и числом отсчётов)
    // или прямо в кадр.
    VkRenderPassBeginInfo rbi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rbi.renderPass = sceneRp;
    rbi.framebuffer = offscreen ? scene.framebuffer() : fb;
    rbi.renderArea.extent = sceneExt;
    rbi.clearValueCount = offscreen && sceneSamples > 1 ? 3u : 2u;
    rbi.pClearValues = clears;
    vkCmdBeginRenderPass(cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);

    VkViewport vp{}; vp.width = (float)sceneExt.width; vp.height = (float)sceneExt.height;
    vp.maxDepth = 1.f;
    vkCmdSetViewport(cmd, 0, 1, &vp);
    VkRect2D sc{}; sc.extent = sceneExt;
    vkCmdSetScissor(cmd, 0, 1, &sc);

    VkDescriptorSet set = desc.set(0);
    // Один треугольник с заранее посчитанным знаком площади: это и
    // есть очная ставка спецификации с драйвером. Если треугольник с
    // отрицательной площадью при VK_FRONT_FACE_CLOCKWISE и отсечении
    // задних граней не даёт ни одного пикселя, значит лицевой
    // считается не та сторона, на которую рассчитывал код.
    auto drawOne = [&](vk::GraphicsPipeline& pipe, int meshIdx, int tri) {
        if (meshIdx < 0 || (usize)meshIdx >= meshes.size()) return;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe.handle());
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe.layout(),
                                0, 1, &set, 0, nullptr);
        auto& m = meshes[(usize)meshIdx];
        const render::ChunkPush push{ glm::vec4(m.origin, 0.f) };
        vkCmdPushConstants(cmd, pipe.layout(), VK_SHADER_STAGE_VERTEX_BIT,
                           0, sizeof(push), &push);
        VkBuffer vbs[2] = { m.vb.handle(), m.lb.handle() };
        VkDeviceSize offs[2] = { 0, 0 };
        vkCmdBindVertexBuffers(cmd, 0, 2, vbs, offs);
        vkCmdBindIndexBuffer(cmd, m.ib.handle(), 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, 3, 1, (u32)tri * 3, 0, 0);
    };

    auto drawAll = [&](vk::GraphicsPipeline& pipe, bool blended) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe.handle());
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe.layout(),
                                0, 1, &set, 0, nullptr);
        for (auto& m : meshes) {
            const u32 first = blended ? m.opaque : 0;
            const u32 count = blended ? m.total - m.opaque : m.opaque;
            if (!count) continue;
            const render::ChunkPush push{ glm::vec4(m.origin, 0.f) };
            vkCmdPushConstants(cmd, pipe.layout(), VK_SHADER_STAGE_VERTEX_BIT,
                               0, sizeof(push), &push);
            VkBuffer vbs[2] = { m.vb.handle(), m.lb.handle() };
            VkDeviceSize offs[2] = { 0, 0 };
            vkCmdBindVertexBuffers(cmd, 0, 2, vbs, offs);
            vkCmdBindIndexBuffer(cmd, m.ib.handle(), 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd, count, 1, first, 0, 0);
        }
    };
    if (oneTri >= 0) {
        drawOne(opaquePipe, bestMesh, bestTri);
    } else {
        drawAll(opaquePipe, false);

        // Растения — сразу за ландшафтом, как в игре.
        if (floraPipe.valid() && floraInst.handle()) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, floraPipe.handle());
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, floraPipe.layout(),
                                    0, 1, &set, 0, nullptr);
            VkBuffer vbs[2] = { floraVb.handle(), floraInst.handle() };
            VkDeviceSize offs[2] = { 0, 0 };
            vkCmdBindVertexBuffers(cmd, 0, 2, vbs, offs);
            vkCmdBindIndexBuffer(cmd, floraIb.handle(), 0, VK_INDEX_TYPE_UINT32);
            for (const auto& dr : floraBatch.draws()) {
                const FloraRange& r = floraRanges[dr.mesh];
                vkCmdDrawIndexed(cmd, r.count, dr.count, r.first, r.vertexOffset, dr.first);
            }
        }

        // Существа — после растений, как в игре.
        if (creaturePipe.valid() && creatureInst.handle()) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, creaturePipe.handle());
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, creaturePipe.layout(),
                                    0, 1, &set, 0, nullptr);
            VkBuffer vbs[2] = { creatureVb.handle(), creatureInst.handle() };
            VkDeviceSize offs[2] = { 0, 0 };
            vkCmdBindVertexBuffers(cmd, 0, 2, vbs, offs);
            vkCmdBindIndexBuffer(cmd, creatureIb.handle(), 0, VK_INDEX_TYPE_UINT32);
            for (const auto& dr : cDraws) {
                const CRange& r = cRanges[dr.model];
                vkCmdDrawIndexed(cmd, r.count, dr.count, r.first, r.vertexOffset, dr.firstInstance);
            }
        }

        // Свечение без записи глубины: нарисованное до неба небо
        // закрашивает. Так дождь и шёл только на фоне земли.
        auto drawGlow = [&]() {
            if (!glowPipe.valid() || !glowCount) return;
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, glowPipe.handle());
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, glowPipe.layout(),
                                    0, 1, &set, 0, nullptr);
            VkBuffer vbs[2] = { cubeVb.handle(), glowInst.handle() };
            VkDeviceSize offs[2] = { 0, 0 };
            vkCmdBindVertexBuffers(cmd, 0, 2, vbs, offs);
            vkCmdBindIndexBuffer(cmd, cubeIb.handle(), 0, VK_INDEX_TYPE_UINT32);
            // Здесь только осадки — светом неба, как в игре.
            render::GlowPush pc;
            pc.kind = render::GLOW_PRECIP;
            vkCmdPushConstants(cmd, glowPipe.layout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                               sizeof(pc), &pc);
            vkCmdDrawIndexed(cmd, 36, glowCount, 0, 0, 0);
        };
        if (precipBeforeSky) drawGlow();

        // Небо — после непрозрачного и до воды, ровно как в игре.
        if (drawSky && skyPipe.valid()) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, skyPipe.handle());
            VkDescriptorSet ds0 = desc.set(0);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    skyPipe.layout(), 0, 1, &ds0, 0, nullptr);
            vkCmdDraw(cmd, 3, 1, 0, 0);
        }

        // Прозрачные модели — после неба и до воды, как в игре.
        if (!cBlendDraws.empty() && creatureInst.handle()) {
            for (vk::GraphicsPipeline* p : { &creatureBlendBack, &creatureBlendFront }) {
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p->handle());
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p->layout(),
                                        0, 1, &set, 0, nullptr);
                VkBuffer vbs[2] = { creatureVb.handle(), creatureInst.handle() };
                VkDeviceSize offs[2] = { 0, 0 };
                vkCmdBindVertexBuffers(cmd, 0, 2, vbs, offs);
                vkCmdBindIndexBuffer(cmd, creatureIb.handle(), 0, VK_INDEX_TYPE_UINT32);
                for (const auto& dr : cBlendDraws) {
                    const CRange& r = cRanges[dr.model];
                    vkCmdDrawIndexed(cmd, r.count, dr.count, r.first, r.vertexOffset, dr.firstInstance);
                }
            }
        }

        drawAll(blendPipe,  true);

        // Полупрозрачное свечение — после неба и воды, как в игре.
        if (!precipBeforeSky) drawGlow();

        // Рамка — последней, как проход Overlay в игре.
        if (outlinePipe.valid() && outlineVerts) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, outlinePipe.handle());
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, outlinePipe.layout(),
                                    0, 1, &set, 0, nullptr);
            const render::BlockOutlinePush pc = render::outlinePush(outlineT);
            vkCmdPushConstants(cmd, outlinePipe.layout(), VK_SHADER_STAGE_VERTEX_BIT,
                               0, sizeof(pc), &pc);
            VkBuffer vb = outlineVb.handle(); VkDeviceSize off = 0;
            vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &off);
            const u32 first = outlineT.shade.a > 0.f ? 0u : 36u;
            vkCmdDraw(cmd, outlineVerts - first, 1, first, 0);
        }
    }

    vkCmdEndRenderPass(cmd);

    // Своя картинка — в кадр: растянуть до его размера (и через FXAA).
    if (offscreen) {
        VkRenderPassBeginInfo fbi2{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        fbi2.renderPass = rp;
        fbi2.framebuffer = fb;
        fbi2.renderArea.extent = { (u32)W, (u32)H };
        fbi2.clearValueCount = 2;
        fbi2.pClearValues = clears;
        vkCmdBeginRenderPass(cmd, &fbi2, VK_SUBPASS_CONTENTS_INLINE);
        composite.draw(cmd, { (u32)W, (u32)H }, sceneExt, scene.allocExtent(),
                       gfx.antiAliasing == config::AntiAliasing::Fxaa);
        vkCmdEndRenderPass(cmd);
    }

    // Копия в буфер для чтения.
    const VkDeviceSize bytes = (VkDeviceSize)W * H * 4;
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = bytes; bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer readBuf; VKOK(vkCreateBuffer(dev, &bci, nullptr, &readBuf));
    VkMemoryRequirements br; vkGetBufferMemoryRequirements(dev, readBuf, &br);
    VkMemoryAllocateInfo bai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    bai.allocationSize = br.size;
    bai.memoryTypeIndex = memType(phys, br.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkDeviceMemory readMem; VKOK(vkAllocateMemory(dev, &bai, nullptr, &readMem));
    vkBindBufferMemory(dev, readBuf, readMem, 0);

    VkBufferImageCopy region{};
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent = { (u32)W, (u32)H, 1 };
    vkCmdCopyImageToBuffer(cmd, colorImg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           readBuf, 1, &region);
    VKOK(vkEndCommandBuffer(cmd));

    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1; si.pCommandBuffers = &cmd;
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence; VKOK(vkCreateFence(dev, &fi, nullptr, &fence));
    double bestFrameMs = 1e30;
    for (int r = 0; r < repeat; ++r) {
        if (r) VKOK(vkResetFences(dev, 1, &fence));
        const auto t0 = std::chrono::steady_clock::now();
        VKOK(vkQueueSubmit(queue, 1, &si, fence));
        VKOK(vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX));
        bestFrameMs = std::min(bestFrameMs, std::chrono::duration<double, std::milli>(
                                                std::chrono::steady_clock::now() - t0).count());
    }
    if (repeat > 1)
        std::printf("vkcheck: кадр целиком %.2f мс (лучший из %d, lavapipe)\n", bestFrameMs, repeat);

    void* mapped = nullptr;
    VKOK(vkMapMemory(dev, readMem, 0, bytes, 0, &mapped));
    const u8* pix = (const u8*)mapped;
    std::FILE* f = std::fopen(out, "wb");
    if (!f) { std::printf("vkcheck: не открыть %s\n", out); return 1; }
    std::fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; ++i) std::fwrite(pix + (usize)i * 4, 1, 3, f);
    std::fclose(f);

    // Сверка с другим кадром: ключ --diff.
    //
    // «Один и тот же мир красится одинаково» и «другое зерно красит
    // иначе, но чуть-чуть» — утверждения о ПАРЕ кадров. Ни одно из
    // них нельзя проверить по одному кадру, поэтому сравнение живёт
    // здесь, рядом с пикселями, а не в скрипте поверх PNG.
    if (diffPath && *diffPath) {
        std::FILE* rf = std::fopen(diffPath, "rb");
        if (!rf) {
            std::printf("vkcheck: ПРОВАЛ — не открыть эталон %s\n", diffPath);
            return 1;
        }
        int rw = 0, rh = 0, rmax = 0;
        if (std::fscanf(rf, "P6 %d %d %d", &rw, &rh, &rmax) != 3 ||
            rw != W || rh != H) {
            std::printf("vkcheck: ПРОВАЛ — эталон %dx%d, а кадр %dx%d\n",
                        rw, rh, W, H);
            std::fclose(rf);
            return 1;
        }
        std::fgetc(rf);   // один разделитель после максимума
        usize diff = 0, total = (usize)W * (usize)H;
        double sumAbs = 0.0;
        int maxAbs = 0;
        for (usize i = 0; i < total; ++i) {
            u8 ref[3];
            if (std::fread(ref, 1, 3, rf) != 3) {
                std::printf("vkcheck: ПРОВАЛ — эталон %s оборван\n", diffPath);
                std::fclose(rf);
                return 1;
            }
            const u8* p2 = pix + i * 4;
            int d = 0;
            for (int c = 0; c < 3; ++c) {
                const int dc = (int)p2[c] - (int)ref[c];
                const int ad = dc < 0 ? -dc : dc;
                if (ad > d) d = ad;
            }
            if (d) ++diff;
            sumAbs += (double)d;
            if (d > maxAbs) maxAbs = d;
        }
        std::printf("vkcheck: сверка с %s: отличается пикселей %zu из %zu "
                    "(%.3f), среднее |д| %.4f, наибольшее |д| %d\n",
                    diffPath, diff, total,
                    total ? (double)diff / (double)total : 0.0,
                    total ? sumAbs / (double)total : 0.0, maxAbs);
    }

    // Признак вывернутого наизнанку мира — не дыры, а темнота.
    //
    // Отсекая наружные грани, мы показываем изнанку: у неё открытость
    // неба ноль, потому что она и правда закрыта землёй. Освещение
    // честно считает такую поверхность почти чёрной. Земля под ногами
    // при этом никуда не девается — она просто чёрная, — поэтому
    // «сколько видно фона» ничего не различает, а средняя яркость
    // нижней половины кадра различает с запасом в разы.
    double lumaBelow = 0.0;
    {
        usize drawn = 0, half = 0;
        double sum = 0.0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const u8* p2 = pix + ((usize)y * (usize)W + (usize)x) * 4;
                if (p2[0] != 115 || p2[1] != 158 || p2[2] != 217) ++drawn;
                if (y >= H / 2) {
                    ++half;
                    sum += (0.2126 * p2[0] + 0.7152 * p2[1] + 0.0722 * p2[2]) / 255.0;
                }
            }
        lumaBelow = half ? sum / (double)half : 0.0;
        std::printf("vkcheck: пикселей отличных от фона: %zu; средняя яркость "
                    "нижней половины кадра: %.3f\n", drawn, lumaBelow);
    }
    // Отображение снимается здесь, после ПОСЛЕДНЕГО чтения пикселей.
    // Стояло выше, сразу за записью файла, — и вся статистика ниже
    // читала память по указателю, отданному драйверу обратно.
    vkUnmapMemory(dev, readMem);
    std::printf("vkcheck: кадр -> %s (%dx%d), сообщений слоя проверки: %d\n",
                out, W, H, g_validationErrors);
    vkDeviceWaitIdle(dev);

    // Порог с большим запасом: у целого мира в этом виде фона внизу
    // ноль, у вывернутого — больше половины.
    const bool hollow = assertSolid && lumaBelow < 0.25;
    if (hollow)
        std::printf("vkcheck: ПРОВАЛ — земля под ногами тёмная: видна изнанка мира, "
                    "наружные грани отсекаются\n");

    // Открытость неба у верхних граней.
    //
    // Множитель освещения в voxel.frag — 0.18 + 0.82 * небо/7, и
    // прямое солнце включается только с smoothstep(0.35, 0.85, небо/7).
    // Если верхние грани открытой земли уходят из семёрки, весь мир
    // темнеет втрое, а из сумрака торчат отдельные блоки, посчитанные
    // правильно. По картинке это читается как «облако точек на
    // поверхности», по числам — как перекос вот этой гистограммы.
    bool darkTop = false;
    if (assertSolid) {
        usize top = 0;
        for (int k = 0; k < 8; ++k) top += bySky[2][k];
        const double open = top ? (double)bySky[2][7] / (double)top : 0.0;
        std::printf("vkcheck: верхних граней %zu, доля с открытым небом %.3f\n",
                    top, open);
        darkTop = (top > 0 && open < 0.45);
        if (darkTop)
            std::printf("vkcheck: ПРОВАЛ — верхние грани почти не видят неба: "
                        "мир будет освещён втрое слабее положенного\n");
    }
    return (g_validationErrors || hollow || darkTop) ? 1 : 0;
}
