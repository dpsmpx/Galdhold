/**
 * @file android_assets.h
 * @brief Платформа Android: ассеты из APK.
 */
#pragma once
#include "../assets.h"
#include <vector>

struct AAssetManager;

namespace platform {

/// Ассеты APK через AAssetManager. Менеджер живёт, пока живёт
/// активность; задаётся, когда она есть.
class AndroidAssets final : public Assets {
public:
    explicit AndroidAssets(AAssetManager* mgr = nullptr) : mgr_(mgr) {}
    void reset(AAssetManager* mgr) { mgr_ = mgr; }

    bool read(const char* path, std::vector<u8>& out) const override;

private:
    AAssetManager* mgr_ = nullptr;
};

} // namespace platform
