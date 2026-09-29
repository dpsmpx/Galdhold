/**
 * @file aaudio_output.h
 * @brief Платформа Android: звуковой вывод через AAudio.
 */
#pragma once
#include "../audio_output.h"

struct AAudioStreamStruct;

namespace platform {

/// Вывод AAudio. Библиотека берётся в рантайме: AAudio появился в
/// Android 8.0, а игра запускается и на 7-м — там вывода просто нет.
class AndroidAudioOutput final : public AudioOutput {
public:
    ~AndroidAudioOutput() override { close(); }

    bool available() const override;
    bool open(u32 rate, Fill fill, Lost lost, void* user) override;
    u32  sampleRate() const override { return rate_; }
    bool start() override;
    void close() override;
    bool isOpen() const override { return stream_ != nullptr; }

    /// Для обратных вызовов AAudio.
    void fill(f32* out, u32 frames) { if (fill_) fill_(user_, out, frames); }
    void lost() { if (lost_) lost_(user_); }

private:
    AAudioStreamStruct* stream_ = nullptr;
    u32   rate_ = 48000;
    Fill  fill_ = nullptr;
    Lost  lost_ = nullptr;
    void* user_ = nullptr;
};

} // namespace platform
