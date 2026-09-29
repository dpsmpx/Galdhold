/**
 * @file dir_assets.h
 * @brief Платформа: ассеты из каталогов на диске.
 */
#pragma once
#include "assets.h"
#include <string>
#include <vector>

namespace platform {

/// Ассеты из каталогов: файл ищется в каждом по порядку. Так их читают
/// проверки и инструменты на компьютере — тем же путём загрузки, что
/// и игра на устройстве.
class DirAssets final : public Assets {
public:
    /// roots — каталоги; каждый со слешем на конце или без.
    explicit DirAssets(std::vector<std::string> roots);

    bool read(const char* path, std::vector<u8>& out) const override;

private:
    std::vector<std::string> roots_;
};

} // namespace platform
