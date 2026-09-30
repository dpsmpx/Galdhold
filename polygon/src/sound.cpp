/**
 * @file sound.cpp
 * @brief Полигон: свой банк звуков и вывод, который слышит проверка.
 */
#include "sound.h"
#include "audio/sound.h"
#include <cmath>

namespace polygon {

namespace {

audio::Sound gSounds[SOUND_COUNT];

/// Шум без общего генератора: значение — от номера отсчёта.
f32 hashNoise(u32 i) {
    u32 x = i * 747796405u + 2891336453u;
    x = ((x >> ((x >> 28) + 4)) ^ x) * 277803737u;
    x = (x >> 22) ^ x;
    return (f32)(x & 0xFFFF) / 32767.5f - 1.f;
}

void synth(audio::Sound& s, u32 rate, f32 seconds, bool loop, f32 (*wave)(f32 t, f32 k)) {
    s.sampleRate = rate;
    s.frames = (u32)(seconds * (f32)rate);
    s.looping = loop;
    s.samples.resize(s.frames);
    for (u32 i = 0; i < s.frames; ++i) {
        const f32 t = (f32)i / (f32)rate;
        const f32 k = (f32)i / (f32)s.frames;   // 0..1 по длине
        s.samples[i] = wave(t, k);
    }
}

void prepare(u32 rate) {
    constexpr f32 TAU = 6.2831853f;
    synth(gSounds[SOUND_CLICK], rate, 0.06f, false, [](f32 t, f32 k) {
        return std::sin(TAU * 880.f * t) * (1.f - k) * 0.6f;
    });
    synth(gSounds[SOUND_STEP], rate, 0.05f, false, [](f32 t, f32 k) {
        return hashNoise((u32)(t * 48000.f)) * (1.f - k) * (1.f - k) * 0.5f;
    });
    // Гул — целое число периодов на петлю: без щелчка на стыке.
    synth(gSounds[SOUND_HUM], rate, 0.5f, true, [](f32 t, f32) {
        return std::sin(TAU * 220.f * t) * 0.3f;
    });
}

const audio::Sound* get(u16 id) {
    if (id == audio::NO_SOUND || id >= SOUND_COUNT) return nullptr;
    const audio::Sound& s = gSounds[id];
    return s.valid() ? &s : nullptr;
}

} // namespace

void installSounds() {
    audio::SoundBank bank;
    bank.prepare = &prepare;
    bank.get = &get;
    audio::setSoundBank(bank);
}

bool CaptureOutput::open(u32 rate, Fill fill, Lost, void* user) {
    rate_ = rate ? rate : 48000;
    fill_ = fill;
    user_ = user;
    open_ = fill != nullptr;
    return open_;
}

void CaptureOutput::pull(u32 frames, std::vector<f32>& out) {
    out.assign((usize)frames * 2, 0.f);
    if (open_ && fill_) fill_(user_, out.data(), frames);
}

} // namespace polygon
