/**
 * @file android_assets.cpp
 * @brief Платформа Android: ассеты из APK.
 */
#include "android_assets.h"
#include <android/asset_manager.h>
#include <cstring>
#include <vector>

namespace platform {

bool AndroidAssets::read(const char* path, std::vector<u8>& out) const {
    out.clear();
    if (!mgr_) return false;
    AAsset* a = AAssetManager_open(mgr_, path, AASSET_MODE_BUFFER);
    if (!a) return false;
    const usize size = (usize)AAsset_getLength(a);
    const void* data = AAsset_getBuffer(a);
    const bool ok = data != nullptr || size == 0;
    if (ok && size) {
        out.resize(size);
        std::memcpy(out.data(), data, size);
    }
    AAsset_close(a);
    return ok;
}

} // namespace platform
