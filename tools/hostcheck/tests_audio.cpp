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

    // ---- 7. «Миг тишины» финишера (ROADMAP 3.4.1, раздел 21) ----
    // Музыка быстро стихает, держится и возвращается — всё за секунду
    // с небольшим; повтор продлевает, а не углубляет.
    {
        audio::AudioEngine eng;          // без init(): поток AAudio не нужен
        audio::MusicDirector dir;
        dir.init(eng);
        audio::MusicContext ctx;
        dir.update(0.05f, ctx);
        check(dir.duckGain() == 1.f, "без финишера музыка не приглушена");
        dir.duck(audio::MusicDirector::FINISHER_DUCK_SEC);
        f32 t = 0.f, lowAt = -1.f, backAt = -1.f, lowest = 1.f;
        for (int i = 0; i < 100 && backAt < 0.f; ++i) {
            dir.update(0.02f, ctx);
            t += 0.02f;
            lowest = std::min(lowest, dir.duckGain());
            if (lowAt < 0.f && dir.duckGain() <= audio::MusicDirector::DUCK_LEVEL + 1e-4f) lowAt = t;
            if (lowAt >= 0.f && dir.duckGain() >= 1.f - 1e-4f) backAt = t;
        }
        std::snprintf(m, sizeof(m), "стихла за %.2f с до %.2f, вернулась к %.2f с", (double)lowAt,
                      (double)lowest, (double)backAt);
        check(lowAt > 0.f && lowAt <= 0.12f && backAt > 0.5f && backAt <= 1.15f, m);
        dir.duck(0.3f);
        dir.duck(0.3f);
        for (int i = 0; i < 10; ++i) dir.update(0.02f, ctx);
        check(dir.duckGain() >= audio::MusicDirector::DUCK_LEVEL - 1e-4f,
              "повтор не опускает ниже уровня приглушения");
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
    const std::string full =
        readSource("app/src/main/cpp/src/audio/audio_events.h");
    check(!full.empty(), "заголовок звуковых событий прочитан");
    if (full.empty()) return;
    // События — открытая часть класса; закрытая — его собственная
    // кухня (say, say3D), её снаружи не зовут.
    const std::string hdr = full.substr(0, full.find("private:"));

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

    // Звук систем такта — событием (world/cues.h, RC-01): все события
    // звука зовёт одно проигрывание (world::playCue), и проверка выше там
    // их и находит. Поэтому ещё — каждое значение world::Sound кто-то
    // отдаёт: система, переставшая отдавать свой звук, иначе замолчала бы
    // незаметно.
    {
        const std::string hdr2 = readSource("app/src/main/cpp/src/world/cues.h");
        std::vector<std::string> sounds;
        const usize from = hdr2.find("enum class Sound : u8 {");
        const usize to = from == std::string::npos ? std::string::npos : hdr2.find("};", from);
        for (usize q = from; from != std::string::npos && q < to;) {
            const usize nl = hdr2.find('\n', q);
            std::string line = hdr2.substr(q, (nl == std::string::npos ? to : nl) - q);
            q = nl == std::string::npos ? to : nl + 1;
            const usize a = line.find_first_not_of(' ');
            if (a == std::string::npos || !std::isupper((unsigned char)line[a])) continue;
            usize b = a;
            while (b < line.size() && (std::isalnum((unsigned char)line[b]) || line[b] == '_')) ++b;
            if (b < line.size() && line[b] == ',') sounds.push_back(line.substr(a, b - a));
        }
        std::string game;
        collectSources("app/src/main/cpp/src", { "audio_events.h", "audio_events.cpp", "cues.h", "cues.cpp" }, game);
        usize mute = 0;
        std::string firstMute;
        for (const auto& n : sounds) {
            if (game.find("Sound::" + n + ")") != std::string::npos ||
                game.find("Sound::" + n + ",") != std::string::npos) continue;
            ++mute;
            if (firstMute.empty()) firstMute = n;
        }
        char sm[200];
        std::snprintf(sm, sizeof(sm), "каждый звук такта (world::Sound, %zu) кто-то отдаёт%s%s", sounds.size(),
                      mute ? " — молчит: " : "", firstMute.c_str());
        check(sounds.size() >= 25 && mute == 0, sm);
    }
}

// ------------------------------------------------------------
// Звуки взаимодействий (ROADMAP 3.3.8): банк.
//
// Каждый складывается без ошибок, звучит, а не молчит, не совпадает с
// другим и вместе с остальными укладывается в бюджеты: памяти — в
// секундах звука, запуска — в отсчётах всех наложенных слоёв (время
// синтеза растёт с ними, а часы под санитайзером мерили бы
// санитайзер).
// ------------------------------------------------------------
void testInteractionSoundBank() {
    group("звук: у взаимодействий свои звуки, в бюджете запуска");
    audio::SoundRegistry::instance().init(48000);
    char m[200];

    /// ring — сколько секунд после последнего сильного удара (выше
    /// половины пика) огибающая спадает вдесятеро: звон тела.
    struct Prof { f32 dur, peak, rms, bright, ring; };
    std::vector<Prof> prof;
    f32 total = 0.f;
    u64 work = 0;
    bool allOk = true, sameAsBank = true;
    for (u32 id = audio::INTERACTION_SOUND_FIRST; id <= audio::INTERACTION_SOUND_LAST; ++id) {
        audio::Sound s;
        u64 w = 0;
        const bool made = audio::synthInteraction((audio::SoundId)id, 48000, s, &w);
        work += w;
        Prof p{ 0.f, 0.f, 0.f, 0.f, 0.f };
        bool finite = true;
        f64 sum = 0.0;
        i32 crossings = 0;
        f32 prev = 0.f;
        for (u32 i = 0; i < s.frames; ++i) {
            const f32 v = s.samples[i];
            finite &= std::isfinite(v);
            p.peak = std::max(p.peak, std::fabs(v));
            sum += (f64)v * (f64)v;
            if ((v >= 0.f) != (prev >= 0.f)) ++crossings;
            prev = v;
        }
        if (s.frames > 0) {
            p.dur = s.duration();
            p.rms = (f32)std::sqrt(sum / (f64)s.frames);
            p.bright = (f32)crossings / (f32)s.frames;
            // Звон: от последнего сильного удара окнами по 10 мс, пока
            // пик окна не упадёт вдесятеро от пика первого окна.
            u32 last = 0;
            for (u32 i = 0; i < s.frames; ++i)
                if (std::fabs(s.samples[i]) > 0.5f * p.peak) last = i;
            const u32 W = s.sampleRate / 100;
            auto windowPeak = [&](u32 from) {
                f32 mx = 0.f;
                for (u32 i = from; i < from + W && i < s.frames; ++i) mx = std::max(mx, std::fabs(s.samples[i]));
                return mx;
            };
            const f32 ref = windowPeak(last);
            u32 j = last;
            while (j + W < s.frames && windowPeak(j) >= ref * 0.1f) j += W;
            p.ring = (f32)(j - last) / (f32)s.sampleRate;
        }
        const bool ok = made && s.valid() && finite && p.peak > 0.2f && p.peak <= 1.f &&
                        p.rms > 0.01f && p.dur >= 0.2f;
        if (!ok) {
            std::snprintf(m, sizeof(m), "звук %u: сделан %d, отсчётов %u, пик %.3f, rms %.4f",
                          id, (int)made, s.frames, (double)p.peak, (double)p.rms);
            check(false, m);
        }
        allOk &= ok;
        // Банк игры делает тот же звук тем же кодом.
        const audio::Sound& bank = audio::sounds().get((audio::SoundId)id);
        sameAsBank &= bank.frames == s.frames && bank.samples == s.samples;
        total += p.dur;
        prof.push_back(p);
    }
    check(allOk, "каждый звук взаимодействия складывается и звучит, без перегруза");
    check(sameAsBank, "банк игры делает их тем же кодом");
    audio::Sound none;
    check(!audio::synthInteraction(audio::SOUND_UI_CLICK, 48000, none) && none.frames == 0,
          "не взаимодействие — не синтезируется этим путём");
    std::snprintf(m, sizeof(m), "все вместе — %.2f с звука при бюджете %.1f с",
                  (double)total, (double)audio::INTERACTION_SOUNDS_BUDGET_S);
    check(total <= audio::INTERACTION_SOUNDS_BUDGET_S, m);
    std::snprintf(m, sizeof(m), "слои синтеза — %.1f с отсчётов при бюджете запуска %.0f с",
                  (double)work / 48000.0, (double)audio::INTERACTION_SYNTH_BUDGET_S);
    check(work > (u64)(total * 48000.f) &&
              (f64)work <= (f64)audio::INTERACTION_SYNTH_BUDGET_S * 48000.0, m);

    // Никакие два не совпадают: хоть длиной, хоть яркостью, хоть
    // громкостью — по чему-то ухо их различает.
    usize same = 0;
    for (usize a = 0; a < prof.size(); ++a)
        for (usize b = a + 1; b < prof.size(); ++b) {
            auto near = [](f32 x, f32 y) { return std::fabs(x - y) <= 0.05f * std::max(x, y); };
            if (near(prof[a].dur, prof[b].dur) && near(prof[a].bright, prof[b].bright) &&
                near(prof[a].rms, prof[b].rms))
                ++same;
        }
    check(same == 0, "никакие два звука не совпадают");

    // То, из чего звук выведен, в нём и слышно.
    auto P = [&](audio::SoundId id) { return prof[(u32)id - audio::INTERACTION_SOUND_FIRST]; };
    std::snprintf(m, sizeof(m), "сталь звенит, дерево глохнет: после последнего удара "
                  "наковальня стихает вдесятеро за %.2f с, киянка — за %.2f с",
                  (double)P(audio::SOUND_CRAFT_ANVIL).ring, (double)P(audio::SOUND_CRAFT_WORKBENCH).ring);
    check(P(audio::SOUND_CRAFT_ANVIL).ring > 3.f * P(audio::SOUND_CRAFT_WORKBENCH).ring, m);
    check(P(audio::SOUND_PAGE).bright > 2.f * P(audio::SOUND_DRINK).bright &&
              P(audio::SOUND_REPAIR).bright > P(audio::SOUND_EAT).bright,
          "шелест бумаги и брусок по стали — ярче глотка и жевания");
    check(P(audio::SOUND_TRADE).bright > P(audio::SOUND_SPILL).bright,
          "монеты звенят выше, чем сыплется смешанная добыча");
}

// ------------------------------------------------------------
// Звуки Резонанса (ROADMAP 3.4.1, разделы 10, 21): у каждой формы
// финишера, у всплеска, ступени и полной шкалы — свой звук; общий
// отклик мира звенит у всех; энергия — выше 300 Гц (динамик телефона
// ниже почти не играет); всё — в бюджете запуска.
// ------------------------------------------------------------
void testResonanceSoundBank() {
    group("звук: у Резонанса свои звуки, в бюджете запуска");
    audio::SoundRegistry::instance().init(48000);
    char m[220];

    struct Prof { f32 dur, rms, bright, high; };
    std::vector<Prof> prof;
    f32 total = 0.f;
    u64 work = 0;
    bool allOk = true, sameAsBank = true, highOk = true;
    for (u32 id = audio::RESONANCE_SOUND_FIRST; id <= audio::RESONANCE_SOUND_LAST; ++id) {
        audio::Sound s;
        u64 w = 0;
        const bool made = audio::synthResonance((audio::SoundId)id, 48000, s, &w);
        work += w;
        Prof p{ s.duration(), 0.f, 0.f, 0.f };
        f32 peak = 0.f, prev = 0.f, lp = 0.f;
        f64 sum = 0.0, hsum = 0.0;
        i32 crossings = 0;
        bool finite = true;
        // Доля энергии выше 300 Гц — после однополюсного фильтра.
        const f32 a = 1.f - std::exp(-6.2831853f * 300.f / 48000.f);
        for (u32 i = 0; i < s.frames; ++i) {
            const f32 v = s.samples[i];
            finite &= std::isfinite(v);
            peak = std::max(peak, std::fabs(v));
            sum += (f64)v * (f64)v;
            lp += a * (v - lp);
            hsum += (f64)(v - lp) * (f64)(v - lp);
            if ((v >= 0.f) != (prev >= 0.f)) ++crossings;
            prev = v;
        }
        if (s.frames > 0) {
            p.rms = (f32)std::sqrt(sum / (f64)s.frames);
            p.bright = (f32)crossings / (f32)s.frames;
            p.high = sum > 0.0 ? (f32)(hsum / sum) : 0.f;
        }
        const bool ok = made && s.valid() && finite && peak > 0.2f && peak <= 1.f && p.rms > 0.005f &&
                        p.dur >= 0.2f;
        if (!ok) {
            std::snprintf(m, sizeof(m), "звук %u: сделан %d, пик %.3f, rms %.4f", id, (int)made,
                          (double)peak, (double)p.rms);
            check(false, m);
        }
        if (p.high < 0.6f) {
            std::snprintf(m, sizeof(m), "звук %u: выше 300 Гц — %.0f%% энергии", id, (double)(p.high * 100.f));
            check(false, m);
            highOk = false;
        }
        allOk &= ok;
        const audio::Sound& bank = audio::sounds().get((audio::SoundId)id);
        sameAsBank &= bank.frames == s.frames && bank.samples == s.samples;
        total += p.dur;
        prof.push_back(p);
    }
    check(allOk, "каждый звук Резонанса складывается и звучит, без перегруза");
    check(highOk, "основная энергия — выше 300 Гц: динамик телефона её играет");
    check(sameAsBank, "банк игры делает их тем же кодом");
    audio::Sound none;
    check(!audio::synthResonance(audio::SOUND_PARRY, 48000, none) && none.frames == 0,
          "не Резонанс — не синтезируется этим путём");
    std::snprintf(m, sizeof(m), "все вместе — %.2f с звука при бюджете %.1f с; слои — %.1f с отсчётов "
                  "при бюджете %.0f с",
                  (double)total, (double)audio::RESONANCE_SOUNDS_BUDGET_S, (double)work / 48000.0,
                  (double)audio::RESONANCE_SYNTH_BUDGET_S);
    check(total <= audio::RESONANCE_SOUNDS_BUDGET_S &&
              (f64)work <= (f64)audio::RESONANCE_SYNTH_BUDGET_S * 48000.0, m);
    usize same = 0;
    for (usize i = 0; i < prof.size(); ++i)
        for (usize j = i + 1; j < prof.size(); ++j) {
            auto near = [](f32 x, f32 y) { return std::fabs(x - y) <= 0.05f * std::max(x, y); };
            if (near(prof[i].dur, prof[j].dur) && near(prof[i].bright, prof[j].bright) &&
                near(prof[i].rms, prof[j].rms))
                ++same;
        }
    check(same == 0, "никакие два звука Резонанса не совпадают");
    auto P = [&](audio::SoundId id) { return prof[(u32)id - audio::RESONANCE_SOUND_FIRST]; };
    check(P(audio::SOUND_RESONANCE_STEP).rms < P(audio::SOUND_FINISHER_SMASH).rms &&
              P(audio::SOUND_RESONANCE_STEP).dur < P(audio::SOUND_RESONANCE_READY).dur,
          "ступень шкалы — тише и короче добивания и полной шкалы: не заслоняет бой");
}

// ------------------------------------------------------------
// Звуки взаимодействий (ROADMAP 3.3.8): каждое взаимодействие описи
// зовёт своё событие, и звучит оно оттуда, где идёт дело.
//
// Путь — тот же, что в игре: такт исполняет действие экрана
// (player::perform), итог — интерфейсу участника (showOutcome), и тот
// называет звук. Какой — говорит AudioEvents::lastSound.
// ------------------------------------------------------------
void testInteractionsSoundTheirOwn() {
    group("звук: каждое взаимодействие звучит своим, из своего места");
    audio::SoundRegistry::instance().init(48000);
    audio::AudioEngine snd;              // без init(): поток не нужен
    audio::events().setEngine(&snd);
    auto& ev = audio::events();
    char m[200];

    jobs::gJobs.start(2);
    {
        UiRig rig(2400, 1080, 420);
        i32 F = 0;
        const bool arena = flatArena(rig.wd, F);
        check(arena, "площадка построена");
        if (arena) {
            const glm::vec3 feet{ 8.5f, (f32)F, 8.5f };
            rig.pl.controller.setPosition(feet);
            if (auto* prog = rig.pl.progression()) prog->level = 50;
            auto* inv = rig.pl.inventory();

            // ---- Ремесло: станок, которым сделано, и его место ----
            struct St { crafting::StationType type; u16 block; glm::ivec3 cell; audio::SoundId sound; const char* what; };
            const St STATIONS[] = {
                { crafting::StationType::Workbench, world::WORKBENCH,     { 10, F, 8 }, audio::SOUND_CRAFT_WORKBENCH, "верстак" },
                { crafting::StationType::Anvil,     world::ANVIL,         { 8, F, 10 }, audio::SOUND_CRAFT_ANVIL,     "наковальня" },
                { crafting::StationType::Alchemy,   world::ALCHEMY_TABLE, { 6, F, 8 },  audio::SOUND_CRAFT_ALCHEMY,   "алхимический стол" },
                { crafting::StationType::None,      world::AIR,           { 0, 0, 0 },  audio::SOUND_CRAFT_HAND,      "руками" },
            };
            for (const St& st : STATIONS)
                if (st.block != world::AIR) rig.wd.setVoxel(st.cell.x, st.cell.y, st.cell.z, st.block);

            for (const St& st : STATIONS) {
                // Рецепт этого станка, который можно сделать без
                // инструмента и мастерства: ингредиенты — в сумку.
                const crafting::Recipe* rec = nullptr;
                for (const crafting::Recipe& r : crafting::recipes().all())
                    if (r.station == st.type && r.tool == world::Tool::None &&
                        !r.requiresCraftMaster) { rec = &r; break; }
                std::snprintf(m, sizeof(m), "у станка «%s» есть рецепт без инструмента", st.what);
                check(rec != nullptr, m);
                if (!rec) continue;
                inv->clearAll();
                for (const auto& in : rec->inputs) inv->addItem(in.itemId, in.count);

                player::ScreenAction a;
                a.kind = player::ScreenActionKind::Craft;
                a.recipe = rec->id;
                a.item = (u16)st.type;
                const player::ScreenOutcome o = player::perform({ rig.reg, rig.wd }, rig.pl, a);
                const glm::vec3 want = st.block != world::AIR
                    ? glm::vec3(st.cell) + glm::vec3(0.5f)
                    : feet + glm::vec3(0.f, 1.f, 0.f);
                ev.uiClick();
                rig.sys.showOutcome(rig.pl, o);
                std::snprintf(m, sizeof(m), "%s: сделано, станок %u, место (%.1f %.1f %.1f), звук %u",
                              st.what, (unsigned)o.station, (double)o.at.x, (double)o.at.y,
                              (double)o.at.z, (unsigned)ev.lastSound());
                check((crafting::CraftStatus)o.result == crafting::CraftStatus::Ok &&
                          o.station == st.block && glm::distance(o.at, want) < 1e-3f &&
                          ev.lastSound() == st.sound, m);
            }

            // ---- Руками — то, что делают: тешут, жарят, вяжут ----
            //
            // Прежде у всех пятнадцати рецептов без станка звучал стук
            // кремня и обвязка, а у починки кожи и дерева — брусок по
            // лезвию (проверяющий #191).
            struct Hand { const char* recipe; audio::SoundId sound; };
            const Hand HANDS[] = {
                { "Flint Hatchet", audio::SOUND_CRAFT_HAND },
                { "Wooden Shovel", audio::SOUND_CRAFT_HEW },
                { "Cooked Meat",   audio::SOUND_CRAFT_ROAST },
                { "Twine",         audio::SOUND_CRAFT_BIND },
            };
            for (const Hand& h : HANDS) {
                const crafting::Recipe* rec = nullptr;
                for (const crafting::Recipe& r : crafting::recipes().all())
                    if (r.name && std::strcmp(r.name, h.recipe) == 0) rec = &r;
                if (!rec) { check(false, h.recipe); continue; }
                inv->clearAll();
                for (const auto& in : rec->inputs) inv->addItem(in.itemId, in.count);
                // Тешут топором: кремнёвый — при себе.
                if (rec->tool != world::Tool::None) inv->addItem(items::ITEM_FLINT_HATCHET, 1);
                player::ScreenAction a;
                a.kind = player::ScreenActionKind::Craft;
                a.recipe = rec->id;
                const player::ScreenOutcome o = player::perform({ rig.reg, rig.wd }, rig.pl, a);
                ev.uiClick();
                rig.sys.showOutcome(rig.pl, o);
                std::snprintf(m, sizeof(m), "руками «%s»: сделано %d, звук %u, ждали %u", h.recipe,
                              (crafting::CraftStatus)o.result == crafting::CraftStatus::Ok,
                              (unsigned)ev.lastSound(), (unsigned)h.sound);
                check((crafting::CraftStatus)o.result == crafting::CraftStatus::Ok &&
                          ev.lastSound() == h.sound, m);
            }
            // Починка — по тому, чем латают: кожу шьют, дерево строгают,
            // кремень оббивают; у верстака — от верстака.
            struct Mend { u16 item; u16 with; crafting::StationType at; audio::SoundId sound; const char* what; };
            const Mend MENDS[] = {
                { items::ITEM_LEATHER_CAP,   items::ITEM_LEATHER, crafting::StationType::Workbench,
                  audio::SOUND_REPAIR_STITCH, "кожаная шапка — шьют" },
                { items::ITEM_HUNTING_BOW,   items::ITEM_WOOD,    crafting::StationType::Workbench,
                  audio::SOUND_REPAIR_PLANE,  "лук — строгают" },
                { items::ITEM_FLINT_HATCHET, items::ITEM_FLINT,   crafting::StationType::None,
                  audio::SOUND_CRAFT_HAND,    "кремнёвый топорик — оббивают" },
            };
            for (const Mend& md : MENDS) {
                inv->clearAll();
                items::ItemStack worn;
                worn.itemId = md.item;
                worn.count = 1;
                worn.wear = 30;
                inv->putStack(items::INV_MAIN_OFFSET, worn);
                inv->addItem(md.with, 20);
                player::ScreenAction fx;
                fx.kind = player::ScreenActionKind::Repair;
                fx.dst = (i32)items::INV_MAIN_OFFSET;
                fx.item = (u16)md.at;
                const player::ScreenOutcome mo = player::perform({ rig.reg, rig.wd }, rig.pl, fx);
                ev.uiClick();
                rig.sys.showOutcome(rig.pl, mo);
                std::snprintf(m, sizeof(m), "починка: %s — починено %d, звук %u", md.what,
                              (crafting::CraftStatus)mo.result == crafting::CraftStatus::Ok,
                              (unsigned)ev.lastSound());
                check((crafting::CraftStatus)mo.result == crafting::CraftStatus::Ok &&
                          ev.lastSound() == md.sound, m);
            }

            // ---- Починка у наковальни: свой звук, от наковальни ----
            inv->clearAll();
            items::ItemStack sw;
            sw.itemId = items::ITEM_IRON_SWORD;
            sw.count = 1;
            sw.wear = 40;
            inv->putStack(items::INV_MAIN_OFFSET, sw);
            inv->addItem(items::ITEM_IRON_INGOT, 5);
            player::ScreenAction fix;
            fix.kind = player::ScreenActionKind::Repair;
            fix.dst = (i32)items::INV_MAIN_OFFSET;
            fix.item = (u16)crafting::StationType::Anvil;
            const player::ScreenOutcome fo = player::perform({ rig.reg, rig.wd }, rig.pl, fix);
            ev.uiClick();
            rig.sys.showOutcome(rig.pl, fo);
            check((crafting::CraftStatus)fo.result == crafting::CraftStatus::Ok &&
                      glm::distance(fo.at, glm::vec3(8.5f, (f32)F + 0.5f, 10.5f)) < 1e-3f &&
                      ev.lastSound() == audio::SOUND_REPAIR,
                  "починка у наковальни — свой звук, от наковальни");

            // ---- Зачарование: от алтаря ----
            rig.wd.setVoxel(8, F, 6, world::ENCHANT_ALTAR);
            player::ScreenAction en;
            en.kind = player::ScreenActionKind::Enchant;
            const player::ScreenOutcome eo = player::perform({ rig.reg, rig.wd }, rig.pl, en);
            check(glm::distance(eo.at, glm::vec3(8.5f, (f32)F + 0.5f, 6.5f)) < 1e-3f,
                  "зачарование звучит от алтаря");

            // ---- Еда и питьё ----
            struct Use { u16 item; audio::SoundId sound; const char* what; };
            const Use USES[] = { { items::ITEM_BREAD, audio::SOUND_EAT, "хлеб съеден — укус и жевание" },
                                 { items::ITEM_POTION_HEALTH_SMALL, audio::SOUND_DRINK,
                                   "зелье выпито — глотки" } };
            for (const Use& u : USES) {
                // Сытому и здоровому есть и пить незачем: ранен.
                if (auto* h = rig.reg.get<ecs::Health>(rig.pl.entity())) h->current = h->max * 0.3f;
                inv->clearAll();
                inv->at(items::INV_MAIN_OFFSET) = items::ItemStack{ u.item, 1, {} };
                player::ScreenAction use;
                use.kind = player::ScreenActionKind::UseItem;
                use.slot = items::INV_MAIN_OFFSET;
                ev.uiClick();
                const player::ScreenOutcome uo = player::perform({ rig.reg, rig.wd }, rig.pl, use);
                rig.sys.showOutcome(rig.pl, uo);
                check((items::UseResult)uo.result == items::UseResult::Consumed &&
                          ev.lastSound() == u.sound, u.what);
                // Кнопка «Предмет» (main.cpp, PRESS_USE_ITEM) идёт мимо
                // экрана — прямо в Player::useItem: звук там же.
                if (auto* h = rig.reg.get<ecs::Health>(rig.pl.entity())) h->current = h->max * 0.3f;
                inv->at(items::INV_HOTBAR_OFFSET) = items::ItemStack{ u.item, 1, {} };
                ev.uiClick();
                const items::UseResult hr = rig.pl.useItem(rig.wd, items::INV_HOTBAR_OFFSET);
                check(hr == items::UseResult::Consumed && ev.lastSound() == u.sound,
                      "и кнопкой «Предмет» с пояса — тот же звук");
            }

            // ---- Кузнец — переносная наковальня: звук от него ----
            rig.wd.setVoxel(8, F, 10, world::AIR);
            const ecs::Entity smith = npc::spawnNpc(rig.wd, rig.reg, npc::NPC_BLACKSMITH,
                                                    glm::vec3(10.5f, (f32)F, 10.5f), 0x5A17ull);
            const auto* smithTf = smith.valid() ? rig.reg.get<ecs::Transform>(smith) : nullptr;
            const crafting::Recipe* forge = nullptr;
            for (const crafting::Recipe& r : crafting::recipes().all())
                if (r.station == crafting::StationType::Anvil && r.tool == world::Tool::None &&
                    !r.requiresCraftMaster) { forge = &r; break; }
            check(smithTf != nullptr && forge != nullptr, "кузнец рядом, рецепт наковальни есть");
            if (smithTf && forge) {
                inv->clearAll();
                for (const auto& in : forge->inputs) inv->addItem(in.itemId, in.count);
                player::ScreenAction a;
                a.kind = player::ScreenActionKind::Craft;
                a.recipe = forge->id;
                a.item = (u16)crafting::StationType::Anvil;
                const player::ScreenOutcome so = player::perform({ rig.reg, rig.wd }, rig.pl, a);
                ev.uiClick();
                rig.sys.showOutcome(rig.pl, so);
                check((crafting::CraftStatus)so.result == crafting::CraftStatus::Ok &&
                          glm::distance(so.at, smithTf->position + glm::vec3(0.f, 1.f, 0.f)) < 1e-3f &&
                          ev.lastSound() == audio::SOUND_CRAFT_ANVIL,
                      "у кузнеца без наковальни — звук наковальни, от кузнеца");

                // ---- Сделка: монеты отсчитывают у торговца ----
                // Торговец — по устойчивому номеру; товара у кузнеца
                // нет, и сделки не будет, но место итог называет.
                player::ScreenAction buy;
                buy.kind = player::ScreenActionKind::TradeBuy;
                buy.item = items::ITEM_BREAD;
                buy.count = 1;
                buy.target = rig.reg.stableId(smith);
                const player::ScreenOutcome bo = player::perform({ rig.reg, rig.wd }, rig.pl, buy);
                check(glm::distance(bo.at, smithTf->position + glm::vec3(0.f, 1.f, 0.f)) < 1e-3f,
                      "сделка звучит у торговца, а не у покупателя");
            }
        }
    }
    jobs::gJobs.stop();

    // ---- Звук удачной сделки и зачарования — по итогу ----
    {
        UiRig rig(2400, 1080, 420);
        player::ScreenOutcome o;
        o.kind = player::ScreenActionKind::TradeBuy;
        o.result = (i32)trade::TradeResult::Ok;
        ev.uiClick();
        rig.sys.showOutcome(rig.pl, o);
        check(ev.lastSound() == audio::SOUND_TRADE, "сделка — отсчитанные монеты, а не подбор монеты");
        o.kind = player::ScreenActionKind::Enchant;
        o.result = (i32)world::EnchantResult::Ok;
        ev.uiClick();
        rig.sys.showOutcome(rig.pl, o);
        check(ev.lastSound() == audio::SOUND_ENCHANT, "зачарование — свой звук");

        // Книга: открытая и перелистнутая шелестит страницей.
        ev.uiClick();
        rig.sys.openBook(books::BOOK_RECIPES);
        check(ev.lastSound() == audio::SOUND_PAGE, "открытая книга шелестит");
        ev.uiClick();
        rig.tap([&] { return rig.sys.bookLayout().next; });
        check(rig.sys.bookSpread() == 1 && ev.lastSound() == audio::SOUND_PAGE,
              "перелистнутая — тоже");
    }

    // Сорванное растение звучит своим, из места, где росло (сеанс мира:
    // такт отдаёт сорванное отчётом — game::Cue::Kind::Gather, — а
    // проигрывает его world::playCue, world/cues.cpp).
    const std::string mainSrc = readSource("app/src/main/cpp/src/game/world_session.cpp");
    const std::string cueSrc = readSource("app/src/main/cpp/src/world/cues.cpp");
    const usize gatherCue = cueSrc.find("case Cue::Kind::Gather:");
    check(mainSrc.find("cues.push_back({ Cue::Kind::Gather, world::LEAVES") != std::string::npos &&
              gatherCue != std::string::npos &&
              cueSrc.find("audio::events().gather(c.at);", gatherCue) != std::string::npos &&
              mainSrc.find("audio::events().blockBreak(world::LEAVES") == std::string::npos &&
              cueSrc.find("audio::events().blockBreak(world::LEAVES") == std::string::npos,
          "сорванное растение — шорох и надлом стебля, а не разбитый блок");

    audio::events().setEngine(nullptr);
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

// ------------------------------------------------------------
// Музыка по месту (аудит связности): в доме под соломенной крышей
// играла музыка подземелья — «под землёй» было любым перекрытием над
// головой; а боем считалась любая погоня, и ступенчатое «враги рядом»
// не звучало никогда.
// ------------------------------------------------------------
void testMusicPlaceFromWorld() {
    group("музыка: дом — не подземелье, бой — когда бьют");
    world::blocks();
    jobs::gJobs.start(2);
    {
        world::ChunkManager world(0x40F5, 2);
        bool ready = false;
        for (int i = 0; i < 600 * SLOW_BUILD && !ready; ++i) {
            world.update({ 8.f, 70.f, 8.f });
            ready = world.isReadyAt(8, 8) && world.pendingJobs() == 0;
            if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        check(ready, "мир построен");
        if (ready) {
            const i32 s = world.generator().surfaceHeight(8, 8);
            // Под открытым небом — не под землёй.
            // Столб над точкой — пустой до потолка мира: дом деревни или
            // крона над ним решали бы за проверку.
            for (i32 y = s + 1; y < world::CHUNK_SIZE_Y; ++y) world.setVoxel(8, y, 8, world::AIR);
            const glm::vec3 feet{ 8.5f, (f32)(s + 1), 8.5f };
            const bool open = world.underground(feet);
            // Соломенная крыша над головой — дом, не подземелье.
            world.setVoxel(8, s + 4, 8, world::THATCH);
            const bool house = world.underground(feet);
            const bool roof = world.roofed(feet);
            // Яма в пять блоков под поверхностью: без свода — карьер, не
            // подземелье; со сводом — подземелье.
            world.setVoxel(8, s + 4, 8, world::AIR);
            for (i32 y = s - 5; y <= s; ++y) world.setVoxel(8, y, 8, world::AIR);
            const glm::vec3 bottom{ 8.5f, (f32)(s - 5), 8.5f };
            const bool quarry = world.underground(bottom);
            world.setVoxel(8, s, 8, world::STONE);
            const bool pit = world.underground(bottom);
            check(!open && !house && roof && !quarry && pit,
                  "небо — нет, соломенная крыша над поверхностью — нет (но крыша есть), "
                  "открытая яма — нет, свод ниже поверхности — да");
        }
    }
    jobs::gJobs.stop();
    const std::string src = readSource("app/src/main/cpp/src/main.cpp");
    check(src.find("session_->world->underground(pos) || (session_->world->roofed(pos) && "
                     "session_->world->insideHallBuilding(pos))") !=
              std::string::npos,
          "музыка: подземелье — под землёй или под крышей дерева-подземелья и замка; "
          "под другой крышей (дом, башня, навес) — нет");
    // Дерево-подземелье и замок по сетке построек: внутри — да, за их
    // краем — нет (у деревни своей ячейки их не бывает, и проверка у
    // колодца ничего бы не сказала — проверяющий PR #198).
    {
        world::ChunkManager wd(0x7AEE, 1);
        const auto& gen = wd.generator();
        bool tree = false, castle = false, outside = true, edges = true;
        u32 trees = 0, castles = 0, across = 0, branch = 0;
        auto at = [](const glm::ivec3& c, i32 dx, i32 dz) {
            return glm::vec3(c) + glm::vec3((f32)dx + 0.5f, 0.f, (f32)dz + 0.5f);
        };
        auto cell = [](f32 v) { return (i32)std::floor(v / (f32)world::SUPER_CHUNK_BLOCKS); };
        // Внутри у самого края — со всех четырёх сторон. Сейчас края в
        // соседнюю ячейку сетки не уходят (середина дерева — 32…95 блоков
        // от начала ячейки, замка — 32…225): соседей insideHallBuilding
        // смотрит на случай, если раскладка сдвинет постройку к краю, и
        // `across` это лишь показывает.
        auto rim = [&](const glm::ivec3& c, i32 r) {
            for (const glm::ivec2 d : { glm::ivec2(r, 0), glm::ivec2(-r, 0), glm::ivec2(0, r), glm::ivec2(0, -r) }) {
                const glm::vec3 p = at(c, d.x, d.y);
                across += cell(p.x) != cell((f32)c.x) || cell(p.z) != cell((f32)c.z);
                edges = edges && wd.insideHallBuilding(p);
            }
        };
        for (i32 sz = -12; sz <= 12; ++sz)
            for (i32 sx = -12; sx <= 12; ++sx) {
                if (const world::DungeonSite t = world::treeDungeonAt(sx, sz, wd.seed(), &gen); t.exists) {
                    // Дерево — по кругу ствола на высоте ног: у стены
                    // изнутри — зал, шаг за кору — нет. Под ветвью-пандусом
                    // снаружи ствола квадрат 12 от оси давал зал (проверяющий
                    // PR #198), круг — нет: `branch` — сколько таких точек.
                    ++trees;
                    const world::TreeDungeonLayout lay = world::treeDungeonLayout(t.seed);
                    tree = tree || wd.insideHallBuilding(at(t.center, 0, 0));
                    for (const glm::ivec2 d : { glm::ivec2(1, 0), glm::ivec2(-1, 0), glm::ivec2(0, 1), glm::ivec2(0, -1) }) {
                        const f32 ang = std::atan2((f32)d.y, (f32)d.x);
                        const i32 r = (i32)std::floor(world::treeTrunkRadius(t.seed, lay.hallDy, ang));
                        edges = edges && wd.insideHallBuilding(at(t.center, d.x * (r - 1), d.y * (r - 1)));
                        outside = outside && !wd.insideHallBuilding(at(t.center, d.x * (r + 2), d.y * (r + 2)));
                    }
                    if (lay.rampFrom != lay.rampTo) {
                        const i32 dy = (lay.rampFrom + lay.rampTo) / 2;
                        const f32 ang = (lay.rampAngleFrom + lay.rampAngleTo) * 0.5f;
                        const f32 rr = world::treeTrunkRadius(t.seed, dy, ang) + 2.f;
                        const i32 dx = (i32)std::lround(std::cos(ang) * rr), dz = (i32)std::lround(std::sin(ang) * rr);
                        glm::vec3 p = at(t.center, dx, dz);
                        p.y += (f32)(dy - lay.hallDy);
                        const bool square = std::abs(dx) <= 12 && std::abs(dz) <= 12;
                        const bool in = wd.insideHallBuilding(p);
                        outside = outside && !in;
                        branch += square && !in;
                    }
                }
                if (const world::CastleSite c = world::castleAt(sx, sz, wd.seed(), &gen); c.exists) {
                    ++castles;
                    castle = castle || wd.insideHallBuilding(at(c.center, 0, 0));
                    rim(c.center, world::CASTLE_HALF);
                    outside = outside && !wd.insideHallBuilding(at(c.center, world::CASTLE_HALF + 1, 0));
                }
            }
        char m[384];
        std::snprintf(m, sizeof(m), "внутри дерева-подземелья (%u) и замка (%u) — «зал», у края изнутри — "
                      "тоже (точек края в соседней ячейке: %u), за краем и под ветвью снаружи ствола "
                      "— нет (под ветвью в квадрате 12 от оси: %u)", trees, castles, across, branch);
        check(tree && castle && edges && outside && branch > 0, m);
    }
    check(src.find("musicCtx.inCombat = cachedAttacking_ > 0;") != std::string::npos,
          "бой для музыки — когда бьют, погоня — ступенчатое «враги рядом»");
}

// ------------------------------------------------------------
// Шаг — один вариант, а не четыре подряд (аудит AA-готовности, AUDIO-001).
//
// Банк хранит четыре варианта шага встык, а движок играл буфер целиком:
// на каждый шаг звучали четыре удара пятки, всегда с первого варианта.
// Теперь голос играет одну часть звука (Sound::parts), и вариант — по
// номеру шага источника: общий счётчик давал шагам тарана между двумя
// шагами игрока тот же вариант (проверяющий 1 ноября 2026).
// ------------------------------------------------------------
void testFootstepIsOneStep() {
    group("звук: шаг — один вариант, а не четыре подряд");
    world::blocks();
    audio::SoundRegistry::instance().init(48000);
    const audio::Sound& s = audio::SoundRegistry::instance().get(audio::SOUND_FOOTSTEP_STONE);
    check(s.valid() && s.parts == 4 && s.frames % 4 == 0, "у шага четыре равных варианта встык");
    if (!s.valid() || s.parts == 0) return;
    const u32 part = s.frames / s.parts;
    char m[200];

    // Голос шага живёт одну часть, а не весь буфер.
    {
        audio::AudioEngine eng;
        eng.setMasterVolume(1.f);
        eng.setSfxVolume(1.f);
        eng.play3D(audio::SOUND_FOOTSTEP_STONE, glm::vec3(0.f), 1.f, false, 2);
        eng.update(0.01f, {});
        std::vector<f32> buf((usize)part * 2, 0.f);
        eng.mixInto(buf.data(), part * 9 / 10);
        const u32 during = eng.activeVoiceCount();
        eng.mixInto(buf.data(), part * 2 / 10);
        std::snprintf(m, sizeof(m), "голос шага: на 0,9 части жив (%u), на 1,1 — ушёл (%u)", during,
                      eng.activeVoiceCount());
        check(during == 1 && eng.activeVoiceCount() == 0, m);
    }

    // Вариант — по номеру шага источника (AUDIO-001): два шага одного
    // источника подряд — разные, и чужой шаг между ними (таран рядом с
    // игроком) этого не меняет; тот же номер — тот же вариант.
    {
        // Шаг с номером `step` — в свой движок, и что прозвучало за часть.
        auto stepSound = [&](u32 step) {
            audio::AudioEngine e;
            e.setMasterVolume(1.f);
            e.setSfxVolume(1.f);
            audio::AudioEvents ev;
            ev.setEngine(&e);
            ev.footstep(world::STONE, glm::vec3(0.f), step);
            std::vector<f32> out((usize)part * 2, 0.f);
            e.update(0.01f, {});
            e.mixInto(out.data(), part);
            return out;
        };
        auto differ = [](const std::vector<f32>& a, const std::vector<f32>& b, f64& energy) {
            f64 diff = 0.0;
            energy = 0.0;
            for (usize i = 0; i < a.size(); ++i) {
                diff += std::fabs((f64)a[i] - (f64)b[i]);
                energy += std::fabs((f64)a[i]);
            }
            return diff;
        };
        const std::vector<f32> first = stepSound(7);
        (void)stepSound(3);                  // чужой шаг между
        const std::vector<f32> second = stepSound(8);
        f64 energy = 0.0;
        const f64 diff = differ(first, second, energy);
        std::snprintf(m, sizeof(m), "два шага одного источника подряд, чужой между ними, — по-разному: "
                      "разница %.1f при громкости %.1f", diff, energy);
        check(energy > 0.0 && diff > energy * 0.1, m);
        f64 e2 = 0.0;
        check(differ(first, stepSound(7), e2) == 0.0 && e2 > 0.0, "тот же номер шага — тот же вариант");
    }
}
