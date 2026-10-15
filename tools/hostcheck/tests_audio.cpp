// ============================================================
// tools/hostcheck/tests_audio.cpp — проверки Galdhold,
// звук: музыка, микшер, события звука.
//
// Общее — tests_common.h, порядок запуска — tests_main.cpp.
// ============================================================
#include "tests_common.h"

void testBiomeAndVillageMusic() {
    group("музыка: у каждого биома и деревни своя");

    audio::SoundRegistry::instance().init(48000);
    const auto& reg = audio::SoundRegistry::instance();

    // ---- 1. Треков ровно столько, сколько мест ----
    check((u32)world::BIOME_COUNT == audio::MUSIC_BIOME_COUNT,
          "трек есть у каждого биома");
    check((u32)world::VillageStyle::Count == audio::MUSIC_VILLAGE_COUNT,
          "трек есть у каждого уклада деревни");

    std::vector<std::pair<std::string, audio::SoundId>> tracks;
    const world::BiomeField field(0xB10E5u);   // нужен только за именами
    for (u32 i = 0; i < audio::MUSIC_BIOME_COUNT; ++i)
        tracks.push_back({ field.def((world::BiomeId)i).name,
                           audio::musicForBiome(i) });
    for (u32 i = 0; i < audio::MUSIC_VILLAGE_COUNT; ++i)
        tracks.push_back({ world::villageStyleName((world::VillageStyle)i),
                           audio::musicForVillage(i) });

    // ---- 2. Каждая дорожка звучит и не хрипит ----
    usize bytes = 0;
    int silent = 0, clipped = 0, tooShort = 0;
    std::vector<TrackColour> colours;
    for (const auto& [name, id] : tracks) {
        const audio::Sound& s = reg.get(id);
        bytes += s.samples.size() * sizeof(f32);
        const TrackColour c = colourOf(s);
        colours.push_back(c);
        if (!s.valid() || c.rms < 0.02) { ++silent; }
        f32 peak = 0.f;
        for (f32 v : s.samples) peak = std::max(peak, std::fabs(v));
        if (peak > 0.999f) ++clipped;
        // Петля короче десяти секунд слышна как повтор.
        if (s.duration() < 10.f) ++tooShort;
        if (!s.looping) ++tooShort;
    }
    char m[240];
    std::snprintf(m, sizeof(m), "беззвучных дорожек: %d из %d", silent,
                  (int)tracks.size());
    check(silent == 0, m);
    std::snprintf(m, sizeof(m), "хрипящих дорожек (пик > 0.999): %d", clipped);
    check(clipped == 0, m);
    std::snprintf(m, sizeof(m), "коротких или незацикленных дорожек: %d", tooShort);
    check(tooShort == 0, m);

    // ---- 3. Память ----
    //
    // Шестнадцать шестнадцатисекундных дорожек на частоте потока —
    // это полсотни мегабайт. Музыка синтезируется вчетверо ниже, а
    // разницу доигрывает микшер интерполяцией.
    std::snprintf(m, sizeof(m), "музыка мест занимает %.1f МиБ",
                  (double)bytes / (1024.0 * 1024.0));
    check(bytes < 20u * 1024u * 1024u, m);
    check(reg.get(audio::musicForBiome(0)).sampleRate == audio::MUSIC_RATE,
          "и синтезирована на своей частоте, а не на частоте потока");

    // ---- 4. Ни одна пара не звучит одинаково ----
    //
    // «Своя музыка» — это не свой номер в таблице: шестнадцать
    // одинаковых буферов прошли бы любую проверку на наличие.
    int twins = 0;
    std::string twinNames;
    for (usize a = 0; a < colours.size(); ++a)
        for (usize b = a + 1; b < colours.size(); ++b) {
            const TrackColour& A = colours[a];
            const TrackColour& B = colours[b];
            f64 diff = std::fabs((f64)A.dur - (f64)B.dur) * 0.05;
            for (u32 k = 0; k < 4; ++k) {
                const f64 sum = A.band[k] + B.band[k];
                if (sum > 1e-9) diff += std::fabs(A.band[k] - B.band[k]) / sum;
            }
            if (diff >= 0.04) continue;
            ++twins;
            if (twins <= 3)
                twinNames += " " + tracks[a].first + "/" + tracks[b].first;
        }
    std::snprintf(m, sizeof(m), "пар с неразличимой музыкой: %d%s", twins,
                  twinNames.c_str());
    check(twins == 0, m);

    // ---- 5. Где что играет ----
    {
        audio::MusicContext ctx;
        ctx.biome = (u32)world::Desert;
        check(audio::MusicDirector::trackFor(ctx) == audio::SOUND_MUSIC_BIOME_DESERT,
              "в пустыне играет пустыня");

        ctx.inVillage = true;
        ctx.villageStyle = (u32)world::VillageStyle::Garrison;
        check(audio::MusicDirector::trackFor(ctx)
                  == audio::SOUND_MUSIC_VILLAGE_GARRISON,
              "деревня важнее биома, в котором стоит");

        ctx.underground = true;
        check(audio::MusicDirector::trackFor(ctx) == audio::SOUND_MUSIC_DUNGEON,
              "под землёй важнее и деревни, и биома");

        // Бой с хозяином подземелья (ROADMAP 3.2.10) — свой трек, и он
        // важнее самого подземелья.
        ctx.bossFight = true;
        check(audio::MusicDirector::trackFor(ctx) == audio::SOUND_MUSIC_BOSS,
              "бой с хозяином зала играет свой трек");
        ctx.bossFight = false;
        const audio::Sound& boss = reg.get(audio::SOUND_MUSIC_BOSS);
        f32 bossPeak = 0.f;
        for (f32 v : boss.samples) bossPeak = std::max(bossPeak, std::fabs(v));
        std::snprintf(m, sizeof(m), "трек босса: %.1f с, пик %.2f, по кругу %d",
                      (double)boss.duration(), (double)bossPeak, boss.looping);
        check(boss.duration() >= 10.f && boss.looping && bossPeak > 0.1f && bossPeak <= 0.999f, m);

        ctx.underground = false;
        ctx.inVillage = false;
        ctx.biome = 0xFFFFFFFFu;
        check(audio::MusicDirector::trackFor(ctx) == audio::SOUND_MUSIC_EXPLORE,
              "неизвестное место играет общий трек, а не молчит");
    }

    // ---- 6. Музыка не дёргается на границе ----
    //
    // Граница биомов — не линия, а полоса: игрок переступает её
    // туда-обратно десяток раз в минуту. Музыка, честно следующая за
    // биомом, менялась бы вместе с ним.
    {
        audio::AudioEngine eng;          // без init(): поток AAudio не нужен
        audio::MusicDirector dir;
        dir.init(eng);

        audio::MusicContext ctx;
        ctx.biome = (u32)world::Forest;
        dir.update(0.05f, ctx);
        check(dir.placeTrack() == audio::SOUND_MUSIC_BIOME_FOREST,
              "первое место включается сразу, без выдержки");

        // Шагнули в поле и тут же обратно в лес.
        ctx.biome = (u32)world::Plains;
        for (int i = 0; i < 20; ++i) dir.update(0.1f, ctx);   // 2 с
        check(dir.placeTrack() == audio::SOUND_MUSIC_BIOME_FOREST,
              "двух секунд в соседнем биоме мало, чтобы сменить музыку");
        ctx.biome = (u32)world::Forest;
        for (int i = 0; i < 20; ++i) dir.update(0.1f, ctx);
        check(dir.placeTrack() == audio::SOUND_MUSIC_BIOME_FOREST,
              "вернулись — музыка и не менялась");

        // А вот если ушли насовсем.
        ctx.biome = (u32)world::Desert;
        const f32 need = audio::MusicDirector::PLACE_HOLD_SEC;
        for (f32 t = 0.f; t < need - 0.5f; t += 0.1f) dir.update(0.1f, ctx);
        check(dir.placeTrack() == audio::SOUND_MUSIC_BIOME_FOREST,
              "до конца выдержки музыка прежняя");
        for (int i = 0; i < 12; ++i) dir.update(0.1f, ctx);
        check(dir.placeTrack() == audio::SOUND_MUSIC_BIOME_DESERT,
              "выдержал срок — музыка сменилась");
        check(dir.crossfading(), "и старая дорожка ещё доигрывает");
        check(dir.placeGain() < 0.35f && dir.fadingGain() > 0.65f,
              "новая дорожка входит с нуля, а не вместо прежней разом");

        // ---- 7. Переход плавный, а не рубленый ----
        //
        // Плавность — это не «когда-нибудь дойдёт»: сумма уровней
        // обязана держаться около единицы всю дорогу. Провалится —
        // будет дыра тишины, превысит — музыки станет вдвое больше.
        f32 fadeSec = 0.f, worstSum = 1.f, bestSum = 1.f;
        while (dir.crossfading() && fadeSec < 30.f) {
            dir.update(0.1f, ctx);
            fadeSec += 0.1f;
            const f32 sum = dir.placeGain() + dir.fadingGain();
            worstSum = std::min(worstSum, sum);
            bestSum  = std::max(bestSum, sum);
        }
        std::snprintf(m, sizeof(m), "переход длился %.1f с при заказанных %.1f",
                      (double)fadeSec,
                      (double)audio::MusicDirector::PLACE_FADE_SEC);
        check(fadeSec > 2.f && fadeSec < audio::MusicDirector::PLACE_FADE_SEC + 2.f, m);
        std::snprintf(m, sizeof(m), "сумма уровней держалась в %.2f..%.2f",
                      (double)worstSum, (double)bestSum);
        check(worstSum > 0.85f && bestSum < 1.15f, m);
        check(!dir.crossfading(), "к концу перехода старая дорожка отпущена");

        // И на самом сигнале: громкость не прыгает ступенькой.
        constexpr u32 FRAMES = 512;
        std::vector<f32> buf((usize)FRAMES * 2);
        f32 prevPeak = -1.f, worstJump = 0.f;
        for (int i = 0; i < 60; ++i) {
            dir.update(0.1f, ctx);
            eng.update(0.1f, {});
            std::fill(buf.begin(), buf.end(), 0.f);
            eng.mixInto(buf.data(), FRAMES);
            f32 peak = 0.f;
            for (f32 v : buf) peak = std::max(peak, std::fabs(v));
            if (prevPeak >= 0.f)
                worstJump = std::max(worstJump, std::fabs(peak - prevPeak));
            prevPeak = peak;
        }
        std::snprintf(m, sizeof(m), "худший скачок громкости: %.3f",
                      (double)worstJump);
        check(worstJump < 0.35f, m);

        dir.shutdown();
    }
}

// ------------------------------------------------------------
// Микшер умеет играть звук, записанный не с частотой потока.
//
// Без этого музыку пришлось бы синтезировать на 48 кГц — полсотни
// мегабайт на шестнадцать дорожек, которые слышно ровно так же.
// ------------------------------------------------------------
void testMixerResamples() {
    group("audio: звук с чужой частотой");

    audio::SoundRegistry::instance().init(48000);
    const auto& reg = audio::SoundRegistry::instance();

    audio::AudioEngine eng;               // без init(): поток AAudio не нужен
    eng.setMasterVolume(1.f);
    eng.setSfxVolume(1.f);
    eng.setMusicVolume(1.f);

    constexpr u32 OUT_RATE = 48000;
    check(eng.sampleRate() == OUT_RATE, "поток идёт на 48 кГц");

    const audio::SoundId ID = audio::SOUND_MUSIC_BIOME_PLAINS;
    const audio::Sound& src = reg.get(ID);
    check(src.valid() && src.sampleRate == audio::MUSIC_RATE,
          "дорожка записана не на частоте потока");

    // Частота нулевых переходов — грубая мера высоты тона. Она
    // сравнивается с собой же: если бы курсор шёл по сэмплу за
    // сэмпл, дорожка на 12 кГц играла бы вчетверо выше и вчетверо
    // быстрее, и число переходов в секунду выросло бы вчетверо.
    auto crossRate = [](const f32* v, usize n, usize stride, f32 seconds) {
        int z = 0;
        for (usize i = 1; i < n; ++i) {
            const f32 a = v[(i - 1) * stride], b = v[i * stride];
            if ((a <= 0.f && b > 0.f) || (a >= 0.f && b < 0.f)) ++z;
        }
        return (f32)z / seconds;
    };

    const usize srcN = std::min<usize>(src.frames, audio::MUSIC_RATE);  // 1 с
    const f32 srcHz = crossRate(src.samples.data(), srcN, 1,
                                (f32)srcN / (f32)audio::MUSIC_RATE);

    auto v = eng.play(ID, 1.f, /*looping=*/true);
    check(v.valid(), "дорожка запустилась");
    eng.setVoiceIsMusic(v, true);
    eng.update(0.01f, {});

    constexpr u32 FRAMES = OUT_RATE;      // секунда
    std::vector<f32> buf((usize)FRAMES * 2, 0.f);
    eng.mixInto(buf.data(), FRAMES);
    const f32 outHz = crossRate(buf.data(), FRAMES, 2, 1.f);

    char m[200];
    std::snprintf(m, sizeof(m),
                  "высота тона сохранилась: %.0f переходов в источнике, %.0f на выходе",
                  (double)srcHz, (double)outHz);
    check(srcHz > 1.f && std::fabs(outHz - srcHz) < srcHz * 0.25f, m);

    f32 peak = 0.f;
    for (u32 i = 0; i < FRAMES; ++i) peak = std::max(peak, std::fabs(buf[i * 2]));
    std::snprintf(m, sizeof(m), "амплитуда сохранилась: %.2f", (double)peak);
    check(peak > 0.05f && peak <= 1.0f, m);

    // Интерполяция, а не ступенька: без неё три сэмпла из четырёх
    // были бы точной копией предыдущего.
    int flat = 0;
    for (u32 i = 1; i < FRAMES; ++i)
        if (buf[(i - 1) * 2] == buf[i * 2]) ++flat;
    std::snprintf(m, sizeof(m), "повторов подряд идущих сэмплов: %d из %u",
                  flat, FRAMES - 1);
    check(flat < (int)FRAMES / 10, m);

    // Звук с частотой потока проходит ровно как раньше: шаг курсора
    // целый, дробной части нет, интерполяция ничего не меняет.
    {
        audio::AudioEngine e2;
        e2.setMasterVolume(1.f); e2.setSfxVolume(1.f);
        auto c = e2.play(audio::SOUND_UI_CLICK, 1.f, false);
        check(c.valid(), "обычный звук запускается");
        e2.update(0.01f, {});
        std::vector<f32> b2(512 * 2, 0.f);
        e2.mixInto(b2.data(), 512);
        const audio::Sound& click = reg.get(audio::SOUND_UI_CLICK);
        check(click.sampleRate == OUT_RATE, "щелчок записан на частоте потока");
        f32 worst = 0.f;
        for (u32 i = 0; i < 512 && i < click.frames; ++i)
            worst = std::max(worst,
                             std::fabs(b2[i * 2] - click.samples[i] * click.defaultGain));
        std::snprintf(m, sizeof(m),
                      "звук на частоте потока проходит без искажений (%.6f)",
                      (double)worst);
        check(worst < 1e-5f, m);
    }
}

// ------------------------------------------------------------
void testEveryAudioEventIsFired() {
    group("звук: каждое событие кто-то вызывает");

    // AudioEvents — это список того, что игра умеет озвучить.
    // Метод, который написан и ни разу не позван, выглядит в
    // заголовке как работающий звук, а на устройстве его просто нет.
    // Так молчали попадание стрелы, попадание заклинания, замах моба
    // и закрытие окна: четыре события из тридцати одного.
    const std::string hdr =
        readSource("app/src/main/cpp/src/audio/audio_events.h");
    check(!hdr.empty(), "заголовок звуковых событий прочитан");
    if (hdr.empty()) return;

    // Имена методов: строки вида `    void имя(` внутри class.
    std::vector<std::string> names;
    usize p = 0;
    while ((p = hdr.find("void ", p)) != std::string::npos) {
        const usize s0 = p + 5;
        usize e = s0;
        while (e < hdr.size() &&
               (std::isalnum((unsigned char)hdr[e]) || hdr[e] == '_')) ++e;
        if (e < hdr.size() && hdr[e] == '(') {
            const std::string n = hdr.substr(s0, e - s0);
            if (n != "setEngine") names.push_back(n);
        }
        p = e;
    }
    check(names.size() >= 25, "события в заголовке найдены");
    if (names.size() < 25) std::printf("       найдено %zu\n", names.size());

    // Весь код игры, кроме самого модуля звука: там эти имена стоят
    // в определениях, а не в вызовах.
    std::string all;
    collectSources("app/src/main/cpp/src",
                   { "audio_events.h", "audio_events.cpp" }, all);
    check(all.size() > 100000, "исходники игры прочитаны");
    if (all.size() <= 100000) return;

    usize silent = 0;
    std::string firstBad;
    for (const auto& n : names) {
        if (all.find("()." + n + "(") != std::string::npos) continue;
        ++silent;
        if (firstBad.empty()) firstBad = n;
    }
    check(silent == 0, "ни одно не осталось без вызова");
    if (silent) std::printf("       первое без вызова: %s (всего %zu)\n",
                            firstBad.c_str(), silent);
}

// ------------------------------------------------------------
void testStepsSoundLikeStepsAndRainLikeRain() {
    group("звук: шаг со своей поверхности, дождь петлёй");

    audio::SoundRegistry::instance().init(48000);
    const auto& reg = audio::sounds();

    /// Что слышно в звуке.
    struct Profile {
        f32 dur = 0.f;
        f32 peak = 0.f;
        f32 rms = 0.f;
        /// Доля энергии в верхней половине спектра — грубо, по числу
        /// смен знака. Шипение траву от камня отличает именно этим.
        f32 bright = 0.f;
        /// Во сколько раз начало громче хвоста. У щелчка вся энергия
        /// в начале; у шага за ударом идёт шорох.
        f32 headToTail = 0.f;
    };

    auto profileOf = [&](audio::SoundId id, u32 from, u32 count) {
        Profile p{};
        const audio::Sound& s = reg.get(id);
        if (!s.valid() || from + count > s.frames) return p;
        p.dur = (f32)count / (f32)s.sampleRate;

        f64 sum = 0.0;
        i32 crossings = 0;
        f32 prev = 0.f;
        for (u32 i = 0; i < count; ++i) {
            const f32 v = s.samples[from + i];
            p.peak = std::max(p.peak, std::fabs(v));
            sum += (f64)v * (f64)v;
            if ((v >= 0.f) != (prev >= 0.f)) ++crossings;
            prev = v;
        }
        p.rms = (f32)std::sqrt(sum / (f64)count);
        p.bright = (f32)crossings / (f32)count;

        // Голова — первая шестая, хвост — последняя треть.
        const u32 head = count / 6, tailFrom = count - count / 3;
        f64 hs = 0.0, ts = 0.0;
        for (u32 i = 0; i < head; ++i) {
            const f32 v = s.samples[from + i];
            hs += (f64)v * (f64)v;
        }
        for (u32 i = tailFrom; i < count; ++i) {
            const f32 v = s.samples[from + i];
            ts += (f64)v * (f64)v;
        }
        const f64 hr = std::sqrt(hs / (f64)std::max(1u, head));
        const f64 tr = std::sqrt(ts / (f64)std::max(1u, count - tailFrom));
        p.headToTail = tr > 1e-9 ? (f32)(hr / tr) : 1e9f;
        return p;
    };

    // ---- 1. Шаг длится как шаг, а не как щелчок ----
    //
    // Прежний шаг был одной вспышкой шума в восемьдесят
    // миллисекунд — то есть щелчком, и слышался «тук».
    struct Mat { audio::SoundId id; const char* what; };
    const Mat mats[] = {
        { audio::SOUND_FOOTSTEP_DIRT,  "земля" },
        { audio::SOUND_FOOTSTEP_GRASS, "трава" },
        { audio::SOUND_FOOTSTEP_STONE, "камень" },
        { audio::SOUND_FOOTSTEP_WOOD,  "доска" },
        { audio::SOUND_FOOTSTEP_SAND,  "песок" },
        { audio::SOUND_FOOTSTEP_WATER, "вода" },
    };

    std::map<std::string, Profile> profiles;
    for (const Mat& m : mats) {
        const audio::Sound& s = reg.get(m.id);
        check(s.valid(), "звук шага сгенерирован");
        if (!s.valid()) continue;

        // Четыре варианта в одном буфере.
        const u32 one = s.frames / 4;
        const Profile p = profileOf(m.id, 0, one);
        profiles[m.what] = p;

        char msg[200];
        std::snprintf(msg, sizeof(msg),
                      "%s: %.0f мс, пик %.2f, яркость %.3f, голова/хвост %.1f",
                      m.what, (double)p.dur * 1000.0, (double)p.peak,
                      (double)p.bright, (double)p.headToTail);
        check(true, msg);

        check(p.dur > 0.14f, "шаг длится дольше щелчка");
        check(p.peak > 0.05f, "и его слышно");
        check(p.peak <= 1.0f, "и он не клиппует");

        // Два варианта подряд обязаны отличаться: одинаковый шаг
        // слышен как запись, пущенная по кругу.
        const Profile p2 = profileOf(m.id, one, one);
        check(std::fabs(p2.rms - p.rms) > 1e-5f ||
              std::fabs(p2.peak - p.peak) > 1e-5f,
              "и соседний вариант звучит иначе");
    }

    // ---- 2. Поверхности слышно РАЗНЫМИ ----
    //
    // Раньше их различал один параметр фильтра, и по звуку камень от
    // травы почти не отличался.
    {
        const f32 grassB = profiles["трава"].bright;
        const f32 stoneB = profiles["камень"].bright;
        const f32 sandB  = profiles["песок"].bright;
        char m[200];
        std::snprintf(m, sizeof(m),
                      "яркость: трава %.3f, камень %.3f, песок %.3f, "
                      "доска %.3f, вода %.3f",
                      (double)grassB, (double)stoneB, (double)sandB,
                      (double)profiles["доска"].bright,
                      (double)profiles["вода"].bright);
        check(true, m);

        // Камень звонче травы — у него резкий удар и звон, а не шорох.
        check(stoneB > grassB * 1.2f, "камень звонче травы");

        // И ни одна пара не звучит одинаково.
        i32 samePairs = 0;
        for (const Mat& a : mats)
            for (const Mat& b : mats) {
                if (a.id >= b.id) continue;
                const Profile& pa = profiles[a.what];
                const Profile& pb = profiles[b.what];
                if (std::fabs(pa.bright - pb.bright) < 0.005f &&
                    std::fabs(pa.dur - pb.dur) < 0.005f) ++samePairs;
            }
        check(samePairs == 0, "и ни одна пара поверхностей не звучит одинаково");
    }

    // ---- 3. У шага есть хвост, а не только удар ----
    //
    // Это и отличает шаг от стука: нога не просто бьёт, она ещё и
    // доезжает по поверхности.
    {
        i32 withTail = 0;
        for (const Mat& m : mats) {
            // Голова громче хвоста всегда; вопрос — во сколько раз.
            // У щелчка хвоста нет вовсе, и отношение улетает.
            if (profiles[m.what].headToTail < 60.f) ++withTail;
        }
        char msg[140];
        std::snprintf(msg, sizeof(msg),
                      "поверхностей с внятным хвостом: %d из 6", withTail);
        check(true, msg);
        check(withTail >= 5, "почти у каждой поверхности шаг с шорохом");
    }

    // ---- 4. Дождь: петля без щелчка на стыке ----
    {
        const audio::Sound& r = reg.get(audio::SOUND_RAIN);
        check(r.valid(), "шум дождя сгенерирован");
        if (r.valid()) {
            check(r.looping, "и он зациклен");
            check(r.duration() > 2.f, "и петля длиннее двух секунд");

            f32 peak = 0.f;
            f64 sum = 0.0;
            for (u32 i = 0; i < r.frames; ++i) {
                peak = std::max(peak, std::fabs(r.samples[i]));
                sum += (f64)r.samples[i] * (f64)r.samples[i];
            }
            const f32 rms = (f32)std::sqrt(sum / (f64)r.frames);
            char m[160];
            std::snprintf(m, sizeof(m),
                          "дождь: %.1f с, пик %.2f, средняя громкость %.3f",
                          (double)r.duration(), (double)peak, (double)rms);
            check(true, m);
            check(peak > 0.05f && peak <= 1.f, "дождь слышен и не клиппует");
            check(rms > 0.01f, "и звучит непрерывно, а не редкими каплями");

            // Стык: разрыв волны в точке склейки слышится щелчком раз
            // в четыре секунды.
            const f32 first = std::fabs(r.samples[0]);
            const f32 last  = std::fabs(r.samples[r.frames - 1]);
            std::snprintf(m, sizeof(m), "на стыке петли %.4f и %.4f",
                          (double)first, (double)last);
            check(true, m);
            check(first < peak * 0.1f && last < peak * 0.1f,
                  "и петля сшита без щелчка");
        }
    }

    // ---- 5. Дождь заводится и глохнет вместе с погодой ----
    {
        audio::AudioEngine eng;
        audio::AudioEvents ev;
        ev.setEngine(&eng);

        const u32 before = eng.activeVoiceCount();
        ev.setRain(0.f);
        check(eng.activeVoiceCount() == before,
              "в ясную погоду петля дождя не заводится");

        ev.setRain(0.8f);
        check(eng.activeVoiceCount() > before, "в дождь она звучит");

        // Повторный вызов не плодит голоса: дождь идёт каждый кадр.
        const u32 during = eng.activeVoiceCount();
        for (i32 i = 0; i < 50; ++i) ev.setRain(0.5f + 0.01f * (f32)i);
        char m[140];
        std::snprintf(m, sizeof(m), "голосов при дожде %u, после 50 кадров %u",
                      during, eng.activeVoiceCount());
        check(true, m);
        check(eng.activeVoiceCount() == during,
              "и за полсотни кадров не размножается");

        ev.setRain(0.f);
        // Затухание: дождь не обрывается, поэтому голос ещё живёт.
        // Важно, что новый после этого не заводится.
        ev.setRain(0.f);
        check(eng.activeVoiceCount() <= during, "а кончившись — стихает");
    }
}


// ------------------------------------------------------------
// Микшер звука.
//
// Подсистема целиком проверяема на хосте: звуки синтезируются
// процедурно, а AAudio нужен только чтобы отдать готовый буфер
// наружу. mixInto можно звать напрямую — это и есть то, что делает
// звуковой поток.
//
// Ловим ровно те дефекты, которые нашлись обзором и которые никак
// себя не проявляют, кроме как «звук какой-то странный»: молчащий
// ползунок громкости музыки, оборванное затухание и дескриптор
// давно закончившегося звука, управляющий чужим голосом.
// ------------------------------------------------------------
void testAudioMixer() {
    group("audio::AudioEngine");

    audio::SoundRegistry::instance().init(48000);
    audio::AudioEngine eng;              // без init(): поток AAudio не нужен

    constexpr u32 FRAMES = 256;
    std::vector<f32> buf((usize)FRAMES * 2);
    auto peak = [&]() {
        f32 m = 0.f;
        for (f32 x : buf) m = std::max(m, std::fabs(x));
        return m;
    };
    auto mix = [&]() {
        std::fill(buf.begin(), buf.end(), 0.f);
        eng.mixInto(buf.data(), FRAMES);
    };
    // Доводит микшер до полной тишины. Без этого чужой недоигравший
    // голос маскирует проверку: тишину от него не отличить.
    auto drain = [&]() {
        for (int i = 0; i < 20000; ++i) { mix(); if (peak() == 0.f) return true; }
        return false;
    };

    eng.setMasterVolume(1.f);
    eng.setSfxVolume(1.f);
    eng.setMusicVolume(1.f);

    // --- громкость категорий действительно применяется ---
    auto sfx = eng.play(audio::SOUND_UI_CLICK, 1.f, /*looping=*/true);
    check(sfx.valid(), "звук запускается");
    eng.update(0.016f, {});
    mix();
    const f32 loud = peak();
    check(loud > 0.f, "звучащий голос даёт ненулевой сигнал");

    eng.setSfxVolume(0.f);
    eng.update(0.016f, {});
    mix();
    check(peak() < loud * 0.01f, "ползунок эффектов заглушает эффект");

    eng.setSfxVolume(1.f);
    eng.setVoiceIsMusic(sfx, true);
    eng.setMusicVolume(0.f);
    eng.update(0.016f, {});
    mix();
    check(peak() < loud * 0.01f, "ползунок музыки заглушает музыку");

    // Громкость, заданную владельцем голоса, пересчёт громкостей
    // обязан уважать, а не затирать: setVoiceGain и update() писали в
    // одно поле, и ползунок музыки не работал вовсе.
    eng.setMusicVolume(1.f);
    eng.setVoiceGain(sfx, 0.25f);
    eng.update(0.016f, {});
    mix();
    const f32 quarter = peak();
    eng.setVoiceGain(sfx, 1.0f);
    eng.update(0.016f, {});
    mix();
    const f32 full = peak();
    check(quarter > 0.f && full > quarter * 2.f,
          "setVoiceGain не затирается пересчётом громкостей");

    eng.stop(sfx, 0.f);
    check(drain(), "после остановки микшер замолкает");

    // --- затухание доигрывает звук, а не повторяет один кусок ---
    //
    // Признак дефекта: у затухающего голоса не сохранялось положение
    // в сэмплах, и каждый следующий буфер брался с того же места —
    // один и тот же кусок, только всё тише. По самому сигналу это не
    // видно (громкость-то падает), поэтому сравниваем ФОРМУ волны:
    // нормируем оба буфера на их собственный пик. При застывшем
    // положении формы совпадут точно.
    auto fading = eng.play(audio::SOUND_MUSIC_EXPLORE, 1.f, /*looping=*/true);
    check(fading.valid(), "длинный звук запускается");
    eng.update(0.016f, {});
    eng.stop(fading, 2.0f);

    mix();
    std::vector<f32> blockA = buf;
    mix();
    std::vector<f32> blockB = buf;

    auto normalize = [](std::vector<f32>& v) {
        f32 m = 0.f;
        for (f32 x : v) m = std::max(m, std::fabs(x));
        if (m > 0.f) for (f32& x : v) x /= m;
        return m;
    };
    const f32 peakA = normalize(blockA);
    const f32 peakB = normalize(blockB);
    check(peakA > 0.f && peakB > 0.f, "затухающий голос ещё звучит");

    f32 shapeDiff = 0.f;
    for (usize i2 = 0; i2 < blockA.size(); ++i2)
        shapeDiff = std::max(shapeDiff, std::fabs(blockA[i2] - blockB[i2]));
    check(shapeDiff > 0.01f,
          "затухающий голос продолжает звук, а не повторяет тот же кусок");

    // Затухание обязано длиться столько, сколько заказано. Именно
    // это ломал прежний порядок записи: состояние Freeing
    // публиковалось раньше длительности, и звуковой поток мог
    // увидеть длительность от прошлого использования слота — а если
    // та была нулевой, звук обрывался мгновенно вместо угасания.
    //
    // Сравнивать огибающую по соседним буферам бессмысленно: сам
    // материал нарастает быстрее, чем снимает двухсекундный спад.
    // Проверяем по времени: на середине ещё слышно, после конца —
    // тишина. Один буфер это 256/48000 секунды.
    constexpr int BLOCKS_PER_SEC = 48000 / (int)FRAMES;
    bool audibleMidway = false;
    for (int i2 = 0; i2 < BLOCKS_PER_SEC; ++i2) {       // ~первая секунда из двух
        mix();
        if (peak() > 0.f) audibleMidway = true;
    }
    check(audibleMidway, "на середине заказанного спада звук ещё слышен");

    for (int i2 = 0; i2 < BLOCKS_PER_SEC * 2; ++i2) mix();   // спад заведомо кончился
    mix();
    check(peak() == 0.f, "после конца спада голос замолкает сам");

    eng.stop(fading, 0.f);
    check(drain(), "затухавший голос освобождается");

    // --- устаревший дескриптор не управляет чужим голосом ---
    auto oneShot = eng.play(audio::SOUND_UI_CLICK, 1.f, /*looping=*/false);
    check(oneShot.valid(), "одноразовый звук запускается");
    check(drain(), "доигравший звук освобождает голос");
    check(eng.activeVoiceCount() == 0, "активных голосов не осталось");

    auto fresh = eng.play(audio::SOUND_UI_CLICK, 1.f, /*looping=*/true);
    check(fresh.valid(), "слот переиспользуется");
    check(fresh.id == oneShot.id, "тот же слот — проверка имеет смысл");
    check(!(fresh == oneShot), "у нового голоса другое поколение");

    eng.update(0.016f, {});
    mix();
    const f32 before = peak();
    check(before > 0.f, "новый голос слышен");

    eng.stop(oneShot, 0.f);            // устаревший дескриптор
    eng.update(0.016f, {});
    mix();
    check(peak() > before * 0.5f, "устаревший дескриптор не глушит чужой голос");

    eng.setVoiceGain(oneShot, 0.f);    // он же
    eng.update(0.016f, {});
    mix();
    check(peak() > before * 0.5f, "устаревший дескриптор не меняет чужую громкость");

    eng.stop(fresh, 0.f);
    check(drain(), "чужой голос останавливается своим дескриптором");

    // --- молчащий голос не выпадает из синхронизации ---
    //
    // Все четыре музыкальные петли играют всегда, слышна одна;
    // переключение треков — плавная смена громкостей. Молчащие
    // голоса мы не смешиваем, но положение в сэмплах у них обязано
    // идти дальше: иначе вернувшаяся громкость продолжит трек с
    // давно устаревшего места, и переход прозвучит рывком.
    {
        audio::AudioEngine a, b;
        a.setMasterVolume(1.f); a.setSfxVolume(1.f);
        b.setMasterVolume(1.f); b.setSfxVolume(1.f);

        auto va = a.play(audio::SOUND_MUSIC_EXPLORE, 1.f, true);
        auto vb = b.play(audio::SOUND_MUSIC_EXPLORE, 1.f, true);
        check(va.valid() && vb.valid(), "две одинаковые петли запускаются");

        std::vector<f32> bufA((usize)FRAMES * 2), bufB((usize)FRAMES * 2);
        auto mixTo = [&](audio::AudioEngine& e, std::vector<f32>& dst) {
            std::fill(dst.begin(), dst.end(), 0.f);
            e.mixInto(dst.data(), FRAMES);
        };

        // Первый играет громко, второй молчит — двадцать буферов.
        a.setVoiceGain(va, 1.f);
        b.setVoiceGain(vb, 0.f);
        for (int i2 = 0; i2 < 20; ++i2) {
            a.update(0.016f, {}); mixTo(a, bufA);
            b.update(0.016f, {}); mixTo(b, bufB);
        }
        // Теперь оба громкие: если молчавший не двигал курсор, он
        // отстанет ровно на эти двадцать буферов.
        b.setVoiceGain(vb, 1.f);
        a.update(0.016f, {}); mixTo(a, bufA);
        b.update(0.016f, {}); mixTo(b, bufB);

        f32 diff = 0.f;
        for (usize i2 = 0; i2 < bufA.size(); ++i2)
            diff = std::max(diff, std::fabs(bufA[i2] - bufB[i2]));
        check(diff < 1e-5f, "молчавший голос остался на том же месте трека");
    }

    // --- выход за пределы не ломает буфер ---
    for (int i = 0; i < 70; ++i) eng.play(audio::SOUND_UI_CLICK, 1.f, true);
    eng.update(0.016f, {});
    mix();
    bool finite = true;
    for (f32 x : buf) if (!(x >= -1.0001f && x <= 1.0001f)) finite = false;
    check(finite, "сигнал не выходит за пределы даже при переполнении голосов");
}
