/**
 * @file vk_context.cpp
 * @brief Тонкая обёртка над Vulkan: контекст, буферы, текстуры, пайплайны.
 */
#include "vk_context.h"
#include "vk_memory.h"
#include "../core/log.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <utility>
#include <vector>

#define VKCHECK(x) do { VkResult _r = (x); if (_r != VK_SUCCESS) { \
    LOGE("Vulkan error %d at %s:%d", (int)_r, __FILE__, __LINE__); return false; } } while(0)

namespace vk {

namespace {

VkFormat findDepthFormat(VkPhysicalDevice dev) {
    VkFormat candidates[] = {
        VK_FORMAT_D32_SFLOAT,
        VK_FORMAT_D32_SFLOAT_S8_UINT,
        VK_FORMAT_D24_UNORM_S8_UINT,
    };
    for (auto f : candidates) {
        VkFormatProperties props;
        vkGetPhysicalDeviceFormatProperties(dev, f, &props);
        if (props.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
            return f;
    }
    return VK_FORMAT_UNDEFINED;
}

/// Есть ли слой среди тех, что предлагает загрузчик.
bool instanceLayerPresent(const char* name) {
    u32 n = 0;
    if (vkEnumerateInstanceLayerProperties(&n, nullptr) != VK_SUCCESS || n == 0)
        return false;
    std::vector<VkLayerProperties> ls(n);
    if (vkEnumerateInstanceLayerProperties(&n, ls.data()) != VK_SUCCESS)
        return false;
    for (const auto& l : ls)
        if (std::strcmp(l.layerName, name) == 0) return true;
    return false;
}

bool instanceExtensionPresent(const char* name) {
    u32 n = 0;
    if (vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr) != VK_SUCCESS || n == 0)
        return false;
    std::vector<VkExtensionProperties> es(n);
    if (vkEnumerateInstanceExtensionProperties(nullptr, &n, es.data()) != VK_SUCCESS)
        return false;
    for (const auto& e : es)
        if (std::strcmp(e.extensionName, name) == 0) return true;
    return false;
}

std::atomic<u32> gValidationErrors{0};
char             gFirstValidationError[128] = "";

/// Сообщение слоя проверки уходит в тот же журнал, что и всё
/// остальное. Это важнее, чем кажется: logcat приложения на телефоне
/// без отладчика другим программам недоступен, а файл журнала уходит
/// наружу через буфер обмена.
VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(
        VkDebugUtilsMessageSeverityFlagBitsEXT severity,
        VkDebugUtilsMessageTypeFlagsEXT /*types*/,
        const VkDebugUtilsMessengerCallbackDataEXT* data,
        void* /*user*/)
{
    const char* id  = (data && data->pMessageIdName) ? data->pMessageIdName : "?";
    const char* msg = (data && data->pMessage)       ? data->pMessage       : "";
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        // Счёт — мимо журнала: журнал выключается настройкой, а
        // автоматический прогон обязан узнать об ошибке и без него.
        if (gValidationErrors.fetch_add(1, std::memory_order_relaxed) == 0)
            std::snprintf(gFirstValidationError, sizeof(gFirstValidationError), "%s", id);
        LOGE("[vk] %s: %s", id, msg);
    }
    else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
        LOGW("[vk] %s: %s", id, msg);
    else
        LOGI("[vk] %s: %s", id, msg);
    // VK_FALSE: вызов, на который пожаловались, всё равно выполняется.
    // Слой здесь — наблюдатель, а не цензор.
    return VK_FALSE;
}

} // namespace

u32 validationErrorCount() { return gValidationErrors.load(std::memory_order_relaxed); }
const char* firstValidationError() { return gFirstValidationError; }

bool Context::init(const platform::Window& window) {
    if (!createInstance(window)) return false;
    if (!createSurface(window)) return false;
    if (!pickPhysicalDevice()) return false;
    if (!createLogicalDevice()) return false;
    if (!createSwapchain()) return false;
    if (!createImageViews()) return false;
    if (!createDepthResources()) return false;
    if (!createRenderPass()) return false;
    if (!createFramebuffers()) return false;
    if (!createCommandPool()) return false;
    if (!createCommandBuffers()) return false;
    if (!createSyncObjects()) return false;
    LOGI("Vulkan: %ux%u, depth=%d", swapExtent_.width, swapExtent_.height,
         (int)depthFormat_);
    return true;
}

bool surfaceFormatIsGammaUnorm(VkSurfaceFormatKHR f) {
    if (f.colorSpace != VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) return false;
    switch (f.format) {
        case VK_FORMAT_R8G8B8A8_UNORM:
        case VK_FORMAT_B8G8R8A8_UNORM:
        case VK_FORMAT_A8B8G8R8_UNORM_PACK32:
        case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
        case VK_FORMAT_A2R10G10B10_UNORM_PACK32:
        case VK_FORMAT_R5G6B5_UNORM_PACK16:
        case VK_FORMAT_B5G6R5_UNORM_PACK16:
            return true;
        default:
            return false;
    }
}

VkSurfaceFormatKHR chooseSurfaceFormat(const VkSurfaceFormatKHR* formats, u32 count) {
    if (count == 0) return { VK_FORMAT_UNDEFINED, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR };
    if (count == 1 && formats[0].format == VK_FORMAT_UNDEFINED)
        return { VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR };
    for (const VkFormat want : { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM })
        for (u32 i = 0; i < count; ++i)
            if (formats[i].format == want &&
                formats[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
                return formats[i];
    // Дальше — по разрядности: восьмибитные, десятибитные, и только
    // потом шестнадцатибитные 565.
    for (const VkFormat want : { VK_FORMAT_A8B8G8R8_UNORM_PACK32,
                                 VK_FORMAT_A2B10G10R10_UNORM_PACK32,
                                 VK_FORMAT_A2R10G10B10_UNORM_PACK32,
                                 VK_FORMAT_R5G6B5_UNORM_PACK16, VK_FORMAT_B5G6R5_UNORM_PACK16 })
        for (u32 i = 0; i < count; ++i)
            if (formats[i].format == want &&
                formats[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
                return formats[i];
    return formats[0];
}

bool wantValidation(Validation policy, bool present, const char* env) {
    if (!present) return false;
    if (env && env[0] == '0' && env[1] == '\0') return false;   // попросили без слоя
    if (policy == Validation::IfPresent) return true;
    return env && env[0] == '1' && env[1] == '\0';
}

// Слой проверки включается САМ, если он есть на устройстве, — на
// телефоне, без окна и в полигоне (Validation::IfPresent). На
// компьютере игрока — только по просьбе (Validation::OnRequest,
// VOXEL_VK_VALIDATION=1): там он есть у любого с Vulkan SDK.
//
// Все ошибки этого движка, найденные за последние круги, — перепутанный
// семафор показа, запись в буфер под читающим его GPU, неполная
// зависимость подпрохода по глубине — слой называет вслух и сразу же.
// Искать их по картинке на экране стоило дней.
//
// На обычном телефоне слоя нет: vkEnumerateInstanceLayerProperties
// возвращает пустой список, и всё происходит ровно как раньше, без
// единого лишнего вызова. Чтобы он появился, достаточно положить
// libVkLayer_khronos_validation.so (выпуски Khronos
// Vulkan-ValidationLayers для Android) в app/src/main/jniLibs/arm64-v8a
// и пересобрать отладочный APK: в релизный этот каталог не попадает
// (app/build.gradle), а check_apk.py не пропустит слой в релизе.
// Поэтому проверка «есть ли слой» и есть выключатель: отдельного флага
// сборки не нужно, а забыть его переключить невозможно.
bool Context::createInstance(const platform::Window& window) {
    std::vector<const char*> exts;
    window.vulkanExtensions(exts);
    std::vector<const char*> layers;

    const bool layerPresent = instanceLayerPresent("VK_LAYER_KHRONOS_validation");
    const bool haveValidation =
        wantValidation(validation_, layerPresent, std::getenv(VALIDATION_ENV));
    const bool haveDebugUtils = instanceExtensionPresent(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    if (haveValidation) {
        layers.push_back("VK_LAYER_KHRONOS_validation");
        if (haveDebugUtils) exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        LOGI("Vulkan: слой проверки найден и включён%s",
             haveDebugUtils ? " (сообщения пойдут в этот журнал)"
                            : " (VK_EXT_debug_utils нет — сообщения только в logcat)");
    } else if (layerPresent) {
        LOGI("Vulkan: слой проверки есть в системе, но не включён (включить: %s=1)",
             VALIDATION_ENV);
    } else {
        LOGI("Vulkan: слоя проверки на устройстве нет — работаем без него");
    }

    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    // Приложение — то, что стоит поверх движка (crash::init): драйверы
    // и инструменты профилирования показывают это имя.
    app.pApplicationName   = crash::appName();
    app.applicationVersion = VK_MAKE_VERSION(1,0,0);
    app.pEngineName        = "voxel engine";
    app.apiVersion         = VK_API_VERSION_1_1;

    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo        = &app;
    ci.enabledExtensionCount   = (u32)exts.size();
    ci.ppEnabledExtensionNames = exts.data();
    ci.enabledLayerCount       = (u32)layers.size();
    ci.ppEnabledLayerNames     = layers.empty() ? nullptr : layers.data();

    // Ошибки самого vkCreateInstance слой сообщить не успеет: его ещё
    // нет. Цепляем обработчик прямо к созданию через pNext.
    VkDebugUtilsMessengerCreateInfoEXT dbg{
        VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    dbg.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                          VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    dbg.messageType     = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                          VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                          VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    dbg.pfnUserCallback = debugCallback;
    if (haveValidation && haveDebugUtils) ci.pNext = &dbg;

    VKCHECK(vkCreateInstance(&ci, nullptr, &instance_));

    if (haveValidation && haveDebugUtils) {
        auto create = (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(
            instance_, "vkCreateDebugUtilsMessengerEXT");
        if (create && create(instance_, &dbg, nullptr, &debugMessenger_) != VK_SUCCESS) {
            debugMessenger_ = VK_NULL_HANDLE;
            LOGW("Vulkan: обработчик сообщений слоя не создан");
        }
    }
    return true;
}

bool swapchainFitsSurface(const VkSurfaceCapabilitiesKHR& caps, VkExtent2D window,
                          VkExtent2D swap, VkSurfaceTransformFlagBitsKHR shownTransform) {
    if (caps.currentTransform != shownTransform) return false;
    VkExtent2D now = caps.currentExtent;
    if (now.width == UINT32_MAX) {
        if (window.width == 0 || window.height == 0) return false;
        now.width  = std::clamp(window.width,  caps.minImageExtent.width,  caps.maxImageExtent.width);
        now.height = std::clamp(window.height, caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    if (now.width == 0 || now.height == 0) return false;
    return now.width == swap.width && now.height == swap.height;
}

bool Context::createSurface(const platform::Window& w) {
    // Размер окна — на случай поверхности, которая размера не знает
    // сама (без экрана, VK_EXT_headless_surface): тогда его задаём мы.
    windowExtent_ = { (u32)std::max(0, w.width()), (u32)std::max(0, w.height()) };
    return w.createSurface(instance_, &surface_);
}

bool Context::pickPhysicalDevice() {
    u32 count = 0;
    vkEnumeratePhysicalDevices(instance_, &count, nullptr);
    if (!count) { LOGE("Нет Vulkan-устройств"); return false; }
    std::vector<VkPhysicalDevice> devs(count);
    vkEnumeratePhysicalDevices(instance_, &count, devs.data());

    VkPhysicalDevice best = VK_NULL_HANDLE;
    i64 bestScore = -1;
    char bestName[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE] = {};

    for (auto d : devs) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(d, &props);
        if (props.apiVersion < VK_API_VERSION_1_1) continue;

        // Ищем очередь с графикой и презентацией
        u32 qCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(d, &qCount, nullptr);
        std::vector<VkQueueFamilyProperties> qs(qCount);
        vkGetPhysicalDeviceQueueFamilyProperties(d, &qCount, qs.data());

        // Нужно одно семейство, умеющее и графику, и презентацию:
        // движок использует одну очередь, раздельные семейства
        // потребовали бы передачи владения изображениями swapchain.
        bool hasUniversal = false;
        u32  gfxFam = 0;
        for (u32 i = 0; i < qCount; ++i) {
            if (!(qs[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
            VkBool32 present = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(d, i, surface_, &present);
            if (!present) continue;
            hasUniversal = true;
            gfxFam = i;
            break;
        }
        if (!hasUniversal) continue;

        // Требуем swapchain extension
        u32 extCount = 0;
        vkEnumerateDeviceExtensionProperties(d, nullptr, &extCount, nullptr);
        std::vector<VkExtensionProperties> exts(extCount);
        vkEnumerateDeviceExtensionProperties(d, nullptr, &extCount, exts.data());
        bool hasSwapchain = false;
        for (auto& e : exts) if (!strcmp(e.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) { hasSwapchain = true; break; }
        if (!hasSwapchain) continue;

        const i64 score = deviceScore(props.deviceType, props.limits.maxImageDimension2D);
        if (score > bestScore) {
            bestScore = score;
            best = d;
            gfxFamily_ = gfxFam;
            std::snprintf(bestName, sizeof(bestName), "%s", props.deviceName);
        }
    }

    if (best == VK_NULL_HANDLE) { LOGE("Нет подходящего GPU"); return false; }
    physical_ = best;
    LOGI("Vulkan: устройство «%s» (всего устройств: %u)", bestName, count);
    return true;
}

i64 deviceScore(VkPhysicalDeviceType type, u32 maxImageDimension2D) {
    i64 rank = 0;
    switch (type) {
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:   rank = 4; break;
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: rank = 3; break;
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:    rank = 2; break;
        case VK_PHYSICAL_DEVICE_TYPE_CPU:            rank = 1; break;
        default:                                     rank = 0; break;
    }
    // Размер картинки меньше 2^32: старший тип не перебить никаким.
    return (rank << 32) + (i64)maxImageDimension2D;
}

bool Context::createLogicalDevice() {
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = gfxFamily_;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;

    const char* exts[] = { "VK_KHR_swapchain" };

    // Особых возможностей устройства не просим ни одной.
    //
    // Здесь стояли samplerAnisotropy и fillModeNonSolid — и ни то ни
    // другое не используется: сэмплеры создаются без анизотропии,
    // конвейеры рисуют только заливкой. Зато запрошенная и не
    // поддержанная возможность роняет vkCreateDevice с
    // VK_ERROR_FEATURE_NOT_PRESENT: fillModeNonSolid есть далеко не на
    // всех мобильных GPU, и на таком телефоне игра не запускалась бы
    // вовсе — ради того, чем она не пользуется.
    VkPhysicalDeviceFeatures feats{};

    VkDeviceCreateInfo ci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    ci.queueCreateInfoCount    = 1;
    ci.pQueueCreateInfos       = &qci;
    ci.enabledExtensionCount   = 1;
    ci.ppEnabledExtensionNames = exts;
    ci.pEnabledFeatures        = &feats;

    VKCHECK(vkCreateDevice(physical_, &ci, nullptr, &device_));
    vkGetDeviceQueue(device_, gfxFamily_, 0, &gfxQueue_);
    return true;
}

// Режим показа по вертикальной синхронизации (Р15).
//
// FIFO есть всегда — это единственный режим, который спецификация
// обязывает поддерживать. Остальные надо спрашивать.
//
// Без синхронизации игра берёт MAILBOX: кадр не ждёт экран и не рвётся
// — новый кадр заменяет ещё не показанный. Частоту при этом не держит
// ни экран, ни предел: кадров столько, сколько выходит (Р15, решение
// автора 13 октября 2026). Где MAILBOX нет — IMMEDIATE: разрыв кадра —
// цена выключенной синхронизации у любой игры.
//
// Замер «сколько выдаёт машина» (maxRate, полигон) — наоборот,
// IMMEDIATE первым: он показывает ровно то, что машина успевает.
// MAILBOX лишние кадры выбрасывает, и на экран уходит всё та же частота
// экрана, поэтому для замера он только запасной.
VkPresentModeKHR Context::choosePresentMode() {
    presentMode_ = VK_PRESENT_MODE_FIFO_KHR;
    if (vsyncWanted_) return presentMode_;

    u32 n = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(physical_, surface_, &n, nullptr);
    std::vector<VkPresentModeKHR> modes(n);
    if (n) vkGetPhysicalDeviceSurfacePresentModesKHR(physical_, surface_, &n, modes.data());

    auto has = [&](VkPresentModeKHR m) {
        for (auto x : modes) if (x == m) return true;
        return false;
    };
    const VkPresentModeKHR first  = maxRateWanted_ ? VK_PRESENT_MODE_IMMEDIATE_KHR
                                                   : VK_PRESENT_MODE_MAILBOX_KHR;
    const VkPresentModeKHR second = maxRateWanted_ ? VK_PRESENT_MODE_MAILBOX_KHR
                                                   : VK_PRESENT_MODE_IMMEDIATE_KHR;
    if      (has(first))  presentMode_ = first;
    else if (has(second)) presentMode_ = second;
    else {
        LOGW("Синхронизацию с экраном сняли, но устройство даёт только FIFO");
    }
    return presentMode_;
}

void Context::setVsync(bool on, bool maxRate) {
    if (vsyncWanted_ == on && maxRateWanted_ == maxRate) return;
    vsyncWanted_ = on;
    maxRateWanted_ = maxRate;
    // Режим показа — свойство цепочки. Просим пересоздать её тем же
    // путём, которым это делает поворот экрана: beginFrame вернёт
    // false, и главный цикл позовёт onResize.
    needsResize_ = true;
    resizeWhy_ = on ? "синхронизация с экраном включена" : "синхронизация с экраном снята";
    LOGI("Синхронизация с экраном: %s%s (цепочка будет пересоздана)",
         on ? "включена" : "снята", !on && maxRate ? ", замер наибольшей частоты" : "");
}

const char* Context::lastPresentName() const {
    switch (lastPresent_) {
        case VK_SUCCESS:               return "ок";
        // Поворот отдан композитору (createSwapchain): так отвечает
        // каждый показ, и это ожидаемо.
        case VK_SUBOPTIMAL_KHR:        return presentMayBeSuboptimal_ ? "ок, поворот у композитора"
                                                                      : "SUBOPTIMAL";
        case VK_ERROR_OUT_OF_DATE_KHR: return "цепочка устарела";
        case VK_ERROR_SURFACE_LOST_KHR: return "поверхность потеряна";
        case VK_ERROR_DEVICE_LOST:     return "устройство потеряно";
        default:                       return "ошибка";
    }
}

bool Context::createSwapchain() {
    // Ответ обязательно проверяем: при неудаче caps остаётся мусором
    // из стека, и из него получаются и размер цепочки, и число
    // изображений, и preTransform.
    VkSurfaceCapabilitiesKHR caps{};
    VKCHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_, surface_, &caps));

    u32 fmtCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface_, &fmtCount, nullptr);
    std::vector<VkSurfaceFormatKHR> fmts(fmtCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface_, &fmtCount, fmts.data());
    // Пустой список означает, что поверхность уже недействительна
    // (окно свернули между проверкой и запросом). fmts[0] на пустом
    // векторе — чтение за границей, и падает оно далеко от причины.
    if (fmts.empty()) { LOGE("Поверхность не предлагает ни одного формата"); return false; }

    const VkSurfaceFormatKHR chosen = chooseSurfaceFormat(fmts.data(), (u32)fmts.size());
    if (!surfaceFormatIsGammaUnorm(chosen))
        LOGW("Свопчейн: формата UNORM в SRGB_NONLINEAR нет — взят формат %d в пространстве %d, "
             "цвета могут уйти", (int)chosen.format, (int)chosen.colorSpace);
    if (chosen.format != swapFormat_)
        LOGI("Свопчейн: формат %d, пространство %d (из %u)", (int)chosen.format,
             (int)chosen.colorSpace, (u32)fmts.size());
    swapFormat_ = chosen.format;

    // Поворот экрана.
    //
    // Раньше здесь стояло preTransform = currentTransform — обещание
    // композитору, что содержимое уже повёрнуто нами. Обещание никто
    // не выполнял, и мир лежал на боку. Попытка выполнить его,
    // довернув проекцию, дала мир вверх ногами: знак поворота в
    // координатах отсечения противоположен тому, что кажется
    // очевидным, а размеры буфера здесь приходят уже в ориентации
    // ОКНА — то есть переворачивать их не надо вовсе.
    //
    // Просим IDENTITY: композитор доворачивает сам, и ни проекции, ни
    // интерфейсу знать о повороте не нужно. Это стоит одного
    // полноэкранного прохода композиции — на современных телефонах его
    // делает аппаратный композитор, то есть почти даром, — зато
    // снимает целый класс ошибок, на который уже ушло два круга.
    //
    // Если устройство IDENTITY не поддерживает, доворачиваем сами; в
    // этом случае surfaceRotationDegrees() вернёт ненулевой угол.
    if (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) {
        surfaceTransform_ = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    } else {
        surfaceTransform_ = caps.currentTransform;
    }
    displayTransform_ = caps.currentTransform;
    const VkSurfaceTransformFlagBitsKHR displayTransform = caps.currentTransform;

    // Осознанное расхождение: мы просим одно, экран живёт в другом.
    // Драйвер обязан отвечать на каждый показ VK_SUBOPTIMAL_KHR — это
    // не поломка, а буквальный ответ «можно было бы и лучше». Пока мы
    // помним, что расхождение наше собственное, этот ответ надо
    // молча пропускать: пересоздание цепочки его не лечит, потому что
    // после пересоздания расхождение ровно то же.
    presentMayBeSuboptimal_ = (surfaceTransform_ != caps.currentTransform);
    suboptimalPresents_ = 0;

    swapExtent_ = caps.currentExtent;
    extentFromWindow_ = caps.currentExtent.width == UINT32_MAX;
    // Свёрнутое окно: цепочка нулевого размера не создаётся, а
    // ошибка vkCreateSwapchainKHR об этом не скажет ничего внятного.
    if (swapExtent_.width == 0 || swapExtent_.height == 0) {
        LOGW("Свопчейн: окно нулевого размера, цепочка не создаётся");
        return false;
    }
    if (swapExtent_.width == UINT32_MAX) {
        // Размер задаём мы: берём окно, а без него — телефонный кадр.
        const bool win = windowExtent_.width > 0 && windowExtent_.height > 0;
        swapExtent_.width  = std::clamp(win ? windowExtent_.width : 1080u,
                                        caps.minImageExtent.width,  caps.maxImageExtent.width);
        swapExtent_.height = std::clamp(win ? windowExtent_.height : 1920u,
                                        caps.minImageExtent.height, caps.maxImageExtent.height);
    }

    u32 imgCount = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && imgCount > caps.maxImageCount) imgCount = caps.maxImageCount;

    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface          = surface_;
    ci.minImageCount    = imgCount;
    ci.imageFormat      = chosen.format;
    ci.imageColorSpace  = chosen.colorSpace;
    ci.imageExtent      = swapExtent_;
    ci.imageArrayLayers = 1;
    ci.imageUsage       = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    // Снимок кадра: копирование из картинки и заливка её до кадра.
    // Только когда просили (setFrameCapture), и только восьмибитные
    // форматы — их снимок раскладывает в RGBA.
    captureUsable_ = false;
    if (captureWanted_) {
        const VkImageUsageFlags copy = VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                       VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        const bool fmt8 = chosen.format == VK_FORMAT_R8G8B8A8_UNORM ||
                          chosen.format == VK_FORMAT_R8G8B8A8_SRGB ||
                          chosen.format == VK_FORMAT_B8G8R8A8_UNORM ||
                          chosen.format == VK_FORMAT_B8G8R8A8_SRGB;
        if ((caps.supportedUsageFlags & copy) == copy && fmt8) {
            ci.imageUsage |= copy;
            captureUsable_ = true;
        } else {
            LOGW("Снимок кадра: цепочка не даёт копирования (возможности 0x%x, формат %d)",
                 (unsigned)caps.supportedUsageFlags, (int)chosen.format);
        }
    }
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform     = surfaceTransform_;
    ci.compositeAlpha   = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    ci.presentMode      = choosePresentMode();
    ci.clipped          = VK_TRUE;

    auto transformName = [](VkSurfaceTransformFlagBitsKHR t) {
        switch (t) {
            case VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR:  return "90";
            case VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR: return "180";
            case VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR: return "270";
            case VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR:   return "нет";
            default: return "иной";
        }
    };
    auto presentName = [](VkPresentModeKHR m) {
        switch (m) {
            case VK_PRESENT_MODE_IMMEDIATE_KHR: return "IMMEDIATE (без ограничения)";
            case VK_PRESENT_MODE_MAILBOX_KHR:   return "MAILBOX (без разрывов)";
            case VK_PRESENT_MODE_FIFO_KHR:      return "FIFO (по экрану)";
            default: return "иной";
        }
    };
    LOGI("Свопчейн: %ux%u, экран повёрнут на %s, просим preTransform %s, показ %s%s",
         swapExtent_.width, swapExtent_.height,
         transformName(displayTransform), transformName(surfaceTransform_),
         presentName(ci.presentMode), captureUsable_ ? ", снимки кадра" : "");

    VKCHECK(vkCreateSwapchainKHR(device_, &ci, nullptr, &swapchain_));
    vkGetSwapchainImagesKHR(device_, swapchain_, &imgCount, nullptr);
    swapImages_.resize(imgCount);
    vkGetSwapchainImagesKHR(device_, swapchain_, &imgCount, swapImages_.data());
    return true;
}

bool Context::createImageViews() {
    swapViews_.resize(swapImages_.size());
    for (size_t i = 0; i < swapImages_.size(); ++i) {
        VkImageViewCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        ci.image    = swapImages_[i];
        ci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ci.format   = swapFormat_;
        ci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        ci.subresourceRange.levelCount = 1;
        ci.subresourceRange.layerCount = 1;
        VKCHECK(vkCreateImageView(device_, &ci, nullptr, &swapViews_[i]));
    }
    return true;
}

bool Context::createDepthResources() {
    depthFormat_ = findDepthFormat(physical_);
    if (depthFormat_ == VK_FORMAT_UNDEFINED) { LOGE("Не найден depth format"); return false; }

    VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = depthFormat_;
    ici.extent = { swapExtent_.width, swapExtent_.height, 1 };
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VKCHECK(vkCreateImage(device_, &ici, nullptr, &depthImage_));

    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device_, depthImage_, &req);

    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemoryType(physical_, req.memoryTypeBits,
                                        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX) {
        LOGE("Не найден тип памяти для буфера глубины");
        return false;
    }
    VKCHECK(vkAllocateMemory(device_, &ai, nullptr, &depthMem_));
    VKCHECK(vkBindImageMemory(device_, depthImage_, depthMem_, 0));

    VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vci.image = depthImage_;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = depthFormat_;
    vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    vci.subresourceRange.levelCount = 1;
    vci.subresourceRange.layerCount = 1;
    VKCHECK(vkCreateImageView(device_, &vci, nullptr, &depthView_));
    return true;
}

bool Context::createRenderPass() {
    return createVoxelRenderPass(device_, swapFormat_, depthFormat_,
                                 VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, &renderPass_) &&
           createFinalRenderPass(device_, swapFormat_, depthFormat_, &finalPass_);
}

bool Context::createFramebuffers() {
    framebuffers_.resize(swapViews_.size());
    for (size_t i = 0; i < swapViews_.size(); ++i) {
        std::array<VkImageView, 2> attachments = { swapViews_[i], depthView_ };
        VkFramebufferCreateInfo ci{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        ci.renderPass      = renderPass_;
        ci.attachmentCount = (u32)attachments.size();
        ci.pAttachments    = attachments.data();
        ci.width           = swapExtent_.width;
        ci.height          = swapExtent_.height;
        ci.layers          = 1;
        VKCHECK(vkCreateFramebuffer(device_, &ci, nullptr, &framebuffers_[i]));
    }
    return true;
}

bool Context::createCommandPool() {
    VkCommandPoolCreateInfo ci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    ci.queueFamilyIndex = gfxFamily_;
    ci.flags            = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VKCHECK(vkCreateCommandPool(device_, &ci, nullptr, &cmdPool_));
    return true;
}

bool Context::createCommandBuffers() {
    cmdBuffers_.resize(MAX_FRAMES);
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool        = cmdPool_;
    ai.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = (u32)cmdBuffers_.size();
    VKCHECK(vkAllocateCommandBuffers(device_, &ai, cmdBuffers_.data()));
    return true;
}

bool Context::createSyncObjects() {
    imgAvailable_.resize(MAX_FRAMES);
    inFlight_.resize(MAX_FRAMES);

    VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    for (u32 i = 0; i < MAX_FRAMES; ++i) {
        VKCHECK(vkCreateSemaphore(device_, &si, nullptr, &imgAvailable_[i]));
        VKCHECK(vkCreateFence    (device_, &fi, nullptr, &inFlight_[i]));
    }

    // Метки времени GPU: две на кадр в работе.
    //
    // Нужны затем, что время «рисование» в сводке меряется вокруг
    // beginFrame/endFrame, а внутри beginFrame стоит ожидание забора и
    // vkAcquireNextImageKHR — то есть ожидание экрана. В одно число
    // слиты «GPU занят» и «мы ждём вертикальную синхронизацию», а
    // лечится это противоположным. Метки отвечают на вопрос прямо.
    //
    // Устройство может их не уметь (timestampPeriod == 0 или нулевая
    // разрядность у семейства очередей) — тогда просто живём без них.
    {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(physical_, &props);

        u32 qn = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(physical_, &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qs(qn);
        vkGetPhysicalDeviceQueueFamilyProperties(physical_, &qn, qs.data());
        const bool queueHasBits =
            gfxFamily_ < qn && qs[gfxFamily_].timestampValidBits > 0;

        if (props.limits.timestampPeriod > 0.f && queueHasBits) {
            VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            qi.queryType  = VK_QUERY_TYPE_TIMESTAMP;
            qi.queryCount = MAX_FRAMES * STAMPS_PER_FRAME;
            if (vkCreateQueryPool(device_, &qi, nullptr, &timeQuery_) == VK_SUCCESS) {
                timestampPeriod_ = props.limits.timestampPeriod;
                LOGI("Метки времени GPU: есть (%.1f нс на такт)",
                     (double)timestampPeriod_);
            } else {
                timeQuery_ = VK_NULL_HANDLE;
            }
        } else {
            LOGI("Метки времени GPU: устройство их не даёт");
        }
    }

    return createSwapchainSync();
}

// Семафор «кадр дорисован» обязан принадлежать ИЗОБРАЖЕНИЮ, а не
// слоту кадра: его ждёт показ, а показ асинхронный и может быть ещё
// не выполнен, когда очередь кадров вернётся к тому же слоту.
bool Context::createSwapchainSync() {
    destroySwapchainSync();

    renderFinished_.resize(swapImages_.size());
    VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (auto& sem : renderFinished_)
        VKCHECK(vkCreateSemaphore(device_, &si, nullptr, &sem));

    // Заборы здесь чужие — те же, что в inFlight_. Мы их не создаём и
    // не уничтожаем, только запоминаем, кто держит какое изображение.
    imagesInFlight_.assign(swapImages_.size(), VK_NULL_HANDLE);
    return true;
}

void Context::destroySwapchainSync() {
    for (auto sem : renderFinished_)
        if (sem != VK_NULL_HANDLE) vkDestroySemaphore(device_, sem, nullptr);
    renderFinished_.clear();
    imagesInFlight_.clear();
}

void Context::destroySwapchain() {
    vkDeviceWaitIdle(device_);
    for (auto fb : framebuffers_) vkDestroyFramebuffer(device_, fb, nullptr);
    framebuffers_.clear();
    vkDestroyImageView(device_, depthView_, nullptr); depthView_ = VK_NULL_HANDLE;
    vkDestroyImage(device_, depthImage_, nullptr);   depthImage_ = VK_NULL_HANDLE;
    vkFreeMemory(device_, depthMem_, nullptr);       depthMem_ = VK_NULL_HANDLE;
    for (auto v : swapViews_) vkDestroyImageView(device_, v, nullptr);
    swapViews_.clear();
    vkDestroySwapchainKHR(device_, swapchain_, nullptr); swapchain_ = VK_NULL_HANDLE;
}

// Дешёвая проверка «окно действительно стало другим». Один запрос к
// драйверу; вызывается только когда показ пожаловался.
bool Context::surfaceExtentChanged() const {
    VkSurfaceCapabilitiesKHR caps{};
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_, surface_, &caps) != VK_SUCCESS)
        return false;
    if (caps.currentExtent.width == UINT32_MAX) return false;   // размер задаём мы
    if (caps.currentExtent.width == 0 || caps.currentExtent.height == 0) return false;
    return caps.currentExtent.width  != swapExtent_.width ||
           caps.currentExtent.height != swapExtent_.height;
}

void Context::onResize() {
    // Причина — тот, кто попросил; не просил никто — кадр не начался
    // (цепочки нет: прошлая сборка не удалась).
    const char* why = resizeWhy_ ? resizeWhy_ : "кадр не начался";
    resizeWhy_ = nullptr;
    // Цепочку пересобирают сейчас — просьба пересоздать её исполнена.
    // Иначе пересборка по окну (onWindowChanged) при поднятой просьбе
    // повторилась бы на следующем кадре, и журнал назвал бы вторую
    // пересборку «кадр не начался».
    needsResize_ = false;
    // На потерянном устройстве цепочку не собрать — и незачем: приложение
    // соберёт всё заново.
    if (deviceLost_) return;
    destroySwapchain();
    if (!createSwapchain())    { LOGE("resize: swapchain"); return; }
    // Число изображений при пересоздании может измениться, а семафоры
    // «дорисовано» привязаны именно к ним.
    if (!createSwapchainSync()){ LOGE("resize: sync"); return; }
    if (!createImageViews())   { LOGE("resize: image views"); return; }
    if (!createDepthResources()){ LOGE("resize: depth"); return; }
    if (!createFramebuffers()) { LOGE("resize: framebuffers"); return; }
    // Картинка сцены — доля от размера экрана, а он мог смениться.
    if (sceneWanted_ && !rebuildScene()) LOGE("resize: картинка сцены");
    ++swapchainRebuilds_;
    LOGI("Swapchain пересоздан (%llu-й раз): %ux%u — %s",
         (unsigned long long)swapchainRebuilds_,
         swapExtent_.width, swapExtent_.height, why);
}

bool Context::onWindowChanged(u32 w, u32 h) {
    if (w > 0 && h > 0) windowExtent_ = { w, h };
    // Окна нет (свёрнуто) или устройство потеряно — пересобирать не во
    // что; вернётся окно — recreateSurface, потеряно — сборка заново.
    if (deviceLost_ || surface_ == VK_NULL_HANDLE) return false;
    if (swapchain_ != VK_NULL_HANDLE && !framebuffers_.empty() && !needsResize_) {
        VkSurfaceCapabilitiesKHR caps{};
        if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_, surface_, &caps) == VK_SUCCESS &&
            swapchainFitsSurface(caps, windowExtent_, swapExtent_, displayTransform_)) {
            LOGI("Окно: %ux%u, размер и поворот цепочки те же — не пересоздаётся", w, h);
            return false;
        }
    }
    if (!resizeWhy_) resizeWhy_ = "окно: другой размер или поворот";
    onResize();
    return true;
}

void Context::releaseSurface() {
    if (!device_) return;
    // Кадры, ушедшие в GPU, ещё пишут в картинки цепочки и ждут показа.
    vkDeviceWaitIdle(device_);
    destroySwapchainSync();
    destroySwapchain();
    if (surface_) vkDestroySurfaceKHR(instance_, surface_, nullptr);
    surface_ = VK_NULL_HANDLE;
    needsResize_ = false;
    resizeWhy_ = nullptr;
    frameStarted_ = false;
    LOGI("Vulkan: окно ушло — поверхность отпущена, устройство остаётся");
}

bool Context::recreateSurface(const platform::Window& window) {
    if (!device_ || !instance_) return false;
    if (surface_) releaseSurface();
    if (!createSurface(window)) return false;

    // Очередь выбиралась под прежнюю поверхность. Новая почти всегда
    // такая же, но спросить стоит один вызов, а ошибиться — показ в
    // никуда.
    VkBool32 present = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(physical_, gfxFamily_, surface_, &present);
    if (!present) {
        LOGW("Vulkan: очередь не показывает в новую поверхность");
        return false;
    }

    // Проходы и конвейеры собраны под формат прежней цепочки: сменился
    // он — годятся они только после полной пересборки.
    const VkFormat before = swapFormat_;
    if (!createSwapchain()) return false;
    if (swapFormat_ != before) {
        LOGW("Vulkan: формат цепочки сменился (%d -> %d)", (int)before, (int)swapFormat_);
        return false;
    }
    if (!createSwapchainSync())   return false;
    if (!createImageViews())      return false;
    if (!createDepthResources())  return false;
    if (!createFramebuffers())    return false;
    // Картинка сцены — доля от размера экрана, а он мог смениться,
    // пока приложение было свёрнуто (поворот).
    if (sceneWanted_ && !rebuildScene()) LOGE("Vulkan: картинка сцены после возвращения окна");
    ++surfaceReturns_;
    LOGI("Vulkan: окно вернулось (%llu-й раз) — %ux%u на прежнем устройстве",
         (unsigned long long)surfaceReturns_, swapExtent_.width, swapExtent_.height);
    return true;
}

void Context::noteResult(VkResult r, const char* where) {
    if (r != VK_ERROR_DEVICE_LOST || deviceLost_) return;
    deviceLost_ = true;
    LOGE("Vulkan: устройство потеряно (%s) — кадров больше не будет до новой сборки", where);
}

bool Context::beginFrame() {
    // Устройство потеряно — кадр не начать ничем: решает приложение.
    if (deviceLost_) return false;

    // Показ предыдущего кадра сообщил, что swapchain устарел. Раньше
    // этот ответ игнорировался: кадры продолжали уходить в устаревшую
    // цепочку, и на экране не менялось ничего.
    if (needsResize_) {
        needsResize_ = false;
        return false;
    }

    // Пересоздание цепочки могло не удаться — тогда рисовать не во
    // что. vkAcquireNextImageKHR нулевую цепочку не проверяет, а
    // разыменовывает: процесс падает внутри libvulkan, где от нашего
    // кода не остаётся ни имени функции, ни строки.
    if (swapchain_ == VK_NULL_HANDLE || framebuffers_.empty()) return false;
    if (imgAvailable_[currentFrame_] == VK_NULL_HANDLE) {
        // Слот остался без семафора после отвергнутой отправки —
        // пробуем вернуть его в строй, а не выбывать навсегда.
        VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        if (vkCreateSemaphore(device_, &si, nullptr,
                              &imgAvailable_[currentFrame_]) != VK_SUCCESS) {
            imgAvailable_[currentFrame_] = VK_NULL_HANDLE;
            return false;
        }
    }

    // Ждём забор, только если кто-то обещал его подать. Без этой
    // проверки слот, чью отправку очередь отвергла, вставал бы здесь
    // навсегда: забор так и остался неподанным, а ждём мы без срока.
    if (framePending_[currentFrame_]) {
        noteResult(vkWaitForFences(device_, 1, &inFlight_[currentFrame_], VK_TRUE, UINT64_MAX),
                   "забор кадра");
        if (deviceLost_) return false;
    }

    VkResult r = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX,
                                       imgAvailable_[currentFrame_], VK_NULL_HANDLE, &imgIdx_);
    noteResult(r, "взятие картинки");
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
        // Пересоздать swapchain — вызовет main loop
        resizeWhy_ = "взятие картинки: цепочка устарела";
        return false;
    }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) return false;

    // Пересоздание цепочки могло оборваться на полпути — тогда кадровый
    // буфер для этой картинки есть в списке, но нулевой. Нулевой
    // дескриптор драйвер не проверяет, а разыменовывает.
    if (imgIdx_ >= framebuffers_.size() || framebuffers_[imgIdx_] == VK_NULL_HANDLE) {
        LOGE("beginFrame: нет кадрового буфера для изображения %u из %zu",
             imgIdx_, framebuffers_.size());
        discardAcquiredFrame();
        needsResize_ = true;
        resizeWhy_ = "нет кадрового буфера для картинки";
        return false;
    }

    // Забор слота кадра сказал только, что освободился СЛОТ. Какое
    // изображение вернёт vkAcquireNextImageKHR — заранее неизвестно, и
    // оно может быть занято другим кадром, ещё не дорисованным.
    // Изображений в цепочке обычно три, кадров в работе два: рано или
    // поздно очередь выдаёт картинку, в которую ещё пишут.
    if (imgIdx_ < imagesInFlight_.size() &&
        imagesInFlight_[imgIdx_] != VK_NULL_HANDLE)
    {
        noteResult(vkWaitForFences(device_, 1, &imagesInFlight_[imgIdx_], VK_TRUE, UINT64_MAX),
                   "забор картинки");
    }
    if (imgIdx_ < imagesInFlight_.size())
        imagesInFlight_[imgIdx_] = inFlight_[currentFrame_];

    vkResetFences(device_, 1, &inFlight_[currentFrame_]);
    framePending_[currentFrame_] = false;
    vkResetCommandBuffer(cmdBuffers_[currentFrame_], 0);

    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    vkBeginCommandBuffer(cmdBuffers_[currentFrame_], &bi);

    // Метка начала — до всех проходов, чтобы в измеренное попало всё,
    // что кадр отдаёт GPU: и тени, и сведение на экран.
    if (timeQuery_ != VK_NULL_HANDLE) {
        // Результат прошлого круга этого слота уже готов: выше мы
        // дождались его забора. Читаем ДО того, как сбросим метки.
        if (timeQueryPending_[currentFrame_]) {
            u64 stamps[STAMPS_PER_FRAME] = {};
            const u32 used = stampsUsed();
            const VkResult qr = vkGetQueryPoolResults(
                device_, timeQuery_, currentFrame_ * STAMPS_PER_FRAME, used,
                sizeof(u64) * used, stamps, sizeof(u64), VK_QUERY_RESULT_64_BIT);
            if (qr == VK_SUCCESS && stamps[1] > stamps[0]) {
                lastGpuMs_ = (f32)((double)(stamps[1] - stamps[0]) *
                                   (double)timestampPeriod_ * 1e-6);

                // Проходы идут подряд, поэтому начало прохода — это
                // метка предыдущего, а начало первого — начало кадра.
                // Метка, до которой кадр не дошёл (проход выключён или
                // был отброшен), равна нулю: такую длительность не
                // считаем, иначе получилась бы разность с мусором.
                u64 prev = stamps[0];
                for (u32 i = 0; i < GPU_PASSES && passTiming_; ++i) {
                    const u64 cur = stamps[2 + i];
                    if (cur >= prev && cur != 0) {
                        passMs_[i] = (f32)((double)(cur - prev) *
                                           (double)timestampPeriod_ * 1e-6);
                        prev = cur;
                    } else {
                        passMs_[i] = 0.f;
                    }
                }
            }
            timeQueryPending_[currentFrame_] = false;
        }
        vkCmdResetQueryPool(cmdBuffers_[currentFrame_], timeQuery_,
                            currentFrame_ * STAMPS_PER_FRAME, stampsUsed());
        vkCmdWriteTimestamp(cmdBuffers_[currentFrame_],
                            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                            timeQuery_, currentFrame_ * STAMPS_PER_FRAME);
        passMarks_ = 0;
    }

    if (captureState_ == CaptureState::Requested && captureFill_ && captureUsable_)
        recordPrefill();

    passOpen_ = false;
    passExtent_ = swapExtent_;
    frameStarted_ = true;
    return true;
}

void Context::beginScenePass() {
    if (!frameStarted_) return;
    if (passOpen_) endPass();
    // Очистка цветом неба: пока небо рисуется последним из
    // непрозрачного, фон под ним никто не видит; цвет — на случай,
    // если проход неба выключен ради замера.
    VkClearValue clears[2];
    clears[0].color = {{ 0.45f, 0.62f, 0.85f, 1.0f }};
    // Обратная глубина: дальше всего — 0 (Camera::projection).
    clears[1].depthStencil = { 0.0f, 0 };
    VkRenderPassBeginInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    if (scene_.valid()) {
        passExtent_          = scene_.extentFor(sceneScale_);
        rp.renderPass        = scene_.renderPass();
        rp.framebuffer       = scene_.framebuffer();
    } else {
        passExtent_          = swapExtent_;
        rp.renderPass        = renderPass_;
        rp.framebuffer       = framebuffers_[imgIdx_];
    }
    rp.renderArea.extent = passExtent_;
    rp.clearValueCount   = 2;
    rp.pClearValues      = clears;
    vkCmdBeginRenderPass(cmdBuffers_[currentFrame_], &rp, VK_SUBPASS_CONTENTS_INLINE);
    passOpen_ = true;
}

void Context::beginFinalPass() {
    if (!frameStarted_) return;
    if (passOpen_) endPass();
    VkClearValue clears[2];
    clears[0].color = {{ 0.f, 0.f, 0.f, 1.0f }};
    // Обратная глубина, как у сцены: дальше всего — 0.
    clears[1].depthStencil = { 0.0f, 0 };
    VkRenderPassBeginInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rp.renderPass        = finalPass_;
    rp.framebuffer       = framebuffers_[imgIdx_];
    rp.renderArea.extent = swapExtent_;
    rp.clearValueCount   = 2;
    rp.pClearValues      = clears;
    vkCmdBeginRenderPass(cmdBuffers_[currentFrame_], &rp, VK_SUBPASS_CONTENTS_INLINE);
    passExtent_ = swapExtent_;
    passOpen_ = true;
}

void Context::endPass() {
    if (!passOpen_) return;
    vkCmdEndRenderPass(cmdBuffers_[currentFrame_]);
    passOpen_ = false;
}

bool Context::rebuildScene() {
    vkDeviceWaitIdle(device_);
    scene_.destroy();
    if (!sceneWanted_) return true;
    return scene_.create(device_, physical_, swapFormat_, depthFormat_, swapExtent_,
                         sceneMaxScale_, sceneSamplesWanted_);
}

bool Context::configureScene(bool offscreen, u32 samples, u32 maxScalePct) {
    samples = offscreen ? std::max(1u, samples) : 1u;
    maxScalePct = std::clamp(maxScalePct, 10u, 100u);
    const u32 samplesBefore = sceneSamples();
    const bool same = offscreen == sceneWanted_ &&
                      (!offscreen || (samples == sceneSamplesWanted_ &&
                                      maxScalePct == sceneMaxScale_ && scene_.valid()));
    if (same) return false;
    sceneWanted_ = offscreen;
    sceneSamplesWanted_ = samples;
    sceneMaxScale_ = maxScalePct;
    sceneScale_ = std::min(sceneScale_, sceneMaxScale_);
    if (!rebuildScene()) {
        // Не вышло — рисуем как раньше, прямо в кадр экрана.
        LOGE("Сцена: промежуточная картинка не создана, рисуем прямо в кадр");
        sceneWanted_ = false;
        scene_.destroy();
    }
    return sceneSamples() != samplesBefore;
}

void Context::setSceneScale(u32 pct) {
    sceneScale_ = std::clamp(pct, 10u, sceneMaxScale_);
}

// Кадр обрывается, не дойдя до показа.
//
// После него остаются две мины. Забор слота никто не подаст — и
// следующий заход в этот слот встанет на бессрочном ожидании: телефон
// выглядит зависшим, а в журнале ни строки. Семафор изображения,
// наоборот, уже подан захватом, и ждать его теперь некому — следующий
// захват подал бы сигнал на уже поданный семафор.
//
// Пустая отправка снимает обе разом: она забирает семафор и подаёт
// забор. Если очередь не принимает даже её, остаётся дождаться
// простоя устройства и снять отметки честно: забор считаем
// неподанным, изображение — свободным, а семафор создаём заново.
void Context::discardAcquiredFrame() {
    VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores    = &imgAvailable_[currentFrame_];
    si.pWaitDstStageMask  = &stage;
    if (vkQueueSubmit(gfxQueue_, 1, &si, inFlight_[currentFrame_]) == VK_SUCCESS) {
        framePending_[currentFrame_] = true;
        return;
    }

    vkDeviceWaitIdle(device_);
    framePending_[currentFrame_] = false;
    if (imgIdx_ < imagesInFlight_.size())
        imagesInFlight_[imgIdx_] = VK_NULL_HANDLE;
    vkDestroySemaphore(device_, imgAvailable_[currentFrame_], nullptr);
    VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    if (vkCreateSemaphore(device_, &sci, nullptr,
                          &imgAvailable_[currentFrame_]) != VK_SUCCESS) {
        imgAvailable_[currentFrame_] = VK_NULL_HANDLE;
        LOGE("discardAcquiredFrame: семафор изображения не пересоздан");
    }
}

const char* Context::passName(GpuPass p) {
    switch (p) {
        case GpuPass::Terrain:  return "ландшафт";
        case GpuPass::Entities: return "существа";
        case GpuPass::Sky:      return "небо";
        case GpuPass::Water:    return "вода";
        case GpuPass::Overlay:  return "контур";
        case GpuPass::Ui:       return "интерфейс";
        default:                return "?";
    }
}

void Context::markPass(GpuPass p) {
    if (!passTiming_ || timeQuery_ == VK_NULL_HANDLE || !frameStarted_) return;
    // Метки идут строго по порядку перечисления. Пропущенную
    // (проход выключен в settings.cfg) дописываем здесь же, чтобы
    // номер метки всегда отвечал своему проходу.
    const u32 want = (u32)p;
    if (want >= GPU_PASSES || passMarks_ > want) return;
    while (passMarks_ <= want) {
        vkCmdWriteTimestamp(cmdBuffers_[currentFrame_],
                            VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                            timeQuery_,
                            currentFrame_ * STAMPS_PER_FRAME + 2 + passMarks_);
        ++passMarks_;
    }
}

void Context::endFrame() {
    if (!frameStarted_) return;
    // Семафоры привязаны к изображениям цепочки; если пересоздание
    // цепочки не довело дело до конца, лучше потерять кадр, чем выйти
    // за границы массива.
    if (imgIdx_ >= renderFinished_.size()) {
        LOGE("endFrame: нет семафора для изображения %u из %zu",
             imgIdx_, renderFinished_.size());
        endPass();
        vkEndCommandBuffer(cmdBuffers_[currentFrame_]);
        discardAcquiredFrame();
        frameStarted_ = false;
        needsResize_ = true;
        resizeWhy_ = "нет семафора показа для картинки";
        return;
    }
    endPass();
    // Снимок — после всех проходов, до метки конца: в кадр он не
    // входит только тогда, когда его не просили.
    const bool captured = captureState_ == CaptureState::Requested && captureUsable_ &&
                          recordCapture();
    if (timeQuery_ != VK_NULL_HANDLE) {
        // Метки проходов, до которых кадр не дошёл, всё равно надо
        // записать: запрос, сброшенный и ни разу не записанный,
        // делает всю выборку «ещё не готовой», и вместе с ним
        // пропадает время всего кадра. Пишем их здесь, одну за
        // другой, — такие проходы получат нулевую длительность.
        while (passTiming_ && passMarks_ < GPU_PASSES) {
            vkCmdWriteTimestamp(cmdBuffers_[currentFrame_],
                                VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                                timeQuery_,
                                currentFrame_ * STAMPS_PER_FRAME + 2 + passMarks_);
            ++passMarks_;
        }
        vkCmdWriteTimestamp(cmdBuffers_[currentFrame_],
                            VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                            timeQuery_, currentFrame_ * STAMPS_PER_FRAME + 1);
        timeQueryPending_[currentFrame_] = true;
    }
    vkEndCommandBuffer(cmdBuffers_[currentFrame_]);

    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    VkSemaphore waitSem[]   = { imgAvailable_[currentFrame_] };
    VkPipelineStageFlags ws[] = { VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT };
    // Семафор «дорисовано» берём по ИЗОБРАЖЕНИЮ, а не по слоту кадра:
    // его ждёт показ, а показ может быть ещё не выполнен, когда слот
    // пойдёт на второй круг. Подавать сигнал на семафор, которого
    // кто-то ещё ждёт, нельзя — драйвер вправе перепутать, чей это
    // сигнал, и показать недорисованное.
    VkSemaphore sigSem[]    = { renderFinished_[imgIdx_] };
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = waitSem;
    si.pWaitDstStageMask = ws;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmdBuffers_[currentFrame_];
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = sigSem;
    const VkResult sub = vkQueueSubmit(gfxQueue_, 1, &si, inFlight_[currentFrame_]);
    noteResult(sub, "отправка кадра");
    if (sub != VK_SUCCESS) {
        // Семафор «дорисовано» тоже не будет подан, а показ его
        // ждёт: показывать после отвергнутой отправки нельзя вовсе.
        // Остальное — забор слота и семафор изображения — разбирает
        // discardAcquiredFrame().
        LOGE("vkQueueSubmit: %d — кадр потерян", (int)sub);
        // Снимок ушёл вместе с кадром — снимем следующий.
        if (captured) captureState_ = CaptureState::Requested;
        discardAcquiredFrame();
        lastPresent_  = sub;
        needsResize_  = true;
        currentFrame_ = (currentFrame_ + 1) % MAX_FRAMES;
        frameStarted_ = false;
        return;
    }

    framePending_[currentFrame_] = true;

    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = sigSem;
    pi.swapchainCount = 1;
    pi.pSwapchains = &swapchain_;
    pi.pImageIndices = &imgIdx_;
    const VkResult pres = vkQueuePresentKHR(gfxQueue_, &pi);
    lastPresent_ = pres;
    noteResult(pres, "показ");
    if (pres == VK_ERROR_OUT_OF_DATE_KHR) {
        needsResize_ = true;
        resizeWhy_ = "показ: цепочка устарела";
    } else if (pres == VK_SUCCESS || pres == VK_SUBOPTIMAL_KHR) {
        // «Suboptimal» — это не «устарело»: кадр показан. Пока мы сами
        // просим preTransform, отличный от поворота экрана, драйвер
        // обязан возвращать этот ответ на КАЖДОМ кадре. Прежний код
        // принимал его за приказ пересоздать цепочку — и цепочка
        // пересоздавалась шестьдесят раз в секунду, каждый раз с
        // vkDeviceWaitIdle и с полностью пропущенным следующим кадром.
        // Мир при этом не успевал нарисоваться ни разу.
        if (pres == VK_SUBOPTIMAL_KHR) {
            if (!presentMayBeSuboptimal_) {
                // Расхождения мы не просили — значит оно настоящее.
                needsResize_ = true;
                resizeWhy_ = "показ: SUBOPTIMAL";
            } else {
                // Поворот мы отдали композитору осознанно, а вот
                // изменившийся размер окна — настоящая причина
                // пересоздать. Спрашиваем драйвер редко: ответ
                // SUBOPTIMAL приходит каждый кадр, а окно так часто
                // не меняется.
                if (suboptimalPresents_ == 0)
                    LOGI("показ отвечает SUBOPTIMAL — это ожидаемо: поворот "
                         "отдан композитору; следим только за размером окна");
                if ((suboptimalPresents_++ % SUBOPTIMAL_RECHECK) == 0 &&
                    surfaceExtentChanged()) {
                    needsResize_ = true;
                    resizeWhy_ = "показ: окно другого размера";
                }
            }
        }
        // Первый показанный кадр — важная веха: до него «чёрный экран»
        // и «кадры не доходят до экрана» выглядят одинаково.
        if (framesPresented_ == 0) LOGI("первый кадр показан на экране");
        ++framesPresented_;
    } else {
        // Об ошибке показа надо знать: без неё «чёрный экран» неотличим
        // от «кадры рисуются, но не доходят».
        static VkResult reported = VK_SUCCESS;
        if (pres != reported) {
            reported = pres;
            LOGE("vkQueuePresentKHR: %d", (int)pres);
        }
    }

    currentFrame_ = (currentFrame_ + 1) % MAX_FRAMES;
    frameStarted_ = false;
}

// ============================================================
// Снимок показанного кадра
// ============================================================

void Context::setFrameCapture(bool on) {
    if (captureWanted_ == on) return;
    captureWanted_ = on;
    if (!on) captureState_ = CaptureState::Idle;
    // Возможность копирования — свойство цепочки, как и режим показа.
    if (swapchain_ != VK_NULL_HANDLE) {
        needsResize_ = true;
        resizeWhy_ = on ? "снимок кадра разрешён" : "снимок кадра снят";
    }
    LOGI("Снимок кадра: %s (цепочка будет пересоздана)", on ? "разрешён" : "снят");
}

bool Context::requestFrameCapture(const u8* prefillRgba) {
    if (!captureUsable_ || !device_) return false;
    // Прежний снимок не забрали: копия нового легла бы в тот же буфер,
    // пока GPU, может быть, ещё пишет туда прежнюю. Дожидаемся её и
    // отбрасываем.
    if (captureState_ == CaptureState::Recorded && framePending_[captureSlot_])
        vkWaitForFences(device_, 1, &inFlight_[captureSlot_], VK_TRUE, UINT64_MAX);
    captureFill_ = prefillRgba != nullptr;
    for (u32 i = 0; i < 4; ++i) captureFillRgba_[i] = prefillRgba ? prefillRgba[i] : 0;
    captureState_ = CaptureState::Requested;
    return true;
}

void Context::recordPrefill() {
    VkCommandBuffer cmd = cmdBuffers_[currentFrame_];
    VkImageSubresourceRange range{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    // Картинку цепочки кадр ждёт семафором на стадии вывода цвета.
    // Барьер от той же стадии продолжает это ожидание и на копирование:
    // заливать, пока показ ещё читает картинку, нельзя.
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask       = 0;
    b.dstAccessMask       = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.oldLayout           = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout           = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image               = swapImages_[imgIdx_];
    b.subresourceRange    = range;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    VkClearColorValue c{};
    for (u32 i = 0; i < 4; ++i) c.float32[i] = (f32)captureFillRgba_[i] / 255.f;
    vkCmdClearColorImage(cmd, swapImages_[imgIdx_], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         &c, 1, &range);
    // Дальше — проходы кадра. Их вложение начинается с UNDEFINED, то
    // есть содержимое по правилам не сохраняется; на lavapipe оно
    // остаётся, и ровно так непокрытая часть кадра хранит прежнее.
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    b.oldLayout     = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.newLayout     = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &b);
}

bool Context::recordCapture() {
    const u64 need = (u64)swapExtent_.width * swapExtent_.height * 4;
    if (need == 0) return false;
    // Размер destroy() не обнуляет: после нового init буфера нет, а
    // число осталось прежним.
    if (captureBuf_.handle() == VK_NULL_HANDLE || captureBuf_.size() != need) {
        // Размер сменился вместе с цепочкой: прежний буфер мог читать
        // только кадр до пересоздания, а оно ждало простоя.
        vkDeviceWaitIdle(device_);
        captureBuf_.destroy();
        if (!captureBuf_.create(device_, physical_, need, BufferUsage::Readback, true)) {
            LOGE("Снимок кадра: буфер %ux%u не создан", swapExtent_.width, swapExtent_.height);
            captureState_ = CaptureState::Idle;
            return false;
        }
    }
    VkCommandBuffer cmd = cmdBuffers_[currentFrame_];
    VkImageSubresourceRange range{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    // Последний проход оставил картинку для показа.
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask       = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    b.dstAccessMask       = VK_ACCESS_TRANSFER_READ_BIT;
    b.oldLayout           = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    b.newLayout           = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image               = swapImages_[imgIdx_];
    b.subresourceRange    = range;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);

    VkBufferImageCopy region{};
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent = { swapExtent_.width, swapExtent_.height, 1 };
    vkCmdCopyImageToBuffer(cmd, swapImages_[imgIdx_], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           captureBuf_.handle(), 1, &region);

    // Картинку — обратно показу, а записанное — процессору: его
    // дождётся забор кадра.
    b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    b.dstAccessMask = 0;
    b.oldLayout     = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    b.newLayout     = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    VkBufferMemoryBarrier bb{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    bb.srcAccessMask       = VK_ACCESS_TRANSFER_WRITE_BIT;
    bb.dstAccessMask       = VK_ACCESS_HOST_READ_BIT;
    bb.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bb.buffer              = captureBuf_.handle();
    bb.size                = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT | VK_PIPELINE_STAGE_HOST_BIT,
                         0, 0, nullptr, 1, &bb, 1, &b);

    captureState_   = CaptureState::Recorded;
    captureSlot_    = currentFrame_;
    capturePresent_ = framesPresented_;
    captureExtent_  = swapExtent_;
    return true;
}

bool Context::takeFrameCapture(FrameCapture& out) {
    if (captureState_ != CaptureState::Recorded || !device_) return false;
    // Забор слота подан этим кадром или, если слот уже пошёл на
    // следующий круг, более поздним: тот в очереди после нашего.
    // Неподанный — значит beginFrame уже дождался его и сбросил.
    if (framePending_[captureSlot_])
        vkWaitForFences(device_, 1, &inFlight_[captureSlot_], VK_TRUE, UINT64_MAX);
    const u8* src = (const u8*)captureBuf_.map();
    if (!src) {
        captureState_ = CaptureState::Idle;
        return false;
    }
    out.width     = captureExtent_.width;
    out.height    = captureExtent_.height;
    out.present   = capturePresent_;
    out.prefilled = captureFill_;
    for (u32 i = 0; i < 4; ++i) out.fill[i] = captureFillRgba_[i];
    const usize n = (usize)out.width * out.height * 4;
    out.rgba.assign(src, src + n);
    // Цепочка в BGRA — переставляем в RGBA, одно правило для всех.
    if (swapFormat_ == VK_FORMAT_B8G8R8A8_UNORM || swapFormat_ == VK_FORMAT_B8G8R8A8_SRGB)
        for (usize i = 0; i < n; i += 4) std::swap(out.rgba[i], out.rgba[i + 2]);
    captureState_ = CaptureState::Idle;
    return true;
}

void Context::shutdown() {
    if (device_) {
        vkDeviceWaitIdle(device_);
        captureBuf_.destroy();
        captureState_  = CaptureState::Idle;
        captureUsable_ = false;
        transferCmd_ = VK_NULL_HANDLE;
        for (auto& slot : transfers_) {
            if (slot.cmd != VK_NULL_HANDLE)
                vkFreeCommandBuffers(device_, cmdPool_, 1, &slot.cmd);
            if (slot.fence != VK_NULL_HANDLE)
                vkDestroyFence(device_, slot.fence, nullptr);
            slot = TransferSlot{};
        }
        destroySwapchainSync();
        if (timeQuery_ != VK_NULL_HANDLE) {
            vkDestroyQueryPool(device_, timeQuery_, nullptr);
            timeQuery_ = VK_NULL_HANDLE;
        }
        for (VkSemaphore s : imgAvailable_) vkDestroySemaphore(device_, s, nullptr);
        for (VkFence f : inFlight_)         vkDestroyFence(device_, f, nullptr);
        imgAvailable_.clear();
        inFlight_.clear();
        destroySwapchain();
        scene_.destroy();
        vkDestroyRenderPass(device_, renderPass_, nullptr);
        if (finalPass_) vkDestroyRenderPass(device_, finalPass_, nullptr);
        finalPass_ = VK_NULL_HANDLE;
        vkDestroyCommandPool(device_, cmdPool_, nullptr);
        vkDestroyDevice(device_, nullptr);
    }
    // Всё, что держало дескрипторы, — в исходное состояние.
    //
    // Контекст живёт в движке дольше окна: shutdown зовётся при каждом
    // сворачивании, init — при возвращении. Старые дескрипторы
    // оставались в полях, и если следующий init обрывался на полпути
    // (поверхность пропала, окно нулевого размера), новый shutdown
    // уничтожал их второй раз. А признаки «кадр в работе» и «метки
    // ждут чтения» от прошлого устройства спрашивали запросы у пула,
    // которого эти метки никогда не видели.
    renderPass_ = VK_NULL_HANDLE;
    cmdPool_    = VK_NULL_HANDLE;
    cmdBuffers_.clear();
    swapImages_.clear();
    gfxQueue_   = VK_NULL_HANDLE;
    physical_   = VK_NULL_HANDLE;
    for (u32 i = 0; i < MAX_FRAMES; ++i) {
        framePending_[i]     = false;
        timeQueryPending_[i] = false;
    }
    timestampPeriod_ = 0.f;
    currentFrame_    = 0;
    frameStarted_    = false;
    needsResize_     = false;
    resizeWhy_       = nullptr;
    transferCmd_     = VK_NULL_HANDLE;
    transferSlot_    = 0;
    if (surface_)  vkDestroySurfaceKHR(instance_, surface_, nullptr);
    if (debugMessenger_ != VK_NULL_HANDLE) {
        auto destroy = (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(
            instance_, "vkDestroyDebugUtilsMessengerEXT");
        if (destroy) destroy(instance_, debugMessenger_, nullptr);
        debugMessenger_ = VK_NULL_HANDLE;
    }
    if (instance_) vkDestroyInstance(instance_, nullptr);
    instance_ = VK_NULL_HANDLE;
    device_   = VK_NULL_HANDLE;
    surface_  = VK_NULL_HANDLE;
    // Потерянное устройство разобрано — новое init() начинает с чистого.
    deviceLost_   = false;
    lastPresent_  = VK_SUCCESS;
}

// ============================================================
// Пакетная передача: один командный буфер и один забор на весь
// кадр загрузки. Заменяет схему «submit + wait на каждую копию»,
// из-за которой загрузка чанка стоила восьми остановок GPU.
// ============================================================
VkCommandBuffer Context::beginTransferBatch() {
    if (transferCmd_ != VK_NULL_HANDLE) {
        LOGE("beginTransferBatch: пакет уже открыт");
        return VK_NULL_HANDLE;
    }

    TransferSlot& slot = transfers_[transferSlot_];

    if (slot.fence == VK_NULL_HANDLE) {
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (vkCreateFence(device_, &fi, nullptr, &slot.fence) != VK_SUCCESS) {
            LOGE("beginTransferBatch: не создан fence");
            return VK_NULL_HANDLE;
        }
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool        = cmdPool_;
        ai.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        if (vkAllocateCommandBuffers(device_, &ai, &slot.cmd) != VK_SUCCESS) {
            slot.cmd = VK_NULL_HANDLE;
            LOGE("beginTransferBatch: не выделен командный буфер");
            return VK_NULL_HANDLE;
        }
    } else if (slot.submitted) {
        // Этот слот отдавали GPU TRANSFER_SLOTS пакетов назад — к
        // этому моменту он давно закончен, и ожидание ничего не стоит.
        // Оно нужно только чтобы переиспользовать командный буфер.
        vkWaitForFences(device_, 1, &slot.fence, VK_TRUE, UINT64_MAX);
        vkResetCommandBuffer(slot.cmd, 0);
    }
    vkResetFences(device_, 1, &slot.fence);
    slot.submitted = false;

    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(slot.cmd, &bi);

    // Записи идут в буферы, из которых ещё может читать предыдущий
    // кадр. Область действия барьера — вся очередь: первая половина
    // захватывает всё, что отправлено раньше, поэтому копии дождутся
    // чужого чтения вершин без остановки процессора.
    VkMemoryBarrier before{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    before.srcAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT;
    before.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(slot.cmd,
                         VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 1, &before, 0, nullptr, 0, nullptr);

    transferCmd_ = slot.cmd;
    return transferCmd_;
}

void Context::endTransferBatch() {
    if (transferCmd_ == VK_NULL_HANDLE) return;
    TransferSlot& slot = transfers_[transferSlot_];

    // Вторая половина барьера: дальше вершинный ввод читает всё, что
    // мы только что скопировали. Она тоже действует на всю очередь,
    // то есть и на кадр, который будет отправлен следом.
    VkMemoryBarrier after{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    after.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    after.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT;
    vkCmdPipelineBarrier(transferCmd_,
                         VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
                         0, 1, &after, 0, nullptr, 0, nullptr);

    vkEndCommandBuffer(transferCmd_);

    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers    = &transferCmd_;

    // Раньше здесь стояло ожидание на заборе — процессор простаивал,
    // пока GPU не доделает и копии, и всё, что стояло в очереди до
    // них, то есть весь предыдущий кадр. На загрузке чанков это
    // съедало пятнадцать миллисекунд из шестнадцати. Порядок теперь
    // держат барьеры очереди, а забор нужен лишь для того, чтобы
    // через TRANSFER_SLOTS пакетов переиспользовать командный буфер.
    const VkResult r = vkQueueSubmit(gfxQueue_, 1, &si, slot.fence);
    if (r != VK_SUCCESS) LOGE("endTransferBatch: vkQueueSubmit %d", (int)r);
    slot.submitted = (r == VK_SUCCESS);

    transferCmd_  = VK_NULL_HANDLE;
    transferSlot_ = (transferSlot_ + 1) % TRANSFER_SLOTS;
    ++transferBatchNo_;
}

void Context::submitOneShot(const std::function<void(VkCommandBuffer)>& fn) {
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool        = cmdPool_;
    ai.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;

    VkCommandBuffer cmd;
    vkAllocateCommandBuffers(device_, &ai, &cmd);

    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &bi);
    fn(cmd);
    vkEndCommandBuffer(cmd);

    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers    = &cmd;

    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence;
    vkCreateFence(device_, &fi, nullptr, &fence);

    vkQueueSubmit(gfxQueue_, 1, &si, fence);
    vkWaitForFences(device_, 1, &fence, VK_TRUE, UINT64_MAX);

    vkDestroyFence(device_, fence, nullptr);
    vkFreeCommandBuffers(device_, cmdPool_, 1, &cmd);
}
} // namespace vk
