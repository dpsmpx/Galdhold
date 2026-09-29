/**
 * @file assets.h
 * @brief Платформа: файлы приложения только для чтения — шейдеры и прочее.
 */
#pragma once
#include "../core/types.h"
#include <vector>

namespace platform {

/// Файлы, которые лежат рядом с программой и только читаются: шейдеры
/// SPIR-V и прочее, что сборка кладёт в пакет. Откуда они берутся,
/// решает платформа: на Android — ассеты APK, на компьютере и в
/// проверках — каталог на диске.
class Assets {
public:
    virtual ~Assets() = default;

    /// Прочитать файл целиком. path — относительно корня ассетов,
    /// например "shaders/voxel.vert.spv". false — такого файла нет.
    virtual bool read(const char* path, std::vector<u8>& out) const = 0;
};

} // namespace platform
