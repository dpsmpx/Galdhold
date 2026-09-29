/**
 * @file audio_output.h
 * @brief Платформа: звуковой вывод — поток, который сам просит кадры.
 */
#pragma once
#include "../core/types.h"

namespace platform {

/// Звуковой вывод платформы: стерео-поток float, который сам зовёт
/// заполнение со своего потока. На Android — AAudio, на компьютере —
/// SDL. Движок звука (audio::AudioEngine) знает только это.
class AudioOutput {
public:
    /// Заполнить frames стерео-кадров: L, R чередуются. Зовётся со
    /// звукового потока платформы.
    using Fill = void (*)(void* user, f32* out, u32 frames);
    /// Поток отключён системой (сняли наушники, отвалился Bluetooth).
    /// Зовётся с чужого потока: закрывать вывод отсюда нельзя — только
    /// пометить и переоткрыть на игровом.
    using Lost = void (*)(void* user);

    virtual ~AudioOutput() = default;

    /// Есть ли вывод на этом устройстве вообще (на Android 7 — нет).
    virtual bool available() const = 0;
    /// Открыть поток на желаемой частоте, не запуская. Настоящую частоту
    /// скажет sampleRate(): её надо узнать ДО start(), иначе первый же
    /// вызов fill увидит прежнюю.
    virtual bool open(u32 rate, Fill fill, Lost lost, void* user) = 0;
    virtual u32  sampleRate() const = 0;
    /// Пустить открытый поток. false — не вышло, поток закрыт.
    virtual bool start() = 0;
    /// Остановить и закрыть. Можно звать и на закрытом.
    virtual void close() = 0;
    virtual bool isOpen() const = 0;
};

} // namespace platform
