/**
 * @file sound.h
 * @brief Полигон: свой банк звуков и вывод, который слышит проверка.
 *
 * Звуки у движка берутся из банка по номеру (audio/sound.h), а какие они
 * — решает потребитель. У полигона три синтезированных звука: щелчок,
 * шаг и гул; ни файлов, ни музыки Galdhold.
 *
 * Без окна звукового устройства нет, но микшер движка проверить надо
 * целиком — от play() до кадров в потоке. CaptureOutput — вывод
 * платформы, который никуда не играет, а отдаёт смешанное тому, кто
 * просит: сценарий автоматического режима тянет кадры сам.
 */
#pragma once
#include "core/types.h"
#include "platform/audio_output.h"
#include <vector>

namespace polygon {

enum SoundId : u16 {
    SOUND_CLICK = 1,   ///< короткий щелчок интерфейса
    SOUND_STEP,        ///< шаг: шумовая вспышка
    SOUND_HUM,         ///< гул: петля, пока не остановят
    SOUND_COUNT
};

/// Поставить банк полигона движку: звуки синтезируются под частоту
/// потока при AudioEngine::init.
void installSounds();

/// Вывод, который играет в память.
class CaptureOutput final : public platform::AudioOutput {
public:
    bool available() const override { return true; }
    bool open(u32 rate, Fill fill, Lost lost, void* user) override;
    u32  sampleRate() const override { return rate_; }
    bool start() override { return open_; }
    void close() override { open_ = false; fill_ = nullptr; }
    bool isOpen() const override { return open_; }

    /// Взять у микшера `frames` кадров (стерео, по два числа на кадр).
    void pull(u32 frames, std::vector<f32>& out);

private:
    u32   rate_ = 48000;
    bool  open_ = false;
    Fill  fill_ = nullptr;
    void* user_ = nullptr;
};

} // namespace polygon
