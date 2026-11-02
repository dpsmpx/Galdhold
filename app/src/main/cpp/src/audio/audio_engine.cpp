/**
 * @file audio_engine.cpp
 * @brief Звук: микшер голосов поверх вывода платформы (platform::AudioOutput).
 */
#include "audio_engine.h"
#include "sound.h"
#include "../core/log.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <algorithm>

namespace audio {

AudioEngine& engine() {
    static AudioEngine e;
    return e;
}

namespace {

/// Обратные вызовы вывода платформы — со звукового потока.
void fillFromEngine(void* user, f32* out, u32 frames) {
    ((AudioEngine*)user)->mixInto(out, frames);
}
void outputLost(void* user) {
    ((AudioEngine*)user)->onStreamDisconnected();
}

} // namespace

AudioEngine::AudioEngine() {
    for (i32 i = 0; i < MAX_VOICES; ++i) {
        isMusic_[i].store(false);
    }
}

AudioEngine::~AudioEngine() {
    shutdown();
}

bool AudioEngine::init(u32 sampleRate) {
    if (isRunning()) return true;
    sampleRate_ = sampleRate;
    requestedRate_ = sampleRate;

    // Проверяем вывод до синтеза банка звуков: на Android 7 (AAudio
    // нет) иначе впустую тратились бы секунды и мегабайты на то, что
    // всё равно некуда играть.
    if (!out_ || !out_->available()) return false;

    // Банк готовит звуки под частоту потока — его задаёт игра.
    if (soundBank().prepare) soundBank().prepare(sampleRate);

    disconnected_.store(false, std::memory_order_relaxed);
    reopenIn_ = 0.f;
    if (!openStream()) return false;
    wantStream_ = true;
    return true;
}

bool AudioEngine::openStream() {
    if (!out_) return false;
    if (!out_->open(requestedRate_, &fillFromEngine, &outputLost, this)) return false;
    // Частоту узнаём ДО пуска: её читает микшер на звуковом потоке, и
    // запись после пуска была гонкой с первым же обратным вызовом.
    sampleRate_ = out_->sampleRate();
    return out_->start();
}

void AudioEngine::closeStream() {
    if (out_) out_->close();
}

void AudioEngine::shutdown() {
    const bool wanted = wantStream_ || suspended_;
    wantStream_ = false;
    suspended_ = false;
    disconnected_.store(false, std::memory_order_relaxed);
    if (!isRunning() && !wanted) return;
    closeStream();

    // Через freeVoice, а не напрямую: иначе дескрипторы, выданные до
    // остановки, остались бы действительными после повторного пуска.
    for (i32 i = 0; i < MAX_VOICES; ++i) freeVoice(i);
    LOGI("AudioEngine: остановлен");
}

void AudioEngine::suspend() {
    if (!wantStream_) return;
    wantStream_ = false;
    suspended_ = true;
    disconnected_.store(false, std::memory_order_relaxed);
    closeStream();
    LOGI("AudioEngine: приостановлен");
}

bool AudioEngine::resume() {
    if (!suspended_) return isRunning();
    suspended_ = false;
    wantStream_ = true;
    disconnected_.store(false, std::memory_order_relaxed);
    reopenIn_ = 0.f;
    if (openStream()) return true;
    reopenIn_ = 1.f;   // дальше — update(), раз в секунду
    return false;
}

i32 AudioEngine::claimVoice() {
    for (i32 i = 0; i < MAX_VOICES; ++i) {
        u32 expected = VoiceState_Free;
        if (voices_[i].state.compare_exchange_strong(
                expected, VoiceState_Claimed,
                std::memory_order_acq_rel))
        {
            return i;
        }
    }
    return -1;
}

void AudioEngine::freeVoice(i32 idx) {
    if (idx < 0 || idx >= MAX_VOICES) return;
    // Поколение растёт ДО перевода в Free: заявка на слот читает его
    // после успешного CAS, то есть уже увидит новое значение.
    voices_[idx].generation.fetch_add(1, std::memory_order_relaxed);
    voices_[idx].state.store(VoiceState_Free, std::memory_order_release);
}

Voice* AudioEngine::resolve(VoiceHandle h) {
    if (!h.valid() || h.id >= MAX_VOICES) return nullptr;
    Voice& v = voices_[h.id];
    // Поколение и было придумано для этой проверки, но её нигде не
    // делали: дескриптор давно закончившегося звука продолжал
    // управлять тем, кто занял его слот следующим.
    if (v.generation.load(std::memory_order_acquire) != h.gen) return nullptr;
    return &v;
}

const Voice* AudioEngine::resolve(VoiceHandle h) const {
    if (!h.valid() || h.id >= MAX_VOICES) return nullptr;
    const Voice& v = voices_[h.id];
    if (v.generation.load(std::memory_order_acquire) != h.gen) return nullptr;
    return &v;
}

namespace {
/// Общая часть play и play3D: они отличались только двумя полями, а
/// повторяли по два десятка строк настройки голоса.
VoiceHandle startVoice(Voice& v, i32 idx, u16 id, const Sound& snd,
                       f32 gain, bool looping,
                       bool spatialized, const glm::vec3& pos,
                       std::atomic<bool>& isMusicFlag,
                       u32 part = AudioEngine::WHOLE)
{
    v.soundId = id;
    v.sound   = &snd;
    v.cursor  = 0;
    v.end     = 0;
    // Одна часть звука: с её начала до её конца. Петля и звук из одной
    // части играют целиком.
    if (part != AudioEngine::WHOLE && snd.parts > 1 && !(looping || snd.looping)) {
        const u64 len = snd.frames / snd.parts;
        const u64 p   = part % snd.parts;
        v.cursor = (p * len) << AudioEngine::FIXED_SHIFT;
        v.end    = ((p + 1) * len) << AudioEngine::FIXED_SHIFT;
    }
    v.baseGain.store(gain * snd.defaultGain, std::memory_order_relaxed);
    v.liveGain.store(gain * snd.defaultGain, std::memory_order_relaxed);
    v.atten.store(1.f, std::memory_order_relaxed);
    v.panL.store(1.f, std::memory_order_relaxed);
    v.panR.store(1.f, std::memory_order_relaxed);
    v.looping = looping || snd.looping;
    v.spatialized = spatialized;
    v.position = pos;
    v.fadeStart = 1.f;
    v.fadeTime  = 0.f;
    v.fadeDur   = 0.f;

    isMusicFlag.store(false, std::memory_order_relaxed);

    VoiceHandle h;
    h.id  = idx;
    h.gen = v.generation.load(std::memory_order_relaxed);

    // Публикуем последней строкой: до неё звуковой поток слот не видит.
    v.state.store(VoiceState_Active, std::memory_order_release);
    return h;
}

/// Звук банка по номеру; nullptr — играть нечего.
const Sound* bankSound(u16 id) {
    if (id == NO_SOUND || !soundBank().get) return nullptr;
    const Sound* snd = soundBank().get(id);
    return snd && snd->valid() ? snd : nullptr;
}
} // namespace

VoiceHandle AudioEngine::play(u16 id, f32 gain, bool looping) {
    const Sound* snd = bankSound(id);
    if (!snd) return {};

    const i32 idx = claimVoice();
    if (idx < 0) return {};

    return startVoice(voices_[idx], idx, id, *snd, gain, looping,
                      /*spatialized=*/false, glm::vec3(0.f), isMusic_[idx]);
}

VoiceHandle AudioEngine::play3D(u16 id, const glm::vec3& pos,
                                 f32 gain, bool looping, u32 part)
{
    const Sound* snd = bankSound(id);
    if (!snd) return {};

    const i32 idx = claimVoice();
    if (idx < 0) return {};

    return startVoice(voices_[idx], idx, id, *snd, gain, looping,
                      /*spatialized=*/true, pos, isMusic_[idx], part);
}

void AudioEngine::stop(VoiceHandle v, f32 fadeSec) {
    Voice* vo = resolve(v);
    if (!vo) return;
    if (vo->state.load(std::memory_order_acquire) != VoiceState_Active) return;

    // Параметры затухания выставляем ДО перевода в Freeing. Раньше
    // было наоборот, и звуковой поток мог увидеть Freeing с ещё не
    // записанной длительностью — от прошлого использования слота.
    // Если та оказывалась нулевой, затухание пропускалось целиком, и
    // звук обрывался вместо того чтобы угаснуть.
    vo->fadeTime  = 0.f;
    vo->fadeDur   = fadeSec > 0.f ? fadeSec : 0.f;
    vo->fadeStart = vo->liveGain.load(std::memory_order_relaxed) *
                    vo->atten.load(std::memory_order_relaxed);
    vo->state.store(VoiceState_Freeing, std::memory_order_release);
}

void AudioEngine::setVoiceGain(VoiceHandle v, f32 gain) {
    Voice* vo = resolve(v);
    if (!vo) return;
    // Пишем в baseGain — «сколько хочет владелец голоса», — а не в
    // liveGain. В liveGain кладёт update(), домножив на громкость
    // категории; писать туда же значило затирать настройку
    // громкости, и ползунок музыки не работал вовсе.
    vo->baseGain.store(gain, std::memory_order_relaxed);
}


void AudioEngine::setVoiceIsMusic(VoiceHandle v, bool isMusic) {
    if (!resolve(v)) return;
    isMusic_[v.id].store(isMusic, std::memory_order_relaxed);
}


u32 AudioEngine::activeVoiceCount() const {
    u32 n = 0;
    for (i32 i = 0; i < MAX_VOICES; ++i) {
        if (voices_[i].state.load(std::memory_order_relaxed) == VoiceState_Active)
            ++n;
    }
    return n;
}

void AudioEngine::applySpatial(Voice& v, const AudioListener& L) {
    if (!v.spatialized) return;

    glm::vec3 d = v.position - L.position;
    f32 dist = glm::length(d);
    if (dist < 0.01f) dist = 0.01f;

    constexpr f32 REF = 30.f;
    f32 atten = REF / (REF + dist * dist / 4.f);
    if (atten < 0.02f) atten = 0.02f;
    v.atten.store(atten, std::memory_order_relaxed);

    glm::vec3 dir = d / dist;
    f32 dot = glm::dot(dir, L.right);

    v.panL.store(1.f - std::max(0.f, dot)  * 0.75f, std::memory_order_relaxed);
    v.panR.store(1.f - std::max(0.f, -dot) * 0.75f, std::memory_order_relaxed);
}

void AudioEngine::update(f32 dt, const AudioListener& listener) {
    // Потерянный поток переоткрываем здесь, на игровом потоке. Голоса
    // не трогаем: музыка и эффекты доиграют уже в новое устройство.
    // Новое устройство может быть ещё не готово — тогда раз в секунду.
    if (wantStream_ &&
        (!isRunning() || disconnected_.load(std::memory_order_acquire))) {
        reopenIn_ -= dt;
        if (reopenIn_ <= 0.f) {
            disconnected_.store(false, std::memory_order_relaxed);
            closeStream();
            if (openStream()) LOGI("AudioEngine: поток переоткрыт");
            else              reopenIn_ = 1.f;
        }
    }

    listenerCache_ = listener;
    listenerCache_.updateBasis();

    // Phase 15: применяем объёмы к liveGain без накопления.
    // liveGain = baseGain * volMult (не зависит от аттенюации — та
    // живёт в отдельном atomic atten).
    const f32 musicVol = musicVolume_.load();
    const f32 sfxVol   = sfxVolume_.load();

    for (i32 i = 0; i < MAX_VOICES; ++i) {
        Voice& v = voices_[i];
        u32 st = v.state.load(std::memory_order_acquire);
        if (st == VoiceState_Free) continue;

        if (st == VoiceState_Active) {
            applySpatial(v, listenerCache_);

            const f32 volMult = isMusic_[i].load(std::memory_order_relaxed)
                                ? musicVol : sfxVol;
            // liveGain = «сколько хочет владелец» * громкость категории.
            v.liveGain.store(v.baseGain.load(std::memory_order_relaxed) * volMult,
                             std::memory_order_relaxed);
        }
    }
    (void)dt;
}

void AudioEngine::mixInto(f32* out, u32 frames) {
    for (u32 i = 0; i < frames * 2; ++i) out[i] = 0.f;

    const f32 master = masterVolume_.load();

    for (i32 idx = 0; idx < MAX_VOICES; ++idx) {
        Voice& v = voices_[idx];
        u32 st = v.state.load(std::memory_order_acquire);
        if (st == VoiceState_Free || st == VoiceState_Claimed) continue;

        const Sound* snd = v.sound;
        if (!snd || !snd->valid()) {
            freeVoice(idx);
            continue;
        }

        f32 fadeGain = 1.f;
        if (st == VoiceState_Freeing) {
            if (v.fadeDur <= 0.f) {
                freeVoice(idx);
                continue;
            }
            f32 t = v.fadeTime / v.fadeDur;
            if (t >= 1.f) {
                freeVoice(idx);
                continue;
            }
            fadeGain = v.fadeStart * (1.f - t);
            v.fadeTime += (f32)frames / (f32)sampleRate_;
        }

        f32 live = v.liveGain.load(std::memory_order_relaxed);
        f32 atten = v.atten.load(std::memory_order_relaxed);
        f32 baseGain = live * atten * master * fadeGain;

        const f32 gL = baseGain * v.panL.load(std::memory_order_relaxed);
        const f32 gR = baseGain * v.panR.load(std::memory_order_relaxed);

        const u32 totalFrames = snd->frames;
        // Курсор — в долях сэмпла источника, 16.16.
        //
        // Звук может быть записан не с той частотой, с какой играет
        // поток: музыка генерируется на 12 кГц, потому что синусный
        // пэд выше шести килогерц ничего не содержит, а память за
        // шестнадцать дорожек платится настоящая. Шаг курсора равен
        // отношению частот; при совпадающих частотах он ровно
        // 65536, дробная часть всегда ноль, и для прежних звуков
        // ничего не меняется.
        const u64 step = snd->sampleRate == sampleRate_
                       ? (u64)FIXED_ONE
                       : ((u64)snd->sampleRate * FIXED_ONE) / (sampleRate_ ? sampleRate_ : 1);
        // Одиночный голос части кончается с её концом (Voice::end).
        const u64 total = !v.looping && v.end ? v.end : (u64)totalFrames * FIXED_ONE;
        u64 cursor = v.cursor;
        bool loop = v.looping;

        // Голос, которого не слышно, смешивать незачем — но положение
        // в сэмплах двигать обязательно. Музыкальные петли играют все
        // четыре сразу и всегда, а слышна из них одна: остальные
        // ждут своей очереди на нулевой громкости, и переключение
        // треков — это плавная смена громкостей, а не перезапуск.
        // Если у молчащего голоса остановить курсор, при возврате
        // громкости он продолжит с давно устаревшего места, и
        // переход прозвучит рывком.
        //
        // Без этого звуковой поток каждый вызов честно перемножал
        // тишину: четыре петли вместо одной, на потоке с жёстким
        // сроком отдачи буфера.
        constexpr f32 SILENCE = 1e-4f;
        if (gL < SILENCE && gR < SILENCE) {
            cursor += (u64)frames * step;
            if (cursor >= total) {
                if (loop) cursor %= (total ? total : 1);
                else { freeVoice(idx); continue; }
            }
            const u32 stQuiet = v.state.load(std::memory_order_relaxed);
            if (stQuiet == VoiceState_Active || stQuiet == VoiceState_Freeing)
                v.cursor = cursor;
            continue;
        }

        // Голос кончился в этом буфере: слот отдан, и курсор писать
        // нельзя — игровой поток мог занять слот новым звуком сразу после
        // freeVoice, и проверка состояния ниже увидела бы его «Active».
        bool freed = false;
        for (u32 i = 0; i < frames; ++i) {
            if (cursor >= total) {
                if (loop) {
                    cursor = total ? (cursor % total) : 0;
                } else {
                    freeVoice(idx);
                    freed = true;
                    break;
                }
            }
            const u32 i0 = (u32)(cursor >> FIXED_SHIFT);
            // Следующий сэмпл: у петли — через стык, у одиночного
            // звука — он же сам. Без этого хвост дорожки, играемой с
            // пониженной частотой, тянулся бы в тишину ступенькой.
            const u32 i1 = (i0 + 1u < totalFrames) ? (i0 + 1u)
                                                   : (loop ? 0u : i0);
            const f32 frac = (f32)(cursor & (FIXED_ONE - 1)) * (1.f / (f32)FIXED_ONE);
            const f32 s = snd->samples[i0] * (1.f - frac) + snd->samples[i1] * frac;
            out[i * 2 + 0] += s * gL;
            out[i * 2 + 1] += s * gR;
            cursor += step;
        }
        if (freed) continue;

        // Положение в сэмплах сохраняем и для затухающего голоса.
        // Раньше — только для активного, и затухание проигрывало один
        // и тот же кусок буфера снова и снова: вместо угасания
        // получалось жужжание. Освобождённый слот не трогаем: его
        // мог уже занять другой звук и обнулить курсор.
        const u32 stNow = v.state.load(std::memory_order_relaxed);
        if (stNow == VoiceState_Active || stNow == VoiceState_Freeing) {
            v.cursor = cursor;
        }
    }

    for (u32 i = 0; i < frames * 2; ++i) {
        f32 x = out[i];
        if (x > 1.f) x = 1.f;
        if (x < -1.f) x = -1.f;
        out[i] = x;
    }
}

} // namespace audio
