/**
 * @file sound_registry.cpp
 * @brief Звук: движок AAudio, процедурные эффекты, динамическая музыка.
 */
#include "sound_registry.h"
#include "../core/log.h"
#include <cmath>
#include <cstring>
#include <algorithm>

namespace audio {

namespace {

// ============================================================
// Детерминированный PRNG для генерации.
// ============================================================
struct Rng {
    u32 s;
    explicit Rng(u32 seed) : s(seed ? seed : 1) {}
    u32 next() {
        s = s * 1103515245u + 12345u;
        return s;
    }
    // [-1, 1]
    f32 noise() {
        u32 v = next() >> 16;
        return ((f32)v / 32767.5f) - 1.f;
    }
};

// ============================================================
// Огибающая. Затухание — экспоненциальное, rate в 1/с.
// ============================================================
/// Линейная смесь. Своя, чтобы не тащить glm в генератор звука.
inline f32 glm_mix(f32 a, f32 b, f32 k) { return a + (b - a) * k; }

inline f32 expoDecay(f32 t, f32 rate) {
    return std::exp(-t * rate);
}

// ============================================================
// Базовые генераторы.
// ============================================================

// Шум с экспоненциальным затуханием. cutoff 0..1 (грубый low-pass).
void genNoiseBurst(Sound& s, u32 sr, f32 dur, f32 amp,
                   f32 decayRate, f32 lowpass)
{
    u32 n = (u32)(sr * dur);
    s.samples.resize(n);
    s.frames = n;
    s.sampleRate = sr;

    Rng r(0xDEADBEEFu);
    f32 prev = 0.f;
    for (u32 i = 0; i < n; ++i) {
        f32 t = (f32)i / (f32)sr;
        f32 raw = r.noise();
        // Simple one-pole low-pass: y = y + alpha*(x - y)
        prev = prev + lowpass * (raw - prev);
        f32 env = expoDecay(t, decayRate);
        s.samples[i] = prev * env * amp;
    }
}

// Удар сердца: «тук-тук» — два низких глухих удара, второй тише.
// Синус с падением высоты от f0 и быстрым затуханием, чуть шума для
// мягкости; без верхов — сквозь шум боя слышен, а не режет.
void genHeartbeat(Sound& s, u32 sr) {
    const f32 dur = 0.46f;
    const u32 n = (u32)(sr * dur);
    s.samples.assign(n, 0.f);
    s.frames = n;
    s.sampleRate = sr;
    struct Beat { f32 t0, f0, amp; };
    const Beat beats[2] = { { 0.f, 62.f, 0.80f }, { 0.20f, 54.f, 0.55f } };
    Rng r(0x4EA27u);
    for (const Beat& b : beats) {
        f32 phase = 0.f, soft = 0.f;
        for (u32 i = (u32)(b.t0 * sr); i < n; ++i) {
            const f32 t = (f32)i / (f32)sr - b.t0;
            if (t > 0.22f) break;
            const f32 f = b.f0 * (1.f + 0.6f * std::exp(-t * 40.f));
            phase += 6.2831853f * f / (f32)sr;
            soft += 0.05f * (r.noise() - soft);
            const f32 attack = std::min(1.f, t / 0.006f);
            s.samples[i] += (std::sin(phase) + soft * 0.3f) * attack * expoDecay(t, 22.f) * b.amp;
        }
    }
}

// Sweep — меняет частоту от f0 к f1.
void genSweepTone(Sound& s, u32 sr, f32 dur, f32 f0, f32 f1, f32 amp,
                  f32 decayRate)
{
    u32 n = (u32)(sr * dur);
    s.samples.resize(n);
    s.frames = n;
    s.sampleRate = sr;

    f32 phase = 0.f;
    for (u32 i = 0; i < n; ++i) {
        f32 t = (f32)i / (f32)sr;
        f32 tt = t / dur;
        f32 freq = f0 + (f1 - f0) * tt;
        phase += freq * 6.2831853f / (f32)sr;
        f32 env = expoDecay(t, decayRate);
        s.samples[i] = std::sin(phase) * env * amp;
    }
}

// Комбинация двух тонов (быстрый "blip").
void genTwoToneBlip(Sound& s, u32 sr, f32 dur,
                    f32 f1, f32 f2, f32 amp)
{
    u32 n = (u32)(sr * dur);
    s.samples.resize(n);
    s.frames = n;
    s.sampleRate = sr;

    f32 half = dur * 0.5f;
    f32 phase = 0.f;
    for (u32 i = 0; i < n; ++i) {
        f32 t = (f32)i / (f32)sr;
        f32 freq = (t < half) ? f1 : f2;
        phase += freq * 6.2831853f / (f32)sr;
        f32 env = (t < half)
            ? expoDecay(t, 30.f)
            : expoDecay(t - half, 40.f);
        s.samples[i] = std::sin(phase) * env * amp;
    }
}

// Резонансный удар (металл): смесь синуса с узкой полосой.
void genMetallicHit(Sound& s, u32 sr, f32 dur, f32 baseFreq, f32 amp)
{
    u32 n = (u32)(sr * dur);
    s.samples.resize(n);
    s.frames = n;
    s.sampleRate = sr;

    Rng r(0xACE1u);
    for (u32 i = 0; i < n; ++i) {
        f32 t = (f32)i / (f32)sr;
        f32 env = expoDecay(t, 22.f);
        // Несколько обертонов
        f32 v = 0.f;
        v += std::sin(t * baseFreq * 6.2831853f) * 0.5f;
        v += std::sin(t * baseFreq * 2.01f * 6.2831853f) * 0.3f;
        v += std::sin(t * baseFreq * 3.97f * 6.2831853f) * 0.2f;
        v += r.noise() * 0.15f * expoDecay(t, 60.f);
        s.samples[i] = v * env * amp;
    }
}

// Клац (удар по камню/дереву).
void genClick(Sound& s, u32 sr, f32 dur, f32 amp, f32 lowpass)
{
    u32 n = (u32)(sr * dur);
    s.samples.resize(n);
    s.frames = n;
    s.sampleRate = sr;

    Rng r(0xBEEFu);
    f32 prev = 0.f;
    for (u32 i = 0; i < n; ++i) {
        f32 t = (f32)i / (f32)sr;
        f32 raw = r.noise();
        prev = prev + lowpass * (raw - prev);
        f32 env = expoDecay(t, 80.f);
        s.samples[i] = prev * env * amp;
    }
}

// Свист (замах оружия): полосовой шум со sweep по частоте.
void genWhoosh(Sound& s, u32 sr, f32 dur, f32 amp, f32 startAmp)
{
    u32 n = (u32)(sr * dur);
    s.samples.resize(n);
    s.frames = n;
    s.sampleRate = sr;

    Rng r(0x1234u);
    // Один фильтр с меняющейся cutoff — эмуляция свиста
    f32 lp = 0.f;
    for (u32 i = 0; i < n; ++i) {
        f32 t = (f32)i / (f32)sr;
        f32 tt = t / dur;
        // Cutoff растёт в середине, падает в конце
        f32 cutoff = startAmp + (1.f - startAmp) * std::sin(tt * 3.14159f);
        cutoff = std::clamp(cutoff, 0.05f, 0.95f);
        lp += cutoff * (r.noise() - lp);
        // Envelope колоколом
        f32 env = std::sin(tt * 3.14159f);
        s.samples[i] = lp * env * amp;
    }
}

// Аккорд из нескольких синусов с медленной огибающей (для музыкальных пэдов).
void addChordTo(Sound& s, u32 sr, f32 startTime, f32 duration,
                f32 f1, f32 f2, f32 f3, f32 amp)
{
    u32 startFrame = (u32)(startTime * sr);
    u32 durFrames  = (u32)(duration * sr);

    for (u32 i = 0; i < durFrames; ++i) {
        u32 idx = startFrame + i;
        if (idx >= s.samples.size()) break;
        f32 t = (f32)i / (f32)sr;
        f32 tt = t / duration;
        // Bell envelope
        f32 env = std::sin(tt * 3.14159f);
        env *= env;   // soft attack/release
        f32 v = 0.f;
        v += std::sin(t * f1 * 6.2831853f) * 0.45f;
        v += std::sin(t * f2 * 6.2831853f) * 0.35f;
        v += std::sin(t * f3 * 6.2831853f) * 0.20f;
        s.samples[idx] += v * env * amp;
    }
}

// Простой kick (для боевой музыки).
void addKick(Sound& s, u32 sr, f32 startTime, f32 amp)
{
    f32 dur = 0.20f;
    u32 startFrame = (u32)(startTime * sr);
    u32 durFrames  = (u32)(dur * sr);
    f32 phase = 0.f;

    for (u32 i = 0; i < durFrames; ++i) {
        u32 idx = startFrame + i;
        if (idx >= s.samples.size()) break;
        f32 t = (f32)i / (f32)sr;
        // Частота падает с 180 до 60
        f32 freq = 60.f + 120.f * expoDecay(t, 25.f);
        phase += freq * 6.2831853f / (f32)sr;
        f32 env = expoDecay(t, 12.f);
        s.samples[idx] += std::sin(phase) * env * amp;
    }
}

// ============================================================
// Генерация каждой звуковой дорожки.
// ============================================================

/// Из чего сложен шаг.
///
/// Прежний шаг был одной вспышкой отфильтрованного шума в
/// восемьдесят миллисекунд — то есть ЩЕЛЧКОМ. Щелчок и слышался:
/// «тук-тук-тук» одинаковой высоты, по камню и по траве почти
/// одинаково.
///
/// Настоящий шаг состоит из двух частей, и слышно именно их: удар
/// пятки — короткий низкий толчок, и следом шорох, с каким нога
/// доезжает по поверхности. По соотношению этих двух и узнают, по
/// чему идут: по камню удар резкий и шороха почти нет, по траве
/// удара нет вовсе, а шорох длинный.
struct StepVoice {
    f32 dur;          ///< длительность, с
    f32 thumpFreq;    ///< частота удара пятки, Гц
    f32 thumpDecay;   ///< как быстро он гаснет
    f32 thumpAmp;     ///< и насколько он слышен
    f32 crunchLP;     ///< яркость шороха, 0..1
    f32 crunchDecay;
    f32 crunchAmp;
    f32 crunchDelay;  ///< на сколько шорох отстаёт от удара, с
    f32 grain;        ///< зернистость: 0 — ровное шипение, 1 — крупинки
    f32 ring;         ///< призвук: доска гудит, камень звенит
};

void genFootstepSet(Sound& s, u32 sr, const StepVoice& v, u32 seed, f32 amp) {
    // Четыре варианта: одинаковый шаг подряд слышен как запись.
    const u32 oneN = (u32)((f32)sr * v.dur);
    const u32 totalN = oneN * 4;
    s.samples.assign(totalN, 0.f);
    s.frames = totalN;
    s.sampleRate = sr;
    // Встык, а играется одна (Sound::parts; AUDIO-001): весь буфер
    // звучал четырьмя шагами на каждый шаг.
    s.parts = 4;

    Rng r(seed);
    for (i32 k = 0; k < 4; ++k) {
        // Каждый шаг чуть иной: высота удара, скорость затухания и
        // громкость гуляют. Ровно повторённый звук ухо ловит сразу.
        const f32 pitch = 0.88f + 0.24f * ((f32)(r.next() % 100) / 100.f);
        const f32 gain  = amp * (0.82f + 0.18f * ((f32)(r.next() % 100) / 100.f));
        const f32 delay = v.crunchDelay *
                          (0.7f + 0.6f * ((f32)(r.next() % 100) / 100.f));

        f32 lp = 0.f;
        f32 grainHold = 0.f;
        i32 grainLeft = 0;

        for (u32 i = 0; i < oneN; ++i) {
            const f32 t = (f32)i / (f32)sr;

            // ---- Удар пятки ----
            f32 thump = 0.f;
            if (v.thumpAmp > 0.f) {
                const f32 f = v.thumpFreq * pitch;
                thump = std::sin(6.2831853f * f * t) *
                        expoDecay(t, v.thumpDecay) * v.thumpAmp;
                // Призвук: доска отзывается октавой выше и дольше.
                if (v.ring > 0.f)
                    thump += std::sin(6.2831853f * f * 2.02f * t) *
                             expoDecay(t, v.thumpDecay * 0.45f) *
                             v.thumpAmp * v.ring;
            }

            // ---- Шорох ----
            f32 crunch = 0.f;
            if (t >= delay) {
                f32 raw = r.noise();
                // Зернистость: шум не ровный, а рассыпанный на
                // крупинки. Трава и песок отличаются от камня именно
                // этим — не тембром, а тем, что шорох дробный.
                if (v.grain > 0.f) {
                    if (grainLeft <= 0) {
                        grainLeft = 1 + (i32)(r.next() % 6u);
                        grainHold = raw;
                    }
                    --grainLeft;
                    raw = glm_mix(raw, grainHold, v.grain);
                }
                lp += v.crunchLP * (raw - lp);
                crunch = lp * expoDecay(t - delay, v.crunchDecay) * v.crunchAmp;
            }

            s.samples[(u32)k * oneN + i] = (thump + crunch) * gain;
        }
    }
}

/// Шум дождя: сплошной, ровный, зацикленный.
///
/// Не набор капель, а именно ШУМ: отдельные капли на слух
/// складываются в треск, а дождь слышится как широкая полоса с
/// медленно гуляющей плотностью. Гуляет она оттого, что ветер
/// приносит заряды.
void genRain(Sound& s, u32 sr) {
    // Четыре секунды: короче — и петля слышна как повтор.
    const f32 dur = 4.f;
    const u32 n = (u32)((f32)sr * dur);
    s.samples.assign(n, 0.f);
    s.frames = n;
    s.sampleRate = sr;
    s.looping = true;
    s.defaultGain = 0.6f;

    Rng r(0x2A19u);
    f32 hi = 0.f, lo = 0.f;
    for (u32 i = 0; i < n; ++i) {
        const f32 t = (f32)i / (f32)sr;
        const f32 raw = r.noise();

        // Два слоя: шипение струй и гул ливня. Один только верх
        // звучит как радиопомеха, один низ — как ветер в трубе.
        hi += 0.45f * (raw - hi);
        lo += 0.06f * (raw - lo);

        // Плотность гуляет: заряд налетел, заряд ушёл.
        const f32 swell = 0.78f + 0.22f * std::sin(6.2831853f * 0.21f * t)
                                * std::sin(6.2831853f * 0.07f * t);

        f32 v = (hi * 0.75f + lo * 1.8f) * swell;

        // Стык петли сшивается: разрыв волны в точке склейки
        // слышится щелчком раз в четыре секунды.
        const f32 edge = 0.08f;
        if (t < edge)            v *= t / edge;
        if (t > dur - edge)      v *= (dur - t) / edge;

        s.samples[i] = v;
    }

    // Нормировка. Два слоя, сложенные с разным весом, дают пик выше
    // единицы — и это не «громко», это клиппинг: всё, что выше,
    // срезается в квадрат и хрипит.
    f32 peak = 0.f;
    for (f32 v : s.samples) peak = std::max(peak, std::fabs(v));
    if (peak > 0.f) {
        const f32 k = 0.70f / peak;
        for (f32& v : s.samples) v *= k;
    }
}

// ============================================================
// Генерация музыки — отдельная функция.
// ============================================================

// ============================================================
// Музыка места: один генератор, шестнадцать рецептов.
// ============================================================
//
// У каждого биома и каждого уклада деревни своя дорожка. Писать
// шестнадцать функций по сорок строк значило бы шестнадцать раз
// повторить нормировку, сшивку петли и огибающую — и разойтись в
// них. Отличается музыка мест не устройством, а ладом, темпом,
// плотностью мелодии и шумовым слоем: это и есть рецепт.

/// Лад: полутона ступеней от корня.
enum class Mode : u8 { Major = 0, Minor, PentaMajor, Phrygian, WholeTone,
                       Lydian, Mixolydian, Count };

/// Ступени лада. Длина — сколько их в октаве.
struct ScaleDef { const i8* steps; u8 count; };

inline ScaleDef scaleOf(Mode m) {
    static const i8 MAJOR[]      = { 0, 2, 4, 5, 7, 9, 11 };
    static const i8 MINOR[]      = { 0, 2, 3, 5, 7, 8, 10 };
    static const i8 PENTA[]      = { 0, 2, 4, 7, 9 };
    static const i8 PHRYGIAN[]   = { 0, 1, 3, 5, 7, 8, 10 };
    static const i8 WHOLE[]      = { 0, 2, 4, 6, 8, 10 };
    static const i8 LYDIAN[]     = { 0, 2, 4, 6, 7, 9, 11 };
    static const i8 MIXO[]       = { 0, 2, 4, 5, 7, 9, 10 };
    switch (m) {
        case Mode::Minor:      return { MINOR,    7 };
        case Mode::PentaMajor: return { PENTA,    5 };
        case Mode::Phrygian:   return { PHRYGIAN, 7 };
        case Mode::WholeTone:  return { WHOLE,    6 };
        case Mode::Lydian:     return { LYDIAN,   7 };
        case Mode::Mixolydian: return { MIXO,     7 };
        default:               return { MAJOR,    7 };
    }
}

inline f32 semitone(f32 root, f32 st) {
    return root * std::pow(2.f, st / 12.f);
}

/// Рецепт дорожки места.
struct PlaceMusic {
    f32  root;          ///< корень, Гц
    Mode mode;
    f32  barSec;        ///< сколько длится один аккорд
    i8   chord[4];      ///< корни четырёх аккордов, полутона от root
    u8   notesPerBar;   ///< плотность мелодии; 0 — без мелодии вовсе
    f32  melodyUp;      ///< на сколько октав мелодия выше корня
    f32  padAmp;
    f32  melAmp;
    f32  airAmp;        ///< шумовой слой: ветер, прибой, шорох
    f32  airBright;     ///< 0 — гул, 1 — свист
    f32  pulseHz;       ///< тремоло пэда; 0 — ровно
    f32  detune;        ///< расстройка второго голоса, полутона
    u32  seed;
    f32  gain;
};

/// Синтез дорожки по рецепту.
///
/// Четыре аккорда по barSec, поверх — редкая мелодия из ступеней
/// лада и ровный шумовой слой. Петля сшивается по краям: разрыв
/// волны в точке склейки слышится щелчком каждые двадцать секунд, а
/// музыка играет часами.
void genPlaceMusic(Sound& s, u32 sr, const PlaceMusic& p) {
    const f32 dur = p.barSec * 4.f;
    const u32 n = (u32)((f32)sr * dur);
    s.samples.assign(n, 0.f);
    s.frames = n;
    s.sampleRate = sr;
    s.looping = true;
    s.defaultGain = p.gain;

    const ScaleDef sc = scaleOf(p.mode);
    // Терция лада — вторая ступень гаммы, квинта — четвёртая у
    // пятиступенных ладов и пятая у семиступенных. Аккорд строится
    // из лада, а не из зашитой мажорной тройки: иначе фригийский
    // биом звучал бы мажорно, и весь рецепт был бы впустую.
    const u8 thirdIdx = 2u;
    const u8 fifthIdx = (sc.count >= 7) ? 4u : 3u;

    // ---- Пэд ----
    for (u32 bar = 0; bar < 4; ++bar) {
        const f32 t0 = (f32)bar * p.barSec;
        const f32 base = semitone(p.root, (f32)p.chord[bar]);
        const f32 f1 = base;
        const f32 f2 = semitone(base, (f32)sc.steps[thirdIdx % sc.count]);
        const f32 f3 = semitone(base, (f32)sc.steps[fifthIdx % sc.count]);

        const u32 start = (u32)(t0 * (f32)sr);
        const u32 nf    = (u32)(p.barSec * (f32)sr);
        for (u32 j = 0; j < nf; ++j) {
            const u32 idx = start + j;
            if (idx >= n) break;
            const f32 t = (f32)j / (f32)sr;
            const f32 tt = t / p.barSec;
            f32 env = std::sin(tt * 3.14159265f);
            env *= env;
            // Тремоло: болото и вулкан дышат, равнина — нет.
            if (p.pulseHz > 0.f)
                env *= 0.72f + 0.28f * std::sin(6.2831853f * p.pulseHz * (t0 + t));

            const f32 tw = (t0 + t);   // расстроенный голос считаем от начала петли
            f32 v = 0.f;
            v += std::sin(tw * f1 * 6.2831853f) * 0.45f;
            v += std::sin(tw * f2 * 6.2831853f) * 0.32f;
            v += std::sin(tw * f3 * 6.2831853f) * 0.22f;
            if (p.detune != 0.f) {
                const f32 d = semitone(f1, p.detune);
                v += std::sin(tw * d * 6.2831853f) * 0.24f;
            }
            s.samples[idx] += v * env * p.padAmp;
        }
    }

    // ---- Мелодия ----
    if (p.notesPerBar > 0) {
        Rng r(p.seed);
        const f32 noteDur = p.barSec / (f32)p.notesPerBar;
        const f32 melRoot = p.root * std::pow(2.f, p.melodyUp);
        const u32 total = 4u * p.notesPerBar;
        for (u32 k = 0; k < total; ++k) {
            // Не каждую долю: ровная цепочка нот звучит как гамма.
            if ((r.next() & 3u) == 0u) continue;
            const f32 t0 = (f32)k * noteDur;
            const u8  deg = (u8)(r.next() % sc.count);
            const f32 oct = (r.next() & 7u) == 0u ? 12.f : 0.f;
            const f32 f = semitone(melRoot, (f32)sc.steps[deg] + oct);
            const u32 start = (u32)(t0 * (f32)sr);
            const u32 nf = (u32)(noteDur * 0.9f * (f32)sr);
            for (u32 j = 0; j < nf; ++j) {
                const u32 idx = start + j;
                if (idx >= n) break;
                const f32 t = (f32)j / (f32)sr;
                const f32 tt = t / (noteDur * 0.9f);
                f32 env = std::sin(tt * 3.14159265f);
                env *= env;
                s.samples[idx] += std::sin(t * f * 6.2831853f) * env * p.melAmp;
            }
        }
    }

    // ---- Шумовой слой ----
    //
    // Прибой у океана, позёмка в тундре, шелест в лесу. Один
    // однополюсный фильтр: чем выше airBright, тем ближе к свисту.
    if (p.airAmp > 0.f) {
        Rng r(p.seed ^ 0x5EEDu);
        const f32 alpha = 0.02f + 0.40f * p.airBright;
        f32 lp = 0.f;
        for (u32 i = 0; i < n; ++i) {
            const f32 t = (f32)i / (f32)sr;
            lp += alpha * (r.noise() - lp);
            const f32 swell = 0.7f + 0.3f * std::sin(6.2831853f * (0.11f / p.barSec) * t);
            s.samples[i] += lp * swell * p.airAmp * 2.4f;
        }
    }

    // ---- Сшивка петли ----
    {
        const f32 edge = 0.12f;
        const u32 ne = (u32)(edge * (f32)sr);
        for (u32 i = 0; i < ne && i < n; ++i) {
            const f32 k = (f32)i / (f32)ne;
            s.samples[i] *= k;
            s.samples[n - 1 - i] *= k;
        }
    }

    // ---- Нормировка ----
    //
    // Пэд, мелодия и шум складываются с разным весом и дают пик выше
    // единицы. Это не «громко», это клиппинг: всё, что выше, срезается
    // в квадрат и хрипит.
    f32 peak = 0.f;
    for (f32 v : s.samples) peak = std::max(peak, std::fabs(v));
    if (peak > 0.f) {
        const f32 k = 0.85f / peak;
        for (f32& v : s.samples) v *= k;
    }
}

/// Рецепты биомов. Порядок — world::BiomeId.
inline const PlaceMusic* biomeMusicTable() {
    static const PlaceMusic T[MUSIC_BIOME_COUNT] = {
        // Океан: широко и медленно, снизу прибой.
        {  65.41f, Mode::Major,      6.0f, {  0, -5, -7, -3 }, 1, 2.0f,
           0.30f, 0.07f, 0.22f, 0.10f, 0.08f,  0.00f, 0x0Cu, 0.42f },
        // Пляж: светло, коротко, шорох песка.
        { 130.81f, Mode::Major,      4.0f, {  0,  5,  7,  2 }, 2, 1.0f,
           0.26f, 0.10f, 0.13f, 0.55f, 0.00f,  0.00f, 0x1Bu, 0.44f },
        // Равнина: простор, мажорная пентатоника, почти без шума.
        { 146.83f, Mode::PentaMajor, 4.0f, {  0,  7,  5,  9 }, 2, 1.0f,
           0.28f, 0.11f, 0.05f, 0.35f, 0.00f,  0.00f, 0x2Au, 0.46f },
        // Лес: тёплый минор, мелодия чаще, шелест листвы.
        { 110.00f, Mode::Minor,      4.0f, {  0, -3,  5,  3 }, 3, 2.0f,
           0.27f, 0.09f, 0.09f, 0.45f, 0.00f,  0.00f, 0x3Du, 0.45f },
        // Тайга: холодно и редко, высокий свист позёмки.
        {  98.00f, Mode::Minor,      5.0f, {  0, -5,  3, -2 }, 1, 2.0f,
           0.26f, 0.08f, 0.11f, 0.80f, 0.00f,  0.00f, 0x4Eu, 0.43f },
        // Пустыня: фригийский лад — вторая ступень пониженная.
        { 123.47f, Mode::Phrygian,   5.0f, {  0,  1,  5,  1 }, 2, 1.0f,
           0.25f, 0.10f, 0.15f, 0.70f, 0.00f,  0.00f, 0x5Fu, 0.43f },
        // Саванна: миксолидийский, пульсирующий, бодрый шаг.
        { 146.83f, Mode::Mixolydian, 3.0f, {  0, -2,  5,  3 }, 3, 1.0f,
           0.26f, 0.11f, 0.07f, 0.50f, 2.00f,  0.00f, 0x6Au, 0.45f },
        // Тундра: целотонный лад — ни мажора, ни минора, пустота.
        {  87.31f, Mode::WholeTone,  7.0f, {  0,  2, -2,  4 }, 1, 2.0f,
           0.24f, 0.07f, 0.13f, 0.85f, 0.00f,  0.00f, 0x7Bu, 0.41f },
        // Горы: лидийский, величаво, медленно.
        {  73.42f, Mode::Lydian,     6.0f, {  0,  7,  2,  9 }, 1, 2.0f,
           0.29f, 0.08f, 0.10f, 0.30f, 0.00f,  0.00f, 0x8Cu, 0.44f },
        // Болото: вязко, низко, пэд дышит.
        {  61.74f, Mode::Minor,      6.0f, {  0, -2,  3, -5 }, 1, 2.0f,
           0.30f, 0.06f, 0.18f, 0.15f, 0.60f,  0.00f, 0x9Du, 0.40f },
        // Вулкан: гул без мелодии, расстроенный голос, тревожный пульс.
        {  55.00f, Mode::Phrygian,   5.0f, {  0,  1, -4,  1 }, 0, 0.0f,
           0.34f, 0.00f, 0.24f, 0.05f, 1.30f,  0.35f, 0xAEu, 0.40f },
        // Порча: расстроено и мертво. Мелодии нет — некому играть.
        {  58.27f, Mode::Phrygian,   6.0f, {  0, -1,  1, -6 }, 0, 0.0f,
           0.31f, 0.00f, 0.16f, 0.25f, 0.25f, -0.45f, 0xBFu, 0.40f },
    };
    return T;
}

/// Рецепты деревень. Порядок — world::VillageStyle.
inline const PlaceMusic* villageMusicTable() {
    static const PlaceMusic T[MUSIC_VILLAGE_COUNT] = {
        // Хлебная: светлый мажор, частая мелодия, людно.
        { 130.81f, Mode::Major,      3.5f, {  0,  7,  9,  5 }, 4, 1.0f,
           0.26f, 0.12f, 0.04f, 0.40f, 0.00f,  0.00f, 0xC1u, 0.46f },
        // Каменная: степенный минор, мелодия реже.
        { 110.00f, Mode::Minor,      4.0f, {  0,  5,  3,  7 }, 3, 1.0f,
           0.28f, 0.10f, 0.05f, 0.30f, 0.00f,  0.00f, 0xD2u, 0.45f },
        // Сторожевая: маршевый пульс, короткий шаг.
        {  98.00f, Mode::Minor,      3.0f, {  0, -5,  3,  5 }, 4, 1.0f,
           0.29f, 0.11f, 0.05f, 0.35f, 1.60f,  0.00f, 0xE3u, 0.45f },
        // Лесная: пентатоника, разреженно, шелест вокруг.
        { 123.47f, Mode::PentaMajor, 4.5f, {  0,  9,  2,  7 }, 2, 1.0f,
           0.27f, 0.09f, 0.10f, 0.45f, 0.00f,  0.00f, 0xF4u, 0.44f },
    };
    return T;
}

void genExploreMusic(Sound& s, u32 sr) {
    f32 dur = 16.f;
    u32 n = (u32)(sr * dur);
    s.samples.assign(n, 0.f);
    s.frames = n;
    s.sampleRate = sr;
    s.looping = true;
    s.defaultGain = 0.55f;

    // Пентатоника C (Hz)
    const f32 C4  = 261.63f;
    const f32 D4  = 293.66f;
    const f32 E4  = 329.63f;
    const f32 G4  = 392.00f;
    const f32 A4  = 440.00f;
    const f32 C5  = 523.25f;

    // 4 аккорда по 4 секунды
    // Am - F - C - G (по низам)
    // Используем низкие тоны как дрone и высокие как пэд

    addChordTo(s, sr, 0.0f,  4.0f, 110.00f, 164.81f, 220.00f, 0.35f); // Am
    addChordTo(s, sr, 4.0f,  4.0f,  87.31f, 130.81f, 174.61f, 0.35f); // F
    addChordTo(s, sr, 8.0f,  4.0f, 130.81f, 196.00f, 261.63f, 0.35f); // C
    addChordTo(s, sr, 12.0f, 4.0f,  98.00f, 146.83f, 196.00f, 0.35f); // G

    // Мелодия — разреженные ноты пентатоники
    Rng r(0xF00Du);
    f32 melodyNotes[6] = { C4, D4, E4, G4, A4, C5 };
    for (int i = 0; i < 8; ++i) {
        f32 t0 = (f32)i * 2.0f + (f32)(r.next() % 100) * 0.005f;
        if (t0 >= dur - 1.f) break;
        f32 f = melodyNotes[r.next() % 6];
        f32 amp = 0.12f + (f32)(r.next() % 50) * 0.002f;

        // Простой тон с огибающей
        f32 noteDur = 1.6f;
        u32 nf = (u32)(noteDur * sr);
        u32 start = (u32)(t0 * sr);
        for (u32 j = 0; j < nf; ++j) {
            u32 idx = start + j;
            if (idx >= n) break;
            f32 t = (f32)j / (f32)sr;
            f32 tt = t / noteDur;
            f32 env = std::sin(tt * 3.14159f);
            env *= env;
            f32 v = std::sin(t * f * 6.2831853f) * env * amp;
            s.samples[idx] += v;
        }
    }

    // Нормализация
    f32 maxAmp = 0.f;
    for (f32 v : s.samples) maxAmp = std::max(maxAmp, std::abs(v));
    if (maxAmp > 0.f) {
        f32 k = 0.85f / maxAmp;
        for (f32& v : s.samples) v *= k;
    }
}

// Подземелье: низкий дрон, редкие капли, никакой мелодии —
// напряжение без ритма.
void genDungeonMusic(Sound& s, u32 sr) {
    const f32 dur = 20.f;
    const u32 n = (u32)(sr * dur);
    s.samples.assign(n, 0.f);
    s.frames = n;
    s.sampleRate = sr;
    s.looping = true;
    s.defaultGain = 0.45f;

    // Два дрона в кварту, слегка расстроенные — даёт биения.
    addChordTo(s, sr, 0.0f,  10.f, 55.00f, 73.42f, 82.41f, 0.30f);
    addChordTo(s, sr, 10.0f, 10.f, 49.00f, 65.41f, 73.42f, 0.30f);

    // Редкие «капли»: короткий высокий тон с длинным хвостом.
    Rng r(0xD00Du);
    for (int i = 0; i < 10; ++i) {
        const f32 t0 = (f32)i * 2.0f + (f32)(r.next() % 140) * 0.01f;
        if (t0 >= dur - 1.5f) break;
        const f32 f = 900.f + (f32)(r.next() % 700);
        const u32 start = (u32)(t0 * sr);
        const u32 nf = (u32)(1.2f * sr);
        for (u32 j = 0; j < nf; ++j) {
            const u32 idx = start + j;
            if (idx >= n) break;
            const f32 t = (f32)j / (f32)sr;
            const f32 env = std::exp(-t * 5.f);
            s.samples[idx] += std::sin(t * f * 6.2831853f) * env * 0.10f;
        }
    }

    f32 maxAmp = 0.f;
    for (f32 v : s.samples) maxAmp = std::max(maxAmp, std::abs(v));
    if (maxAmp > 0.f) {
        const f32 k = 0.85f / maxAmp;
        for (f32& v : s.samples) v *= k;
    }
}

/// Бой с хозяином зала (ROADMAP 3.2.10): тяжелее и медленнее общего
/// боя — гул в полутон, который не разрешается, удар сердца по
/// полтора такта и нисходящий ход баса, возвращающийся на круг.
void genBossMusic(Sound& s, u32 sr) {
    const f32 dur = 12.f;
    const u32 n = (u32)(sr * dur);
    s.samples.assign(n, 0.f);
    s.frames = n;
    s.sampleRate = sr;
    s.looping = true;
    s.defaultGain = 0.6f;

    // Гул: низ и полутон над ним, медленная волна громкости.
    for (u32 i = 0; i < n; ++i) {
        const f32 t = (f32)i / (f32)sr;
        const f32 swell = 0.75f + 0.25f * std::sin(t * 6.2831853f / 6.f);
        f32 v = std::sin(t * 46.25f * 6.2831853f) * 0.26f;
        v += std::sin(t * 49.00f * 6.2831853f) * 0.18f;
        v += std::sin(t * 92.50f * 6.2831853f) * 0.08f;
        s.samples[i] += v * swell;
    }
    // Бас: четыре ноты вниз по две секунды, потом снова.
    const f32 bass[6] = { 73.42f, 69.30f, 65.41f, 61.74f, 65.41f, 69.30f };
    for (int k = 0; k < 6; ++k) {
        const f32 t0 = (f32)k * 2.f;
        const u32 start = (u32)(t0 * sr);
        const u32 nf = (u32)(1.9f * sr);
        for (u32 j = 0; j < nf; ++j) {
            const u32 idx = start + j;
            if (idx >= n) break;
            const f32 t = (f32)j / (f32)sr;
            const f32 env = std::min(1.f, t * 8.f) * std::exp(-t * 0.9f);
            s.samples[idx] += std::sin(t * bass[k] * 6.2831853f) * env * 0.22f;
        }
    }
    // Удары: двойной «тук-тук» раз в полтора такта.
    for (f32 t = 0.f; t < dur - 0.2f; t += 1.5f) {
        addKick(s, sr, t, 0.8f);
        addKick(s, sr, t + 0.22f, 0.5f);
    }
    // Металлический отзвук раз в шесть секунд — как цепь о камень.
    Rng r(0xB055u);
    for (f32 t0 = 2.75f; t0 < dur - 1.f; t0 += 6.f) {
        const f32 f = 1400.f + (f32)(r.next() % 300);
        const u32 start = (u32)(t0 * sr);
        const u32 nf = (u32)(1.4f * sr);
        for (u32 j = 0; j < nf; ++j) {
            const u32 idx = start + j;
            if (idx >= n) break;
            const f32 t = (f32)j / (f32)sr;
            const f32 env = std::exp(-t * 4.f);
            s.samples[idx] += (std::sin(t * f * 6.2831853f) + 0.5f * std::sin(t * f * 2.76f * 6.2831853f)) *
                              env * 0.05f;
        }
    }

    f32 maxAmp = 0.f;
    for (f32 v : s.samples) maxAmp = std::max(maxAmp, std::abs(v));
    if (maxAmp > 0.f) {
        const f32 k = 0.9f / maxAmp;
        for (f32& v : s.samples) v *= k;
    }
}

void genCombatMusic(Sound& s, u32 sr) {
    f32 dur = 8.f;
    u32 n = (u32)(sr * dur);
    s.samples.assign(n, 0.f);
    s.frames = n;
    s.sampleRate = sr;
    s.looping = true;
    s.defaultGain = 0.55f;

    // Низкий drone
    for (u32 i = 0; i < n; ++i) {
        f32 t = (f32)i / (f32)sr;
        f32 v = 0.f;
        v += std::sin(t * 55.00f * 6.2831853f) * 0.30f;
        v += std::sin(t * 82.41f * 6.2831853f) * 0.20f;
        // Медленная пульсация
        f32 pulse = 0.7f + 0.3f * std::sin(t * 3.14159f);
        s.samples[i] += v * pulse;
    }

    // Быстрый арпеджио
    f32 notes[8] = {
        220.00f, 261.63f, 329.63f, 392.00f,
        440.00f, 392.00f, 329.63f, 261.63f,
    };
    f32 noteDur = 0.25f;
    for (int bar = 0; bar < 32; ++bar) {
        f32 t0 = (f32)bar * noteDur;
        if (t0 >= dur) break;
        f32 f = notes[bar % 8];
        f32 amp = 0.08f;

        u32 nf = (u32)(noteDur * sr);
        u32 start = (u32)(t0 * sr);
        for (u32 j = 0; j < nf; ++j) {
            u32 idx = start + j;
            if (idx >= n) break;
            f32 t = (f32)j / (f32)sr;
            f32 tt = t / noteDur;
            f32 env = expoDecay(tt * 3.f, 3.f);
            f32 v = std::sin(t * f * 6.2831853f) * env * amp;
            s.samples[idx] += v;
        }
    }

    // Kick каждый bar (каждые 1 сек)
    for (int bar = 0; bar < 8; ++bar) {
        addKick(s, sr, (f32)bar * 1.0f, 0.7f);
    }

    // Нормализация
    f32 maxAmp = 0.f;
    for (f32 v : s.samples) maxAmp = std::max(maxAmp, std::abs(v));
    if (maxAmp > 0.f) {
        f32 k = 0.90f / maxAmp;
        for (f32& v : s.samples) v *= k;
    }
}

// ============================================================
// Звуки взаимодействий (ROADMAP 3.3.8).
// ============================================================
//
// Каждый выведен из того, что происходит в мире игры, а не подобран
// «как где-то»: чем по чему бьют, из чего вещь, в каком ритме идёт
// работа (слово автора 16 октября 2026; CLAUDE.md, «Оригинальность»).
//
// Ударенное тело звучит своими частотами — модами. Сколько их и как
// они соотносятся, решает форма тела, а не нотный ряд: у стального
// бруска наковальни, у монеты, у склянки и у доски ряды разные, и по
// ряду ухо узнаёт, по чему ударили. Тембр — из чисел формы, без
// записей.

/// Ударенное тело: частоты мод — доли основной, их громкость и
/// затухание, и доля шумового «стука» самого касания.
struct Body {
    f32 ratio[4];
    f32 gain[4];     ///< 0 — моды нет
    f32 decay[4];    ///< затухание, 1/с
    f32 knock;       ///< доля стука касания
    f32 knockLP;     ///< его яркость, 0..1
};

// Стальной брусок наковальни — свободная балка: моды 1 : 2.76 : 5.40 :
// 8.93, гаснут медленно — сталь звенит.
constexpr Body STEEL_BAR { { 1.f, 2.756f, 5.404f, 8.933f }, { 1.f, 0.55f, 0.32f, 0.16f },
                           { 5.5f, 7.f, 10.f, 15.f }, 0.45f, 0.85f };
// Лезвие — та же балка, тонкая и короткая: выше, глуше и короче.
constexpr Body BLADE     { { 1.f, 2.756f, 5.404f, 0.f }, { 1.f, 0.45f, 0.25f, 0.f },
                           { 14.f, 18.f, 26.f, 1.f }, 0.25f, 0.9f };
// Монета — круглая пластинка: 1 : 1.73 : 2.33 : 3.91, глохнет быстрее
// бруска — она мала и лежит на других.
constexpr Body COIN      { { 1.f, 1.73f, 2.33f, 3.91f }, { 1.f, 0.55f, 0.45f, 0.22f },
                           { 16.f, 20.f, 26.f, 34.f }, 0.3f, 0.9f };
// Монета в горке: те же моды, но соседние глушат её касанием — звон
// втрое короче.
constexpr Body COIN_PILED { { 1.f, 1.73f, 2.33f, 3.91f }, { 1.f, 0.55f, 0.45f, 0.22f },
                            { 48.f, 60.f, 78.f, 100.f }, 0.3f, 0.9f };
// Склянка — тонкостенный сосуд: 1 : 2.32 : 4.25 : 6.63, звон долгий,
// стука почти нет.
constexpr Body GLASS     { { 1.f, 2.32f, 4.25f, 6.63f }, { 1.f, 0.35f, 0.18f, 0.08f },
                           { 7.f, 9.f, 13.f, 18.f }, 0.08f, 0.95f };
// Дерево гасит свои моды почти сразу: слышен глухой стук, а не звон.
constexpr Body WOOD      { { 1.f, 2.57f, 4.2f, 6.1f }, { 1.f, 0.5f, 0.28f, 0.12f },
                           { 30.f, 42.f, 58.f, 75.f }, 0.85f, 0.35f };
// Кремень по кремню: твёрдо, сухо, коротко.
constexpr Body FLINT     { { 1.f, 1.93f, 3.1f, 4.6f }, { 1.f, 0.6f, 0.4f, 0.2f },
                           { 55.f, 70.f, 90.f, 120.f }, 0.9f, 0.75f };

/// Сколько отсчётов насчитали слои синтеза — цена запуска
/// (INTERACTION_SYNTH_BUDGET_S). Синтез идёт на одном потоке, при
/// запуске.
u64 gSynthWork = 0;

void beginSound(Sound& s, u32 sr, f32 dur) {
    const u32 n = (u32)((f32)sr * dur);
    s.samples.assign(n, 0.f);
    s.frames = n;
    s.sampleRate = sr;
}

/// Отсчёт начала события, или frames — если оно за концом звука.
u32 frameAt(const Sound& s, f32 t0) {
    const u32 i = (u32)(t0 * (f32)s.sampleRate);
    return i < s.frames ? i : s.frames;
}

/// Удар по телу `b` с основной частотой `base`.
///
/// Моды — вращающимися векторами, а не синусом на каждый отсчёт:
/// поворот — четыре умножения, и на старте это заметно.
void addStrike(Sound& s, f32 t0, const Body& b, f32 base, f32 amp, u32 seed) {
    const u32 start = frameAt(s, t0);
    if (start >= s.frames) return;
    const f32 sr = (f32)s.sampleRate;
    f32 slow = b.decay[0];
    for (int m = 1; m < 4; ++m)
        if (b.gain[m] > 0.f) slow = std::min(slow, b.decay[m]);
    // Тело звучит, пока самая долгая мода не стихнет до тысячной.
    const u32 n = std::min(s.frames - start, (u32)(6.9f / slow * sr));

    f32 re[4], im[4], c[4], sn[4], k[4];
    for (int m = 0; m < 4; ++m) {
        const f32 w = 6.2831853f * base * b.ratio[m] / sr;
        // Выше половины частоты потока моды нет: она вернулась бы
        // ложным тоном снизу.
        const bool audible = b.gain[m] > 0.f && w < 3.1f;
        re[m] = 0.f;
        im[m] = audible ? b.gain[m] : 0.f;
        c[m] = std::cos(w);
        sn[m] = std::sin(w);
        k[m] = std::exp(-b.decay[m] / sr);
    }
    u32 voices = 1;   // стук
    for (int m = 0; m < 4; ++m) voices += im[m] != 0.f ? 1u : 0u;
    gSynthWork += (u64)n * voices;
    const f32 knockK = std::exp(-180.f / sr);
    f32 knock = b.knock;
    Rng r(seed);
    f32 lp = 0.f;
    for (u32 i = 0; i < n; ++i) {
        f32 v = 0.f;
        for (int m = 0; m < 4; ++m) {
            v += re[m];
            const f32 nr = (re[m] * c[m] - im[m] * sn[m]) * k[m];
            im[m] = (re[m] * sn[m] + im[m] * c[m]) * k[m];
            re[m] = nr;
        }
        lp += b.knockLP * (r.noise() - lp);
        v += lp * knock;
        knock *= knockK;
        s.samples[start + i] += v * amp;
    }
}

/// Шум в полосе: верхнее сглаживание срезает верх, нижнее — низ, их
/// разность — полоса между. hi и lo — 0..1, как у genNoiseBurst.
struct Band {
    f32 hi, lo;
    f32 a = 0.f, b = 0.f;
    f32 step(f32 x) { a += hi * (x - a); b += lo * (x - b); return a - b; }
};

/// Шум с огибающей: нарастает за `attack` с, дальше гаснет с
/// `decay` 1/с. grain — дробность, как у шага: 0 — ровное шипение,
/// 1 — крупинки.
struct NoiseShape {
    f32 dur, hi, lo, attack, decay, grain;
};

void addNoise(Sound& s, f32 t0, const NoiseShape& sh, f32 amp, u32 seed) {
    const u32 start = frameAt(s, t0);
    const f32 sr = (f32)s.sampleRate;
    const u32 n = std::min(s.frames - start, (u32)(sh.dur * sr));
    Rng r(seed);
    Band band{ sh.hi, sh.lo };
    f32 hold = 0.f;
    i32 left = 0;
    gSynthWork += n;
    // Последние миллисекунды — на нет: оборванный шум щёлкает.
    const u32 tail = std::min(n, (u32)(0.008f * sr));
    for (u32 i = 0; i < n; ++i) {
        const f32 t = (f32)i / sr;
        f32 raw = r.noise();
        if (sh.grain > 0.f) {
            if (left <= 0) { left = 1 + (i32)(r.next() % 6u); hold = raw; }
            --left;
            raw = glm_mix(raw, hold, sh.grain);
        }
        f32 env = t < sh.attack ? t / sh.attack : expoDecay(t - sh.attack, sh.decay);
        if (n - i < tail) env *= (f32)(n - i) / (f32)tail;
        s.samples[start + i] += band.step(raw) * env * amp;
    }
}

/// Низкий толчок: удар мягкого о мягкое, челюсть, лёгшая страница.
void addThump(Sound& s, f32 t0, f32 freq, f32 decay, f32 amp) {
    const u32 start = frameAt(s, t0);
    const f32 sr = (f32)s.sampleRate;
    const u32 n = std::min(s.frames - start, (u32)(6.9f / decay * sr));
    gSynthWork += n;
    for (u32 i = 0; i < n; ++i) {
        const f32 t = (f32)i / sr;
        const f32 env = (1.f - expoDecay(t, 600.f)) * expoDecay(t, decay);
        s.samples[start + i] += std::sin(6.2831853f * freq * t) * env * amp;
    }
}

/// Пузырь в жидкости: звучит сам пузырь — чем мельче, тем выше, — и,
/// отрываясь, поднимает частоту.
void addBubble(Sound& s, f32 t0, f32 f0, f32 amp) {
    const u32 start = frameAt(s, t0);
    const f32 sr = (f32)s.sampleRate;
    const u32 n = std::min(s.frames - start, (u32)(0.07f * sr));
    gSynthWork += n;
    f32 ph = 0.f;
    for (u32 i = 0; i < n; ++i) {
        const f32 t = (f32)i / sr;
        ph += 6.2831853f * f0 * (1.f + 5.f * t) / sr;
        const f32 env = (1.f - expoDecay(t, 900.f)) * expoDecay(t, 55.f);
        s.samples[start + i] += std::sin(ph) * env * amp;
    }
}

/// Проход пилы: зубья цепляют волокно часто и ровно, и шум идёт
/// пачками с их частотой; на середине хода пила идёт быстрее всего —
/// там и громче.
void addSawStroke(Sound& s, f32 t0, f32 dur, f32 teethHz, f32 amp, u32 seed) {
    const u32 start = frameAt(s, t0);
    const f32 sr = (f32)s.sampleRate;
    const u32 n = std::min(s.frames - start, (u32)(dur * sr));
    gSynthWork += n;
    Rng r(seed);
    Band band{ 0.55f, 0.06f };
    for (u32 i = 0; i < n; ++i) {
        const f32 t = (f32)i / sr;
        const f32 tt = t / dur;
        f32 teeth = std::fabs(std::sin(3.14159265f * teethHz * t));
        teeth *= teeth;
        teeth *= teeth;
        const f32 env = std::sin(3.14159265f * tt);
        s.samples[start + i] += band.step(r.noise()) * (0.35f + 0.65f * teeth) * env * amp;
    }
}

/// Проход бруска по лезвию: тонкий шорох, а лезвие под ним поёт
/// своими частотами — шум будит его моды.
void addHoneStroke(Sound& s, f32 t0, f32 dur, f32 amp, u32 seed) {
    const u32 start = frameAt(s, t0);
    const f32 sr = (f32)s.sampleRate;
    const u32 n = std::min(s.frames - start, (u32)(dur * sr));
    gSynthWork += (u64)n * 3u;   // шум и две моды лезвия
    Rng r(seed);
    Band band{ 0.95f, 0.40f };
    // Две моды лезвия: резонатор второго порядка на каждую.
    const f32 freq[2] = { 3100.f, 5200.f };
    const f32 R = 0.9985f;
    f32 cw[2], y1[2] = { 0.f, 0.f }, y2[2] = { 0.f, 0.f };
    for (int m = 0; m < 2; ++m) cw[m] = 2.f * R * std::cos(6.2831853f * freq[m] / sr);
    for (u32 i = 0; i < n; ++i) {
        const f32 tt = (f32)i / (f32)n;
        const f32 env = std::sin(3.14159265f * tt);
        const f32 x = band.step(r.noise());
        f32 ring = 0.f;
        for (int m = 0; m < 2; ++m) {
            const f32 y = cw[m] * y1[m] - R * R * y2[m] + (1.f - R) * x;
            y2[m] = y1[m];
            y1[m] = y;
            ring += y;
        }
        s.samples[start + i] += (x * 0.45f + ring * 3.f) * env * amp;
    }
}

/// Глоток: горло толкает жидкость — тон, скользящий вниз, с
/// призвуком октавой выше. Не ниже четырёхсот герц в начале: динамик
/// телефона ниже трёхсот почти не звучит, и глоток пропал бы.
void addGulp(Sound& s, f32 t0, f32 amp) {
    const u32 start = frameAt(s, t0);
    const f32 sr = (f32)s.sampleRate;
    const f32 dur = 0.14f;
    const u32 n = std::min(s.frames - start, (u32)(dur * sr));
    gSynthWork += n;
    f32 ph = 0.f;
    for (u32 i = 0; i < n; ++i) {
        const f32 t = (f32)i / sr;
        ph += 6.2831853f * (420.f - 160.f * t / dur) / sr;
        const f32 env = std::min(1.f, t / 0.02f) * expoDecay(t, 16.f) *
                        std::min(1.f, (dur - t) / 0.01f);
        s.samples[start + i] += (std::sin(ph) + 0.35f * std::sin(2.f * ph)) * env * amp;
    }
}

/// Шелест страницы: широкая полоса, светлеющая к середине оборота и
/// гаснущая к концу, и сухой треск бумаги поверх.
void addPageSwish(Sound& s, f32 t0, f32 dur, f32 amp, u32 seed) {
    const u32 start = frameAt(s, t0);
    const f32 sr = (f32)s.sampleRate;
    const u32 n = std::min(s.frames - start, (u32)(dur * sr));
    gSynthWork += n;
    Rng r(seed);
    Band band{ 0.3f, 0.12f };
    f32 crack = 0.f;
    for (u32 i = 0; i < n; ++i) {
        const f32 tt = (f32)i / (f32)n;
        const f32 bell = std::sin(3.14159265f * tt);
        band.hi = 0.25f + 0.5f * bell;
        // Треск: редкие острые щелчки, гаснущие за доли миллисекунды.
        if (r.next() % 1000u < 4u) crack = r.noise() * 0.9f;
        crack *= 0.82f;
        s.samples[start + i] += (band.step(r.noise()) + crack * 0.4f) *
                                bell * std::sqrt(bell) * amp;
    }
}

/// Конец звука: последние миллисекунды на нет — у звенящего тела хвост
/// мог не успеть стихнуть, — и пик к `peak`. Громкость звуков друг
/// относительно друга задаётся пиком, а не суммой слоёв.
void finishSound(Sound& s, f32 peak) {
    const u32 tail = std::min(s.frames, (u32)(0.02f * (f32)s.sampleRate));
    for (u32 i = 0; i < tail; ++i)
        s.samples[s.frames - 1 - i] *= (f32)i / (f32)tail;
    f32 maxAmp = 0.f;
    for (f32 v : s.samples) maxAmp = std::max(maxAmp, std::fabs(v));
    if (maxAmp > 0.f)
        for (f32& v : s.samples) v *= peak / maxAmp;
}

/// Случайное в [a, b) — для разброса ударов.
f32 jitter(Rng& r, f32 a, f32 b) {
    return a + (b - a) * ((f32)(r.next() % 1000u) / 1000.f);
}

// Работа руками в поле: кремень бьют о кремень — три сухих удара в
// рваном ритме, — и обвязывают готовое.
void genCraftHand(Sound& s, u32 sr) {
    beginSound(s, sr, 0.75f);
    addStrike(s, 0.00f, FLINT, 1250.f, 1.00f, 0x3801u);
    addStrike(s, 0.17f, FLINT, 1380.f, 0.75f, 0x3802u);
    addStrike(s, 0.35f, FLINT, 1190.f, 0.90f, 0x3803u);
    addNoise(s, 0.46f, { 0.26f, 0.42f, 0.05f, 0.04f, 9.f, 0.6f }, 0.35f, 0x3804u);
    finishSound(s, 0.75f);
}

// Тесать дерево руками: три среза ножом вдоль волокна — сухой шорох с
// нажимом в начале, — и каждый отбрасывает щепу: короткий высокий стук.
void genCraftHew(Sound& s, u32 sr) {
    beginSound(s, sr, 0.52f);
    const f32 at[3] = { 0.00f, 0.16f, 0.33f };
    const f32 amp[3] = { 1.00f, 0.80f, 0.90f };
    for (int k = 0; k < 3; ++k) {
        addNoise(s, at[k], { 0.10f, 0.48f, 0.10f, 0.012f, 16.f, 0.45f }, amp[k], 0x3805u + (u32)k);
        addStrike(s, at[k] + 0.09f, WOOD, 640.f + 70.f * (f32)k, 0.35f * amp[k], 0x3808u + (u32)k);
    }
    finishSound(s, 0.70f);
}

// Жарить на огне: ровное шипение мяса над углями и треск — капли жира
// лопаются в огне, редко и вразнобой.
void genCraftRoast(Sound& s, u32 sr) {
    beginSound(s, sr, 0.56f);
    addNoise(s, 0.00f, { 0.56f, 0.92f, 0.50f, 0.05f, 2.2f, 0.20f }, 0.55f, 0x3891u);
    Rng r(0x3892u);
    for (int k = 0; k < 7; ++k)
        addNoise(s, 0.03f + 0.07f * (f32)k + jitter(r, 0.f, 0.03f),
                 { 0.012f, 0.85f, 0.30f, 0.0008f, 260.f, 0.9f }, jitter(r, 0.6f, 1.f), 0x3893u + (u32)k);
    finishSound(s, 0.60f);
}

// Вязать руками: два витка волокна — шорох в горсти, ниже и грубее
// бумаги, — и затянутый узел: мягкий рывок.
void genCraftBind(Sound& s, u32 sr) {
    beginSound(s, sr, 0.46f);
    addNoise(s, 0.00f, { 0.16f, 0.34f, 0.07f, 0.03f, 7.f, 0.80f }, 0.85f, 0x38A1u);
    addNoise(s, 0.18f, { 0.15f, 0.30f, 0.07f, 0.03f, 7.f, 0.80f }, 0.75f, 0x38A2u);
    addThump(s, 0.36f, 190.f, 32.f, 0.45f);
    addNoise(s, 0.36f, { 0.05f, 0.45f, 0.10f, 0.004f, 40.f, 0.6f }, 0.6f, 0x38A3u);
    finishSound(s, 0.55f);
}

// Верстак: два хода пилы — от себя с нажимом, на себя легче, — горсть
// опилок и два удара киянкой, сажающие деталь.
void genCraftWorkbench(Sound& s, u32 sr) {
    beginSound(s, sr, 1.05f);
    addSawStroke(s, 0.00f, 0.24f, 118.f, 1.00f, 0x3811u);
    addSawStroke(s, 0.27f, 0.22f, 104.f, 0.70f, 0x3812u);
    addNoise(s, 0.47f, { 0.12f, 0.70f, 0.20f, 0.005f, 25.f, 0.85f }, 0.25f, 0x3813u);
    addStrike(s, 0.60f, WOOD, 205.f, 1.00f, 0x3814u);
    addStrike(s, 0.80f, WOOD, 218.f, 0.65f, 0x3815u);
    finishSound(s, 0.80f);
}

// Наковальня с горном: мех раздувает горн, потом молот — два тяжёлых
// удара по заготовке на стали и лёгкий по рогу: рог тоньше — звенит
// выше и тише.
void genCraftAnvil(Sound& s, u32 sr) {
    beginSound(s, sr, 1.50f);
    addNoise(s, 0.00f, { 0.26f, 0.10f, 0.008f, 0.16f, 4.f, 0.f }, 0.50f, 0x3821u);
    addStrike(s, 0.28f, STEEL_BAR, 1040.f, 1.00f, 0x3822u);
    addStrike(s, 0.55f, STEEL_BAR, 1030.f, 0.90f, 0x3823u);
    addStrike(s, 0.76f, STEEL_BAR, 1360.f, 0.50f, 0x3824u);
    finishSound(s, 0.85f);
}

// Алхимический стол: варево тихо кипит — пузыри разной величины, — и
// склянки дважды касаются друг друга.
void genCraftAlchemy(Sound& s, u32 sr) {
    beginSound(s, sr, 1.30f);
    addNoise(s, 0.00f, { 0.85f, 0.09f, 0.01f, 0.10f, 1.5f, 0.f }, 0.18f, 0x3831u);
    Rng r(0x3832u);
    for (int k = 0; k < 11; ++k)
        addBubble(s, 0.03f + 0.07f * (f32)k + jitter(r, 0.f, 0.04f),
                  jitter(r, 480.f, 1100.f), jitter(r, 0.35f, 0.6f));
    addStrike(s, 0.22f, GLASS, 1880.f, 0.45f, 0x3833u);
    addStrike(s, 0.58f, GLASS, 2420.f, 0.30f, 0x3834u);
    finishSound(s, 0.70f);
}

// Починка: три прохода бруска по лезвию и лёгкий стук — проверить,
// звенит ли оно ровно.
void genRepair(Sound& s, u32 sr) {
    beginSound(s, sr, 1.00f);
    addHoneStroke(s, 0.00f, 0.16f, 1.00f, 0x3841u);
    addHoneStroke(s, 0.21f, 0.16f, 0.90f, 0x3842u);
    addHoneStroke(s, 0.42f, 0.18f, 0.95f, 0x3843u);
    addStrike(s, 0.70f, BLADE, 1750.f, 0.70f, 0x3844u);
    finishSound(s, 0.70f);
}

// Починка кожи: шило трижды прокалывает кожу — глухой щелчок, — и за
// каждым проколом протягивают нить: тонкий шорох.
void genRepairStitch(Sound& s, u32 sr) {
    beginSound(s, sr, 0.56f);
    for (int k = 0; k < 3; ++k) {
        const f32 t = 0.17f * (f32)k;
        addThump(s, t, 300.f, 70.f, 0.45f);
        addNoise(s, t, { 0.008f, 0.80f, 0.35f, 0.0005f, 300.f, 0.f }, 0.7f, 0x38B1u + (u32)k);
        addNoise(s, t + 0.04f, { 0.10f, 0.62f, 0.28f, 0.05f, 6.f, 0.f }, 0.45f, 0x38B4u + (u32)k);
    }
    finishSound(s, 0.60f);
}

// Починка дерева: два хода рубанка — долгий шелест стружки с нажимом
// посередине, — и стук костяшкой: села ли деталь.
void genRepairPlane(Sound& s, u32 sr) {
    beginSound(s, sr, 0.62f);
    addSawStroke(s, 0.00f, 0.20f, 46.f, 0.85f, 0x38C1u);
    addSawStroke(s, 0.23f, 0.20f, 52.f, 0.75f, 0x38C2u);
    addStrike(s, 0.48f, WOOD, 240.f, 0.80f, 0x38C3u);
    finishSound(s, 0.65f);
}

// Еда: хрусткий укус и три жевка — глуше и тише с каждым.
void genEat(Sound& s, u32 sr) {
    beginSound(s, sr, 0.66f);
    addNoise(s, 0.00f, { 0.09f, 0.55f, 0.06f, 0.003f, 32.f, 0.8f }, 1.00f, 0x3851u);
    addThump(s, 0.00f, 130.f, 40.f, 0.30f);
    const f32 at[3] = { 0.21f, 0.37f, 0.52f };
    const f32 amp[3] = { 0.55f, 0.45f, 0.38f };
    for (int k = 0; k < 3; ++k) {
        addNoise(s, at[k], { 0.08f, 0.26f, 0.03f, 0.008f, 30.f, 0.7f }, amp[k],
                 0x3852u + (u32)k);
        addThump(s, at[k], 110.f, 45.f, 0.30f * amp[k]);
    }
    finishSound(s, 0.60f);
}

// Зелье: два глотка, и после каждого в склянку входит воздух —
// пузырём.
void genDrink(Sound& s, u32 sr) {
    beginSound(s, sr, 0.70f);
    const f32 at[2] = { 0.04f, 0.34f };
    for (int k = 0; k < 2; ++k) {
        addGulp(s, at[k], 1.f);
        addNoise(s, at[k], { 0.10f, 0.20f, 0.03f, 0.01f, 25.f, 0.3f }, 0.25f,
                 0x3861u + (u32)k);
        addBubble(s, at[k] + 0.15f, 620.f, 0.30f);
        addBubble(s, at[k] + 0.19f, 820.f, 0.22f);
    }
    finishSound(s, 0.60f);
}

// Сорвать растение: шорох листьев в горсти и надлом стебля.
void genGather(Sound& s, u32 sr) {
    beginSound(s, sr, 0.34f);
    addNoise(s, 0.00f, { 0.22f, 0.62f, 0.12f, 0.03f, 16.f, 0.75f }, 0.70f, 0x3871u);
    addNoise(s, 0.09f, { 0.012f, 0.97f, 0.55f, 0.0005f, 400.f, 0.f }, 1.00f, 0x3872u);
    addStrike(s, 0.09f, WOOD, 820.f, 0.35f, 0x3873u);
    finishSound(s, 0.55f);
}

// Страница: оборот листа и мягкий хлопок, с каким он ложится.
void genPage(Sound& s, u32 sr) {
    beginSound(s, sr, 0.32f);
    addPageSwish(s, 0.00f, 0.26f, 1.f, 0x3881u);
    addThump(s, 0.24f, 140.f, 45.f, 0.25f);
    finishSound(s, 0.35f);
}

// Сделка: монеты отсчитывают одну за другой, и каждая, ложась на
// горку, задевает соседние.
void genTrade(Sound& s, u32 sr) {
    beginSound(s, sr, 0.90f);
    Rng r(0x3891u);
    const f32 at[5] = { 0.00f, 0.10f, 0.19f, 0.31f, 0.45f };
    const f32 amp[5] = { 0.90f, 0.70f, 0.80f, 0.60f, 0.85f };
    for (int k = 0; k < 5; ++k) {
        addStrike(s, at[k], COIN, jitter(r, 2700.f, 3300.f), amp[k], r.next());
        addStrike(s, at[k] + 0.012f, COIN_PILED, jitter(r, 2400.f, 3600.f), amp[k] * 0.25f, r.next());
        addStrike(s, at[k] + 0.027f, COIN_PILED, jitter(r, 2400.f, 3600.f), amp[k] * 0.20f, r.next());
    }
    finishSound(s, 0.60f);
}

// Тайник: падает крышка, и высыпается добыча — монеты, деревяшки,
// камни, всё чаще и тише.
void genSpill(Sound& s, u32 sr) {
    beginSound(s, sr, 0.90f);
    addStrike(s, 0.00f, WOOD, 92.f, 1.00f, 0x38A1u);
    Rng r(0x38A2u);
    for (int k = 0; k < 10; ++k) {
        const f32 t = 0.07f + 0.45f * (1.f - std::exp(-0.3f * (f32)k));
        const f32 amp = 0.7f * (1.f - 0.06f * (f32)k);
        switch (k % 3) {
            case 0:  addStrike(s, t, COIN, jitter(r, 2000.f, 2600.f), amp, r.next()); break;
            case 1:  addStrike(s, t, WOOD, jitter(r, 280.f, 460.f), amp, r.next()); break;
            default: addStrike(s, t, FLINT, jitter(r, 900.f, 1200.f), amp, r.next()); break;
        }
    }
    finishSound(s, 0.70f);
}

// ============================================================
// Звуки Резонанса (ROADMAP 3.4.1, разделы 10, 21).
// ============================================================
//
// Резонанс — отклик мира на удар, и у всех его звуков общий хвост:
// мир звенит в ответ (ECHO — тело с долгими модами, ряд 1 : 1,5 : 2,24 :
// 3 — квинта и нона, по ним ухо узнаёт Резонанс среди ударов). Поверх —
// то, что делает сама форма: свист дуги, треск земли, взлёт выпада,
// частые тычки, нарастающий всплеск. Основная энергия — выше 300 Гц:
// динамик телефона ниже почти не играет (TODO.md, проверка на
// устройстве).

constexpr Body ECHO { { 1.f, 1.5f, 2.24f, 3.f }, { 1.f, 0.6f, 0.4f, 0.25f },
                      { 3.5f, 4.5f, 6.f, 8.f }, 0.08f, 0.9f };

/// Тон, скользящий от f0 к f1 за `dur` с, — поверх звука, а не вместо
/// него (genSweepTone пишет звук целиком).
void addSweep(Sound& s, f32 t0, f32 dur, f32 f0, f32 f1, f32 amp, f32 decay) {
    const u32 start = frameAt(s, t0);
    const f32 sr = (f32)s.sampleRate;
    const u32 n = std::min(s.frames - start, (u32)(dur * sr));
    gSynthWork += n;
    f32 phase = 0.f;
    for (u32 i = 0; i < n; ++i) {
        const f32 t = (f32)i / sr;
        const f32 k = t / dur;
        const f32 f = f0 + (f1 - f0) * k;
        phase += 6.2831853f * f / sr;
        const f32 env = std::min(1.f, t * 200.f) * expoDecay(t, decay) * (1.f - k * k);
        s.samples[start + i] += std::sin(phase) * env * amp;
    }
}

// Всплеск вокруг: воздух нарастает и лопается звоном стекла, мир
// отвечает.
void genFinisherBurst(Sound& s, u32 sr) {
    beginSound(s, sr, 1.10f);
    addNoise(s, 0.00f, { 0.40f, 0.85f, 0.10f, 0.12f, 6.f, 0.f }, 0.70f, 0x3901u);
    addStrike(s, 0.12f, GLASS, 1320.f, 0.80f, 0x3902u);
    addStrike(s, 0.12f, ECHO, 520.f, 0.90f, 0x3903u);
    finishSound(s, 0.80f);
}

// Разрез меча: свист дуги, звон лезвия и отклик.
void genFinisherSweep(Sound& s, u32 sr) {
    beginSound(s, sr, 0.95f);
    addNoise(s, 0.00f, { 0.22f, 0.70f, 0.25f, 0.06f, 14.f, 0.f }, 0.80f, 0x3911u);
    addStrike(s, 0.10f, BLADE, 1650.f, 0.85f, 0x3912u);
    addStrike(s, 0.10f, ECHO, 660.f, 0.80f, 0x3913u);
    finishSound(s, 0.80f);
}

// Топор в землю: треск камня, ком земли, тяжёлый отклик пониже.
void genFinisherSmash(Sound& s, u32 sr) {
    beginSound(s, sr, 1.00f);
    addStrike(s, 0.00f, FLINT, 880.f, 1.00f, 0x3921u);
    addNoise(s, 0.00f, { 0.30f, 0.45f, 0.06f, 0.004f, 9.f, 0.85f }, 0.75f, 0x3922u);
    addThump(s, 0.00f, 150.f, 18.f, 0.25f);
    addStrike(s, 0.03f, ECHO, 440.f, 0.85f, 0x3923u);
    finishSound(s, 0.85f);
}

// Выпад копья: тон взлетает вдоль удара, и в конце — резкий удар.
void genFinisherLance(Sound& s, u32 sr) {
    beginSound(s, sr, 0.80f);
    addSweep(s, 0.00f, 0.16f, 520.f, 1560.f, 0.55f, 4.f);
    addNoise(s, 0.00f, { 0.14f, 0.80f, 0.35f, 0.08f, 20.f, 0.f }, 0.45f, 0x3931u);
    addStrike(s, 0.14f, BLADE, 2100.f, 0.90f, 0x3932u);
    addStrike(s, 0.14f, ECHO, 780.f, 0.70f, 0x3933u);
    finishSound(s, 0.80f);
}

// Тычки кинжала и кулака: три быстрых удара, каждый выше прежнего.
void genFinisherFlurry(Sound& s, u32 sr) {
    beginSound(s, sr, 0.70f);
    const f32 at[3] = { 0.00f, 0.06f, 0.12f };
    const f32 f[3]  = { 1500.f, 1800.f, 2200.f };
    for (int k = 0; k < 3; ++k) {
        addStrike(s, at[k], BLADE, f[k], 0.75f, 0x3941u + (u32)k);
        addNoise(s, at[k], { 0.03f, 0.80f, 0.30f, 0.002f, 60.f, 0.5f }, 0.40f, 0x3944u + (u32)k);
    }
    addStrike(s, 0.12f, ECHO, 880.f, 0.65f, 0x3947u);
    finishSound(s, 0.75f);
}

// Первое проявление: тон поднимается, и мир впервые отзывается
// аккордом — не звук отбитого удара, а свой.
void genResonanceAwaken(Sound& s, u32 sr) {
    beginSound(s, sr, 1.20f);
    addSweep(s, 0.00f, 0.38f, 400.f, 1200.f, 0.50f, 2.f);
    addStrike(s, 0.30f, GLASS, 1046.f, 0.60f, 0x3951u);
    addStrike(s, 0.30f, GLASS, 1568.f, 0.45f, 0x3952u);
    addStrike(s, 0.30f, ECHO, 523.f, 0.85f, 0x3953u);
    finishSound(s, 0.75f);
}

// Ступень шкалы: тихий короткий звон — слышно, что копится, но не
// заслоняет бой.
void genResonanceStep(Sound& s, u32 sr) {
    beginSound(s, sr, 0.28f);
    addStrike(s, 0.00f, GLASS, 1400.f, 0.80f, 0x3961u);
    finishSound(s, 0.35f);
}

// Шкала полна: два звона вверх и отклик — финишер готов.
void genResonanceReady(Sound& s, u32 sr) {
    beginSound(s, sr, 0.75f);
    addStrike(s, 0.00f, GLASS, 1175.f, 0.70f, 0x3971u);
    addStrike(s, 0.12f, GLASS, 1760.f, 0.70f, 0x3972u);
    addStrike(s, 0.12f, ECHO, 587.f, 0.50f, 0x3973u);
    finishSound(s, 0.55f);
}

// Первый настоящий финишер (3.4.1, фаза 5): мир отвечает своим
// аккордом — выше первого проявления, с октавой сверху: «сталь
// ответила». Три удара, а не пять: бюджет запуска.
void genResonanceFirst(Sound& s, u32 sr) {
    beginSound(s, sr, 1.05f);
    addStrike(s, 0.00f, ECHO, 523.f, 0.90f, 0x3981u);
    addStrike(s, 0.00f, GLASS, 1318.f, 0.60f, 0x3982u);
    addStrike(s, 0.06f, GLASS, 2093.f, 0.50f, 0x3983u);
    finishSound(s, 0.80f);
}

} // namespace

bool synthInteraction(SoundId id, u32 sampleRate, Sound& out, u64* work) {
    gSynthWork = 0;
    bool made = true;
    switch (id) {
        case SOUND_CRAFT_HAND:      genCraftHand(out, sampleRate);      break;
        case SOUND_CRAFT_HEW:       genCraftHew(out, sampleRate);       break;
        case SOUND_CRAFT_ROAST:     genCraftRoast(out, sampleRate);     break;
        case SOUND_CRAFT_BIND:      genCraftBind(out, sampleRate);      break;
        case SOUND_CRAFT_WORKBENCH: genCraftWorkbench(out, sampleRate); break;
        case SOUND_CRAFT_ANVIL:     genCraftAnvil(out, sampleRate);     break;
        case SOUND_CRAFT_ALCHEMY:   genCraftAlchemy(out, sampleRate);   break;
        case SOUND_REPAIR:          genRepair(out, sampleRate);         break;
        case SOUND_REPAIR_STITCH:   genRepairStitch(out, sampleRate);   break;
        case SOUND_REPAIR_PLANE:    genRepairPlane(out, sampleRate);    break;
        case SOUND_EAT:             genEat(out, sampleRate);            break;
        case SOUND_DRINK:           genDrink(out, sampleRate);          break;
        case SOUND_GATHER:          genGather(out, sampleRate);         break;
        case SOUND_PAGE:            genPage(out, sampleRate);           break;
        case SOUND_TRADE:           genTrade(out, sampleRate);          break;
        case SOUND_SPILL:           genSpill(out, sampleRate);          break;
        default:                    made = false;                       break;
    }
    if (work) *work = gSynthWork;
    return made;
}

bool synthResonance(SoundId id, u32 sampleRate, Sound& out, u64* work) {
    gSynthWork = 0;
    bool made = true;
    switch (id) {
        case SOUND_FINISHER_BURST:   genFinisherBurst(out, sampleRate);   break;
        case SOUND_FINISHER_SWEEP:   genFinisherSweep(out, sampleRate);   break;
        case SOUND_FINISHER_SMASH:   genFinisherSmash(out, sampleRate);   break;
        case SOUND_FINISHER_LANCE:   genFinisherLance(out, sampleRate);   break;
        case SOUND_FINISHER_FLURRY:  genFinisherFlurry(out, sampleRate);  break;
        case SOUND_RESONANCE_AWAKEN: genResonanceAwaken(out, sampleRate); break;
        case SOUND_RESONANCE_STEP:   genResonanceStep(out, sampleRate);   break;
        case SOUND_RESONANCE_READY:  genResonanceReady(out, sampleRate);  break;
        case SOUND_RESONANCE_FIRST:  genResonanceFirst(out, sampleRate);  break;
        default:                     made = false;                        break;
    }
    if (work) *work = gSynthWork;
    return made;
}

// ============================================================
// SoundRegistry
// ============================================================
SoundRegistry::SoundRegistry() = default;

SoundRegistry& SoundRegistry::instance() {
    static SoundRegistry inst;
    return inst;
}

void SoundRegistry::init(u32 sampleRate) {
    if (initialized_) return;

    sampleRate_ = sampleRate;
    LOGI("SoundRegistry: генерация %u звуков при %u Hz",
         (unsigned)SOUND_COUNT - 1, sampleRate);

    // ---- Шаги ----
    //
    // У каждой поверхности своё соотношение удара и шороха, и
    // слышно именно его. Земля — глухой толчок и короткий шорох;
    // трава — почти один шорох, дробный; камень — резкий удар со
    // звоном; доска — гулкий удар с призвуком; песок — сыпучий
    // шорох без удара; вода — плеск с длинным мокрым хвостом.
    //
    // Числа мерились, а не подбирались на слух: доля высоких частот
    // и отношение головы к хвосту считаются проверкой, и она же не
    // даёт двум поверхностям сойтись в одно.
    //                            длит  Гц   спад  удар  ярк  спад  шор  задр зерн звон
    const StepVoice DIRT_V  { 0.20f,  95.f, 42.f, 0.50f, 0.30f, 14.f, 0.50f, 0.012f, 0.35f, 0.f  };
    const StepVoice GRASS_V { 0.24f, 110.f, 60.f, 0.14f, 0.52f, 15.f, 0.62f, 0.004f, 0.70f, 0.f  };
    // Камень — самый ЗВОНКИЙ, а не самый низкий. Пока удар глушил
    // собой шорох, камень по спектру выходил глуше травы: подошва по
    // камню щёлкает, а щелчок — это верх, а не бас.
    const StepVoice STONE_V { 0.17f, 165.f, 70.f, 0.34f, 0.88f, 26.f, 0.72f, 0.001f, 0.08f, 0.40f };
    const StepVoice WOOD_V  { 0.22f, 128.f, 34.f, 0.68f, 0.40f, 22.f, 0.34f, 0.006f, 0.15f, 0.55f };
    const StepVoice SAND_V  { 0.26f,  80.f, 55.f, 0.10f, 0.34f, 12.f, 0.66f, 0.003f, 0.85f, 0.f  };
    const StepVoice WATER_V { 0.30f,  70.f, 30.f, 0.42f, 0.62f,  9.f, 0.72f, 0.010f, 0.45f, 0.f  };

    genFootstepSet(sounds_[SOUND_FOOTSTEP_DIRT],  sampleRate, DIRT_V,  0x1001, 0.60f);
    genFootstepSet(sounds_[SOUND_FOOTSTEP_GRASS], sampleRate, GRASS_V, 0x1002, 0.52f);
    genFootstepSet(sounds_[SOUND_FOOTSTEP_STONE], sampleRate, STONE_V, 0x1003, 0.70f);
    genFootstepSet(sounds_[SOUND_FOOTSTEP_WOOD],  sampleRate, WOOD_V,  0x1004, 0.62f);
    genFootstepSet(sounds_[SOUND_FOOTSTEP_SAND],  sampleRate, SAND_V,  0x1005, 0.46f);
    genFootstepSet(sounds_[SOUND_FOOTSTEP_WATER], sampleRate, WATER_V, 0x1006, 0.58f);

    // ---- Дождь ----
    genRain(sounds_[SOUND_RAIN], sampleRate);

    // ---- Jump / Land ----
    genSweepTone(sounds_[SOUND_JUMP], sampleRate, 0.12f, 240.f, 400.f, 0.35f, 25.f);
    sounds_[SOUND_JUMP].defaultGain = 0.7f;

    genNoiseBurst(sounds_[SOUND_LAND], sampleRate, 0.14f, 0.55f, 30.f, 0.4f);
    sounds_[SOUND_LAND].defaultGain = 0.85f;

    // ---- Melee ----
    genWhoosh(sounds_[SOUND_SWING_LIGHT], sampleRate, 0.12f, 0.45f, 0.10f);
    genWhoosh(sounds_[SOUND_SWING_HEAVY], sampleRate, 0.22f, 0.60f, 0.05f);

    // Hit flesh — низкий "плевок"
    genNoiseBurst(sounds_[SOUND_HIT_FLESH], sampleRate, 0.08f, 0.7f, 45.f, 0.25f);

    // Hit stone — высокий клик
    genClick(sounds_[SOUND_HIT_STONE], sampleRate, 0.06f, 0.65f, 0.55f);

    // Hit metal — резонансный
    genMetallicHit(sounds_[SOUND_HIT_METAL], sampleRate, 0.20f, 900.f, 0.55f);

    // Hit wood — глухой
    genNoiseBurst(sounds_[SOUND_HIT_WOOD], sampleRate, 0.10f, 0.55f, 60.f, 0.30f);

    // ---- Защита ----
    //
    // Все три — один и тот же металлический резонанс, разведённый
    // по высоте и длине. Так они слышатся как ОДНО семейство (удар
    // пришёлся в защиту), но различаются с первого раза: чем выше и
    // дольше звенит, тем лучше вышло.
    genMetallicHit(sounds_[SOUND_GUARD_HIT],   sampleRate, 0.16f,  520.f, 0.50f);
    genMetallicHit(sounds_[SOUND_GUARD_BREAK], sampleRate, 0.38f,  240.f, 0.62f);
    genMetallicHit(sounds_[SOUND_PARRY],       sampleRate, 0.45f, 1650.f, 0.72f);

    // ---- Ranged ----
    genWhoosh(sounds_[SOUND_ARROW_SHOOT], sampleRate, 0.20f, 0.35f, 0.15f);
    genClick(sounds_[SOUND_ARROW_HIT], sampleRate, 0.08f, 0.55f, 0.45f);
    genSweepTone(sounds_[SOUND_SPELL_CAST], sampleRate, 0.28f, 200.f, 800.f, 0.35f, 12.f);
    genNoiseBurst(sounds_[SOUND_SPELL_HIT], sampleRate, 0.20f, 0.55f, 18.f, 0.35f);

    // ---- Pickup ----
    genTwoToneBlip(sounds_[SOUND_PICKUP_ITEM], sampleRate, 0.12f, 660.f, 880.f, 0.35f);
    genTwoToneBlip(sounds_[SOUND_PICKUP_COIN], sampleRate, 0.10f, 1100.f, 1500.f, 0.35f);
    genTwoToneBlip(sounds_[SOUND_DROP_ITEM], sampleRate, 0.10f, 500.f, 350.f, 0.30f);

    // ---- UI ----
    genTwoToneBlip(sounds_[SOUND_UI_CLICK], sampleRate, 0.05f, 1400.f, 1400.f, 0.30f);
    genTwoToneBlip(sounds_[SOUND_UI_BACK], sampleRate, 0.07f, 800.f, 600.f, 0.30f);
    genTwoToneBlip(sounds_[SOUND_UI_ERROR], sampleRate, 0.15f, 220.f, 180.f, 0.40f);

    // ---- Player ----
    genNoiseBurst(sounds_[SOUND_PLAYER_HURT], sampleRate, 0.18f, 0.55f, 12.f, 0.25f);
    genSweepTone(sounds_[SOUND_PLAYER_DEATH], sampleRate, 0.9f, 400.f, 80.f, 0.45f, 3.5f);
    genHeartbeat(sounds_[SOUND_HEARTBEAT], sampleRate);

    // Level up — восходящая арпеджио
    {
        Sound& s = sounds_[SOUND_LEVEL_UP];
        f32 dur = 0.9f;
        u32 n = (u32)(sampleRate * dur);
        s.samples.assign(n, 0.f);
        s.frames = n;
        s.sampleRate = sampleRate;

        f32 notes[4] = { 523.25f, 659.25f, 783.99f, 1046.50f };
        for (int k = 0; k < 4; ++k) {
            f32 t0 = (f32)k * 0.18f;
            f32 noteDur = 0.5f;
            u32 start = (u32)(t0 * sampleRate);
            u32 nf = (u32)(noteDur * sampleRate);
            for (u32 j = 0; j < nf; ++j) {
                u32 idx = start + j;
                if (idx >= n) break;
                f32 t = (f32)j / (f32)sampleRate;
                f32 env = expoDecay(t, 6.f);
                f32 v = std::sin(t * notes[k] * 6.2831853f) * 0.28f;
                v += std::sin(t * notes[k] * 2.f * 6.2831853f) * 0.10f;
                s.samples[idx] += v * env;
            }
        }
    }

    // ---- Mob ----
    genNoiseBurst(sounds_[SOUND_MOB_HURT], sampleRate, 0.15f, 0.55f, 18.f, 0.30f);
    genSweepTone(sounds_[SOUND_MOB_DEATH], sampleRate, 0.55f, 350.f, 90.f, 0.40f, 5.f);
    genNoiseBurst(sounds_[SOUND_MOB_ATTACK], sampleRate, 0.10f, 0.45f, 35.f, 0.40f);

    // ---- World ----
    genClick(sounds_[SOUND_BLOCK_BREAK], sampleRate, 0.14f, 0.55f, 0.55f);
    genClick(sounds_[SOUND_BLOCK_PLACE], sampleRate, 0.08f, 0.45f, 0.50f);
    genSweepTone(sounds_[SOUND_ENCHANT], sampleRate, 0.60f, 300.f, 1200.f, 0.32f, 6.f);

    // ---- Взаимодействия (ROADMAP 3.3.8) ----
    for (u32 id = INTERACTION_SOUND_FIRST; id <= INTERACTION_SOUND_LAST; ++id)
        synthInteraction((SoundId)id, sampleRate, sounds_[id]);

    // ---- Резонанс (ROADMAP 3.4.1) ----
    for (u32 id = RESONANCE_SOUND_FIRST; id <= RESONANCE_SOUND_LAST; ++id)
        synthResonance((SoundId)id, sampleRate, sounds_[id]);

    // --- Музыка (ТЗ 7) ---
    // Музыка синтезируется на своей частоте, вчетверо ниже потока:
    // у синусного пэда выше шести килогерц нет ничего, а
    // шестнадцать дорожек на полной частоте — это полсотни
    // мегабайт. Разницу доигрывает микшер.
    genExploreMusic(sounds_[SOUND_MUSIC_EXPLORE], MUSIC_RATE);
    genCombatMusic (sounds_[SOUND_MUSIC_COMBAT],  MUSIC_RATE);
    genDungeonMusic(sounds_[SOUND_MUSIC_DUNGEON], MUSIC_RATE);
    genBossMusic   (sounds_[SOUND_MUSIC_BOSS],    MUSIC_RATE);

    // По дорожке на биом и на уклад деревни.
    {
        const PlaceMusic* bt = biomeMusicTable();
        for (u32 i = 0; i < MUSIC_BIOME_COUNT; ++i)
            genPlaceMusic(sounds_[(u32)SOUND_MUSIC_BIOME_FIRST + i],
                          MUSIC_RATE, bt[i]);
        const PlaceMusic* vt = villageMusicTable();
        for (u32 i = 0; i < MUSIC_VILLAGE_COUNT; ++i)
            genPlaceMusic(sounds_[(u32)SOUND_MUSIC_VILLAGE_FIRST + i],
                          MUSIC_RATE, vt[i]);
    }

    initialized_ = true;
    LOGI("SoundRegistry: готово");
}

const Sound& SoundRegistry::get(SoundId id) const {
    static Sound empty;
    if (id >= SOUND_COUNT) return empty;
    return sounds_[id];
}

void registerSoundBank() {
    SoundBank bank;
    bank.prepare = [](u32 sampleRate) { sounds().init(sampleRate); };
    bank.get = [](u16 id) -> const Sound* {
        return id < SOUND_COUNT ? &sounds().get((SoundId)id) : nullptr;
    };
    setSoundBank(bank);
}

} // namespace audio
