/**
 * @file voice.h
 * @brief Звук: слушатель и хендл голоса движка.
 */
#pragma once
#include "../core/types.h"
#include <glm/glm.hpp>

namespace audio {

/// 3D-слушатель. Обновляется из main каждый кадр.
struct AudioListener {
    glm::vec3 position{0.f};
    glm::vec3 forward{0.f, 0.f, 1.f};
    glm::vec3 up{0.f, 1.f, 0.f};
    glm::vec3 right{1.f, 0.f, 0.f};

    void updateBasis() {
        // right = forward × up
        right = glm::cross(forward, up);
        f32 len = glm::length(right);
        if (len > 0.001f) right /= len;
    }
};

/// Хендл голоса. Индекс в пуле + генерация (для защиты от
/// повторного использования после освобождения).
struct VoiceHandle {
    i32 id = -1;   // -1 = invalid
    u32 gen = 0;

    bool valid() const { return id >= 0; }
    bool operator==(const VoiceHandle& o) const {
        return id == o.id && gen == o.gen;
    }
    bool operator!=(const VoiceHandle& o) const {
        return !(*this == o);
    }
};

} // namespace audio
