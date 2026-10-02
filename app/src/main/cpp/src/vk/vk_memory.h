/**
 * @file vk_memory.h
 * @brief Тонкая обёртка над Vulkan: выбор типа памяти устройства.
 */
#pragma once
#include "../core/log.h"
#include "../core/types.h"
#include <vulkan/vulkan.h>

namespace vk {

/// Тип памяти устройства, который годится ресурсу (маска typeBits из
/// vkGet*MemoryRequirements) и имеет все свойства props.
///
/// Копий было четыре — у буфера, текстуры, пула подкачки и контекста, —
/// одинаковых, кроме одного: защиту от нулевого устройства имел только
/// буфер. Нулевой дескриптор драйвер не проверяет: он разыменовывает
/// его и роняет процесс внутри libvulkan, где от нашего кода не
/// остаётся ни имени функции, ни строки.
///
/// UINT32_MAX — подходящего нет или устройство не задано. Не нулевой
/// тип «на авось»: он мог оказаться неподходящим, и ошибка всплыла бы
/// в драйвере; недопустимый номер отвергает само выделение памяти.
inline u32 findMemoryType(VkPhysicalDevice phys, u32 typeBits, VkMemoryPropertyFlags props) {
    if (phys == VK_NULL_HANDLE) {
        LOGE("findMemoryType: физическое устройство не задано");
        return UINT32_MAX;
    }
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(phys, &mp);
    for (u32 i = 0; i < mp.memoryTypeCount; ++i) {
        if ((typeBits & (1u << i)) &&
            (mp.memoryTypes[i].propertyFlags & props) == props)
            return i;
    }
    return UINT32_MAX;
}

} // namespace vk
