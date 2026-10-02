/**
 * @file dir_assets.cpp
 * @brief Платформа: ассеты из каталогов на диске.
 */
#include "dir_assets.h"
#include "../core/file_io.h"
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace platform {

DirAssets::DirAssets(std::vector<std::string> roots) : roots_(std::move(roots)) {
    for (std::string& r : roots_)
        if (!r.empty() && r.back() != '/') r.push_back('/');
}

bool DirAssets::read(const char* path, std::vector<u8>& out) const {
    for (const std::string& root : roots_) {
        std::FILE* f = sys::openFile((root + path).c_str(), "rb");
        if (!f) continue;
        std::fseek(f, 0, SEEK_END);
        const long n = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        out.resize(n > 0 ? (usize)n : 0u);
        const bool ok = n >= 0 &&
            std::fread(out.data(), 1, out.size(), f) == out.size();
        std::fclose(f);
        if (ok) return true;
    }
    out.clear();
    return false;
}

} // namespace platform
