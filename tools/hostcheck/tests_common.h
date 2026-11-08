// ============================================================
// tools/hostcheck/tests_common.h — общее для проверок Galdhold:
// заголовки игры и помощники, которыми пользуются проверки
// нескольких систем. Проверки — в tests_<система>.cpp, порядок
// запуска — в tests_main.cpp.
// ============================================================
#pragma once
#include "core/job_system.h"
#include "core/crashlog.h"
#include "audio/audio_engine.h"
#include "audio/sound_registry.h"
#include "audio/music.h"
#include "audio/audio_events.h"
#include "save/save_inventory.h"
#include "save/world_delta.h"
#include "items/item_def.h"
#include "items/item_pickup.h"
#include "items/inventory.h"
#include "items/currency.h"
#include "items/throwable.h"
#include "combat/components.h"
#include "combat/projectile.h"
#include "combat/combat_controller.h"
#include "combat/spells.h"
#include "world/fire.h"
#include "physics/impact.h"
#include "items/item_models.h"
#include "items/tools.h"
#include "items/gathering.h"
#include "render/block_outline.h"
#include "render/voxel_model.h"
#include "render/voxel_model_renderer.h"
#include "render/shadow_map.h"
#include "render/flora_models.h"
#include "render/flora_batch.h"
#include "render/flora_pipeline.h"
#include "render/item_renderer.h"
#include "ui/ui_atlas.h"
#include "ui/game_atlas.h"
#include "trade/trade.h"
#include "ecs/components.h"
#include "npc/dialogue.h"
#include "npc/npc_ai.h"
#include "npc/routine.h"
#include "save/save_player.h"
#include "save/save_npc.h"
#include "progression/skill_tree.h"
#include "progression/progression.h"
#include "progression/resource_regen.h"
#include "progression/abilities.h"
#include "controls/desktop_controls.h"
#include "crafting/crafting.h"
#include "crafting/recipe.h"
#include "items/item_use.h"
#include "items/loot_table.h"
#include "combat/resonance.h"
#include "combat/swing.h"
#include "combat/guard.h"
#include "combat/weapon.h"
#include "factions/faction.h"
#include "quests/quest.h"
#include "quests/quest_generator.h"
#include "quests/story.h"
#include "quests/quest_def.h"
#include "quests/errands.h"
#include "combat/status_effects.h"
#include "combat/focus.h"
#include "combat/hurt_marks.h"
#include "combat/damage.h"
#include "mobs/mob_def.h"
#include "mobs/mob_ai.h"
#include "mobs/spawner.h"
#include "world/hazards.h"
#include "world/spawn.h"
#include "world/start_marker.h"
#include "world/weather.h"
#include "world/precipitation.h"
#include "world/particles.h"
#include "world/enchant_altar.h"
#include "render/projectile_renderer.h"
#include "world/world_spec.h"
#include "save/save_export.h"
#include "save/world_catalog.h"
#include "core/shared_dir.h"
#include "ui/text_entry.h"
#include "ui/font_data.h"
#include "world/biome.h"
#include "world/features.h"
#include "world/interiors.h"
#include "world/building_plan.h"
#include "world/slice.h"
#include "world/gen_layers.h"
#include "world/flora.h"
#include "world/village_deeds.h"
#include "core/memory.h"
#include "ecs/registry.h"
#include "save/save_format.h"
#include "world/block_types.h"
#include "world/prop_catalog.h"
#include "content/content.h"
#include "world/chunk.h"
#include "world/chunk_manager.h"
#include "render/mesh_builder.h"
#include "render/voxel_pipeline.h"
#include "render/chunk_renderer.h"
#include "core/clipboard.h"
#include "core/file_io.h"
#include "debug/debug_report.h"
#include "platform/android/android_file_picker.h"
#include "platform/android/android_input.h"
#include "platform/headless/headless_runner.h"
#include "core/fixed_step.h"
#include "ecs/interpolation.h"
#include "ecs/stable_id.h"
#include "sim/command_queue.h"
#include "sim/participants.h"
#include "data/toml.h"
#include "platform/dir_assets.h"
#include "player/player_command.h"
#include "player/screen_action.h"
#include "content/stable_kinds.h"
#include "config/settings.h"
#include "render/camera.h"
#include "render/lights.h"
#include "render/mob_renderer.h"
#include "render/entity_layer.h"
#include "render/frame_budget.h"
#include "render/shadow_cascades.h"
#include "render/graphics_ubo.h"
#include "render/composite.h"
#include "vk/vk_scene_target.h"
#include "core/frame_pacer.h"
#include "render/npc_renderer.h"
#include "render/creature_models.h"
#include "entity/part_models.h"
#include "physics/character_controller.h"
#include "physics/creature_motion.h"
#include "input/touch.h"
#include <android/input.h>
#include "vk/vk_buffer.h"
#include "vk/vk_texture.h"
#include "world/noise.h"
#include "world/terrain.h"
#include "world/day_cycle.h"
#include "mobs/mob_ai.h"
#include "mobs/mob_def.h"
#include "save/save_manager.h"
#include "ui/ui_context.h"
#include "ui/slider.h"
#include "world/features.h"
#include "world/interiors.h"
#include "world/ai/pathfinding.h"
#include "core/job_system.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <map>
#include <memory>
#include <set>
#include <deque>
#include <tuple>
#include <dirent.h>
#include <sys/stat.h>
#include "ui/hud_layout.h"
#include "config/localization.h"
#include "core/orientation.h"
#include "entity/locomotion.h"
#include "entity/mob_rigs.h"
#include "entity/humanoid_rig.h"
#include "entity/showcase.h"
#include "npc/npc_rig.h"
#include "npc/npc_spawner.h"
#include "settlement/settlement.h"
#include "settlement/memory.h"
#include "player/player_rig.h"
#include "player/gesture.h"
#include "player/player.h"
#include "entity/rig.h"
#include "entity/creature_info.h"
#include "ui/ui_theme.h"
#include "ui/ui_atlas.h"
#include "ui/game_atlas.h"
#include "ui/font_data.h"
#include "ui/ui_system.h"
#include "ui/control_icons.h"
#include "ui/preview_atlas.h"
#include "input/touch_layout.h"
#include "render/iso_projection.h"
#include "render/iso_png.h"
#include "render/iso_save.h"
#include "render/iso_snapshot.h"
#include "save/zlib_util.h"
#include "present/presentation.h"
#include "present/scene.h"
#include "present/script.h"
#include <string>
#include <vector>
#include <thread>
#include <chrono>
#include <limits>

// Каркас: group, check, итог и readSource — общий с проверками движка.
#include "check.h"


// UiSystem — ядро в ui/ui_system.cpp и экраны в ui_system_<экран>.cpp.
// Проверки по тексту ищут в нём функции экранов, не зная, в каком они
// файле: исходник целиком — одной строкой, ядро первым, экраны по
// имени файла.
inline std::vector<std::string> uiSystemFiles() {
    const std::string dir = "app/src/main/cpp/src/ui";
    std::vector<std::string> out;
    if (DIR* d = opendir(dir.c_str())) {
        while (dirent* e = readdir(d)) {
            const std::string n = e->d_name;
            if (n.rfind("ui_system_", 0) == 0 && n.size() > 4 &&
                n.compare(n.size() - 4, 4, ".cpp") == 0)
                out.push_back(dir + "/" + n);
        }
        closedir(d);
    }
    std::sort(out.begin(), out.end());
    out.insert(out.begin(), dir + "/ui_system.cpp");
    return out;
}

inline std::string readUiSystemSource() {
    std::string out;
    for (const std::string& f : uiSystemFiles()) out += readSource(f.c_str());
    return out;
}

namespace {


/// Касание сырым MotionEvent Android — тем же переводом, что у
/// платформы (platform::androidTouch), и в движковый TouchInput.
bool touchRaw(input::TouchInput& t, i32 action, i32 idx, i32 id,
              f32 x, f32 y, f32 at) {
    platform::TouchEvent e;
    if (!platform::androidTouch(action, idx, id, x, y, at, e)) return false;
    return t.onTouch(e);
}

// ------------------------------------------------------------
// Жадное меширование
// ------------------------------------------------------------
void fillFlat(world::Chunk& c, i32 height, u16 block) {
    for (i32 x = 0; x < world::CHUNK_SIZE; ++x)
        for (i32 z = 0; z < world::CHUNK_SIZE; ++z)
            for (i32 y = 0; y < height; ++y)
                c.draft()[world::chunkIndex(x, y, z)] = block;
}

} // namespace

/// Русский — на время проверки, после неё — прежний язык. Проверка, что
/// ждёт русских слов (config::tr), включает его сама: иначе она зелёная
/// только после тех, кто включил его раньше по порядку, а дальше
/// проверки ждут английский по умолчанию (бой ждал «Wolf», а получал
/// «Волк»).
struct RussianForTest {
    config::Language was = config::L().language();
    RussianForTest() { config::L().setLanguage(config::Language::Russian); }
    ~RussianForTest() { config::L().setLanguage(was); }
};

/// Одни ли воксели у двух чанков — из черновика или из слоёв (Chunk::copyVoxels).
inline bool sameVoxels(const world::Chunk& a, const world::Chunk& b) {
    std::vector<u16> va((usize)world::CHUNK_VOL), vb((usize)world::CHUNK_VOL);
    a.copyVoxels(va.data());
    b.copyVoxels(vb.data());
    return va == vb;
}

/// Следующий такт симуляции. Спавнер тварей и ИИ решают по ключу, в
/// котором есть такт (sim/keyed_random.h): проверка, зовущая их подряд
/// без такта, получала бы одно и то же решение — как мир, в котором
/// стоит время. В игре такт идёт сам (simTick).
inline ecs::Registry& nextTick(ecs::Registry& r) {
    ++r.sim().tick;
    return r;
}

/// Все .cpp и .h дерева исходников, кроме перечисленных.
///
/// Нужно там, где вопрос звучит «а ЗОВЁТ ли это хоть кто-нибудь».
/// Список файлов вручную для такого вопроса не годится: дыру как раз
/// и создаёт файл, который забыли внести в список.
inline void collectSources(const std::string& dir,
                           const std::set<std::string>& skipNames,
                           std::string& out)
{
    DIR* d = ::opendir(dir.c_str());
    if (!d) return;
    while (struct dirent* e = ::readdir(d)) {
        const std::string name = e->d_name;
        if (name == "." || name == "..") continue;
        const std::string full = dir + "/" + name;
        DIR* sub = ::opendir(full.c_str());
        if (sub) { ::closedir(sub); collectSources(full, skipNames, out); continue; }
        const usize dot = name.rfind('.');
        if (dot == std::string::npos) continue;
        const std::string ext = name.substr(dot);
        if (ext != ".cpp" && ext != ".h") continue;
        if (skipNames.count(name)) continue;
        out += readSource(full.c_str());
        out += "\n";
    }
    ::closedir(d);
}

/// Убирает строчные комментарии: в них слова «pow» и «smoothstep»
/// встречаются как раз там, где объясняется, почему их там нет.
/// Строка без ведущих и хвостовых пробелов.
inline std::string trimmed(const std::string& t) {
    const usize b = t.find_first_not_of(" \t\r");
    if (b == std::string::npos) return std::string();
    const usize e = t.find_last_not_of(" \t\r");
    return t.substr(b, e - b + 1);
}

/// Разбивает текст на строки.
inline std::vector<std::string> splitLines(const std::string& s) {
    std::vector<std::string> out;
    usize b = 0;
    while (b <= s.size()) {
        const usize e = s.find('\n', b);
        if (e == std::string::npos) { out.push_back(s.substr(b)); break; }
        out.push_back(s.substr(b, e - b));
        b = e + 1;
    }
    return out;
}

inline std::string stripComments(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (usize i = 0; i < s.size(); ) {
        if (s[i] == '/' && i + 1 < s.size() && s[i + 1] == '/') {
            while (i < s.size() && s[i] != '\n') ++i;
        } else {
            out.push_back(s[i]);
            ++i;
        }
    }
    return out;
}

namespace {

// ------------------------------------------------------------
// Журнал и ассортимент прокручиваются, а не обрываются.
//
// Строк в журнале помещается мало: на 1280x720 — ДВЕ, на 2400x1080 —
// три. Всё, что дальше, не рисовалось вовсе: игрок с пятью заданиями
// видел два и до остальных добраться не мог. У торговца то же
// самое, только грубее — `if (shown >= 24) break`, число с потолка.
//
// `questScroll` и `tradeScroll` при этом существовали, тикались
// каждый кадр и не получали ни содержимого, ни жеста: `maxOffset` у
// них был вечный ноль. Пятый случай «написано и не вызывается» в
// этом проекте.
// ------------------------------------------------------------

// Склад для проверок торговли: деревня первого подходящего супер-чанка
// в поселениях, которые кладутся службой в реестр (trade::marketOf).
// Живёт до конца проверок: прилавок ссылается на неё номером.

settlement::Settlement* testMarket(ecs::Registry& reg) {
    constexpr u64 SEED = 0x71A6E;
    static std::vector<std::unique_ptr<settlement::Settlements>> keep;
    static std::unique_ptr<world::TerrainGenerator> gen;
    world::blocks();
    items::items();
    npc::npcRegistry();
    if (!gen) gen = std::make_unique<world::TerrainGenerator>(SEED);
    auto* all = reg.service<settlement::Settlements>();
    if (!all) {
        keep.push_back(std::make_unique<settlement::Settlements>());
        all = keep.back().get();
        reg.setService(all);
    }
    for (i32 r = 0; r < 12; ++r)
        for (i32 a = -r; a <= r; ++a)
            for (i32 b = -r; b <= r; ++b) {
                if (std::max(std::abs(a), std::abs(b)) != r) continue;
                if (settlement::Settlement* t = all->at(*gen, a, b, SEED)) return t;
            }
    return nullptr;
}

/// Сколько штук предмета продаётся со склада: ровно n сверх того, что
/// деревня держит для себя.
void offerOnMarket(settlement::Settlement& s, u16 itemId, u32 n) {
    s.take(itemId, s.stockOf(itemId));
    s.put(itemId, trade::kept(s, itemId) + n);
}

} // namespace

// ------------------------------------------------------------
// Первые минуты: игроку есть что делать.
//
// Измерено до правки: новый игрок начинает с ПУСТЫМИ РУКАМИ, со ста
// золотыми и БЕЗ ЕДИНОГО ЗАДАНИЯ. Строка текущей цели на HUD есть —
// и ей нечего показать. Сюжет при этом написан целиком, но его
// первая глава выдаётся ТОЛЬКО через разговор с раздатчиком
// заданий, а узнать, что надо искать людей, игроку было неоткуда.
//
// Глава 0 на роль первой цели не годится: она ищет деревню «кроме
// той, в которой стоим», то есть рассчитана на игрока, уже
// пришедшего к людям.
// ------------------------------------------------------------
// Игра говорит на одном языке.
//
// Переключатель языка в настройках менял только обвязку
// интерфейса: кнопки, заголовки, уведомления. Всё, ЧЕМ игра
// разговаривает, шло мимо него — имена предметов и тварей, шаблоны
// заданий, реплики жителей, — а сюжетные главы были написаны
// по-русски прямо в исходнике. То есть на любом из двух языков
// игрок видел текст на обоих.
//
// Проверки здесь спрашивают не словарь, а сами реестры: перебрать
// список строк в исходнике легко и бесполезно — он не знает, что
// из него доезжает до экрана. Реестр знает.
// ------------------------------------------------------------

/// Есть ли в строке английское СЛОВО — за вычетом подстановок.
///
/// Слово, а не буква: одиночная латинская буква в русском тексте
/// законна и переводу не подлежит. Это названия осей («Инверсия по
/// X»), множитель («Деревоx1») и значки, нарисованные буквой, —
/// крестик закрытия, стрелки прокрутки. Требуй перевода от них —
/// и получишь кириллический омоглиф вместо значка, то есть враньё.
///
/// Два подряд — уже слово: «ON», «OFF», «IRON SWORD», «FPS».
///
/// «%d» — это латинская «d», и без вычета подстановок
/// непереведённой оказалась бы каждая строка с числом. Сами
/// подстановки сверяются отдельно.
inline bool hasLatin(const char* s) {
    if (!s) return false;
    // Римская цифра словом не считается: «Огонь III» — это
    // ступень зачарования, и в кириллицу её переводят разве что
    // омоглифом. Буквы взяты ровно те, из которых цифры и состоят;
    // английского слова из одних I, V и X не выходит.
    auto roman = [](char c) { return c == 'I' || c == 'V' || c == 'X'; };

    int run = 0, romanRun = 0;
    for (const char* p = s; *p; ++p) {
        if (*p == '%') { if (p[1]) ++p; run = romanRun = 0; continue; }
        const bool latin = (*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z');
        if (!latin) { run = romanRun = 0; continue; }
        ++run;
        if (roman(*p)) ++romanRun; else romanRun = 0;
        if (run >= 2 && romanRun != run) return true;
    }
    return false;
}

// Во сколько раз эта сборка проверок медленнее обычной — на столько же
// растут окна, которыми проверки ждут фоновые задачи мира (и
// loadUntilReady, и свои циклы проверок «i < N * SLOW_BUILD»). Под TSan
// тесты игры идут примерно в восемь раз дольше (прогон 2 ноября 2026,
// TEST-004): одна задача генерации там дольше десяти секунд. Под ASan
// и счётчиками покрытия (quick.sh --coverage, HOSTCHECK_COVERAGE) — в
// разы. Обычная сборка ждёт как прежде.
#if defined(__has_feature)
#  if __has_feature(thread_sanitizer)
#    define HOSTCHECK_SLOW 10
#  elif __has_feature(address_sanitizer)
#    define HOSTCHECK_SLOW 3
#  endif
#endif
#ifndef HOSTCHECK_SLOW
#  ifdef HOSTCHECK_COVERAGE
#    define HOSTCHECK_SLOW 4
#  else
#    define HOSTCHECK_SLOW 1
#  endif
#endif
inline constexpr int SLOW_BUILD = HOSTCHECK_SLOW;

// Довести мир до готовности в точке (x, z): ждать, пока подгрузка
// идёт, а не сколько-то по часам. Под санитайзерами и счётчиками
// покрытия (run.sh --coverage) сборка в разы медленнее, и окно «1200 ×
// 5 мс» кончалось раньше подгрузки (7 октября 2026).
// Отказ — когда подгрузка встала: две тысячи шагов подряд (10 с) не
// выполнено ни одной задачи и не сменилось число задач в пути. И общий
// потолок — 24 000 шагов (2 мин): мир, который крутит задачи и всё не
// готов, — тоже провал с именем, а не тайм-аут всего прогона. Оба окна
// — в обычной сборке; медленная ждёт в SLOW_BUILD раз дольше.
//
// `around` > 0 — готов не столбец (x, z), а весь квадрат со стороной
// 2·around вокруг `at` (VoxelWorld::isReadyAround): так ждут мир, по
// которому будут ходить тела.
inline bool loadUntilReady(world::ChunkManager& w, const glm::vec3& at, i32 x, i32 z,
                           f32 around = 0.f) {
    u64 done = jobs::gJobs.jobsDone();
    usize inFlight = w.pendingJobs();
    for (int still = 0, total = 0; still < 2000 * SLOW_BUILD && total < 24000 * SLOW_BUILD; ++total) {
        w.update(at);
        const bool here = around > 0.f ? w.isReadyAround(at.x, at.z, around) : w.isReadyAt(x, z);
        if (here && w.pendingJobs() == 0) return true;
        const u64 d = jobs::gJobs.jobsDone();
        const usize f = w.pendingJobs();
        if (d != done || f != inFlight) { done = d; inFlight = f; still = 0; }
        else ++still;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

// То же вокруг нескольких участников сразу (VoxelWorld::update по
// центрам): готовы точки под каждым и подгрузка кончилась.
inline bool loadUntilReady(world::ChunkManager& w, std::span<const glm::vec3> at) {
    u64 done = jobs::gJobs.jobsDone();
    usize inFlight = w.pendingJobs();
    for (int still = 0, total = 0; still < 2000 * SLOW_BUILD && total < 24000 * SLOW_BUILD; ++total) {
        w.update(at);
        bool here = true;
        for (const glm::vec3& c : at) here = here && w.isReadyAt((i32)c.x, (i32)c.z);
        if (here && w.pendingJobs() == 0) return true;
        const u64 d = jobs::gJobs.jobsDone();
        const usize f = w.pendingJobs();
        if (d != done || f != inFlight) { done = d; inFlight = f; still = 0; }
        else ++still;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

// Дождаться, пока задачи мира (генерация, сетки после правки) кончатся:
// ждать, пока они идут, — тем же правилом, что loadUntilReady (отказ —
// когда две тысячи шагов подряд не сделано ни одной задачи, потолок —
// 24 000 шагов; медленная сборка — в SLOW_BUILD раз дольше).
inline bool drainWorldJobs(world::ChunkManager& w) {
    u64 done = jobs::gJobs.jobsDone();
    usize inFlight = w.pendingJobs();
    for (int still = 0, total = 0; still < 2000 * SLOW_BUILD && total < 24000 * SLOW_BUILD; ++total) {
        if (w.pendingJobs() == 0) return true;
        const u64 d = jobs::gJobs.jobsDone();
        const usize f = w.pendingJobs();
        if (d != done || f != inFlight) { done = d; inFlight = f; still = 0; }
        else ++still;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

// Довести мир до готовности вокруг колодца.
//
// Ставить факел в ещё не порождённый чанк бессмысленно: генерация
// перезапишет его собой. Тот же цикл, каким это делают остальные
// проверки, работающие с деревнями.
inline bool loadAroundWell(world::ChunkManager& w,
                           const world::VillageSite& site) {
    const glm::vec3 well{ (f32)site.center.x + 0.5f,
                          (f32)site.center.y,
                          (f32)site.center.z + 0.5f };
    if (loadUntilReady(w, well, site.center.x, site.center.z)) return true;
    check(false, "чанк с колодцем так и не построился");
    return false;
}

namespace {

// ------------------------------------------------------------
// Пауза — только то, что нужно, пока игра стоит; всё остальное
// достижимо с главного экрана и из главного меню.
//
// Было девять одинаковых плиток: сумка, ремесло, атрибуты, навыки,
// журнал, репутация, сохранение, миры, настройки. Сумка, журнал и
// ремесло ушли на главный экран, миры — в главное меню. Проверяется
// не только что их нет в паузе, но и что каждый экран по-прежнему
// открывается НАСТОЯЩИМ касанием по своей новой двери: убрать пункт
// из списка легко, потерять экран — ещё легче.
// ------------------------------------------------------------


struct UiRig {
    ecs::Registry reg;
    player::Player pl;
    world::ChunkManager wd{ 0x9A05Eull, 1 };
    ui::UiSystem sys;

    /// desktop — монитор (platform::Services::desktop, К5: W5).
    UiRig(i32 w, i32 h, i32 dpi, bool desktop = false) {
        world::blocks();
        items::items();
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        sys.setDensityDpi(dpi);
        sys.setDesktop(desktop);
        sys.setScreenSize(w, h);
        sys.openMotion = false;   // проверки смотрят на экран в покое
    }
    void frame() { sys.tickUi(1.f / 60.f); sys.buildFrame(pl, wd, 60.f); }
    /// Касание в середину прямоугольника — настоящий путь пальца:
    /// кадр, палец вниз, кадр, палец вверх, кадр.
    ///
    /// Прямоугольник спрашивается ПОСЛЕ первого кадра: раскладка
    /// меню зависит от того, какой экран строился последним (столбец
    /// HUD под меню сжимается), и прямоугольник, взятый до кадра,
    /// указывал бы туда, где кнопки уже нет.
    template <class RectOf>
    void tap(RectOf rectOf) {
        frame();
        const ui::Rect r = rectOf();
        const f32 cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
        sys.routeTouch(1, cx, cy, 0);
        frame();
        sys.routeTouch(1, cx, cy, 1);
        frame();
    }
};

bool rectsOverlap(const ui::Rect& a, const ui::Rect& b) {
    return a.x < b.x + b.w - 0.5f && b.x < a.x + a.w - 0.5f &&
           a.y < b.y + b.h - 0.5f && b.y < a.y + a.h - 0.5f;
}

} // namespace

// ------------------------------------------------------------
// У каждой экранной кнопки есть обработчик.
//
// Кнопка прыжка была зарегистрирована с `nullptr` вместо действия:
// `evJump_` не выставлялся НИКОГДА — ни с экрана, ни с геймпада, —
// и прыжок по кнопке не происходил вовсе. Компилятор такое не видит:
// nullptr — законное значение std::function. Кнопка при этом
// рисуется, нажимается и подсвечивается, просто ничего не делает.
// ------------------------------------------------------------
// ------------------------------------------------------------
// Настройки: кнопки нажимаются, тумблеры переключаются.
//
// Каждое нажатие на тумблер роняло игру. Обработчик интерактивной
// области живёт ДОЛЬШЕ кадра: UiContext копирует его при нажатии и
// вызывает при отпускании — пять-семь кадров спустя, когда кадр,
// создавший лямбду, давно свёрнут. Обработчики настроек захватывали
// по ссылке лямбду changeCb, лежавшую на стеке drawSettingsScreen;
// к отпусканию от неё оставался мусор, и игра падала на вызове.
// ------------------------------------------------------------

/// Затереть стек ниже текущего кадра.
///
/// В тесте кадр рисуется тем же вызовом с той же глубины, поэтому
/// свёрнутая лямбда ложится обратно на то же место с тем же
/// содержимым — висячая ссылка «работает», и проверка ничего не
/// замечает. На устройстве между нажатием и отпусканием проходят
/// физика, мир, звук и сеть, и стек к этому моменту чужой. Здесь
/// добиваемся того же нарочно.
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline void scrubStackBelow() {
    constexpr u32 N = 8192;               // 64 КиБ — глубже любого кадра UI
    volatile u64 junk[N];
    for (u32 i = 0; i < N; ++i) junk[i] = 0xD1EDD1EDD1EDD1EDull;
    (void)junk[N - 1];
}

// ------------------------------------------------------------
// Музыка мест: у каждого биома и каждой деревни своя.
//
// Раньше на всю игру было четыре дорожки: исследование, бой,
// подземелье и одна общая деревня. Пустыня, болото и тайга звучали
// одинаково, а четыре уклада деревень — тем более.
// ------------------------------------------------------------

/// Грубая «окраска» дорожки: доля энергии в четырёх полосах и общий
/// уровень. Двух одинаковых по этим пяти числам быть не должно —
/// иначе где-то рецепт скопирован, а не написан.
struct TrackColour {
    f64 band[4] = { 0, 0, 0, 0 };   ///< низ, низ-середина, середина, верх
    f64 rms     = 0.0;
    f32 dur     = 0.f;
};

inline TrackColour colourOf(const audio::Sound& s) {
    TrackColour c;
    c.dur = s.duration();
    if (!s.valid()) return c;

    // Полосы считаем не спектром, а разностями: разность соседних
    // сэмплов давит низ и поднимает верх. Четыре степени разности —
    // четыре всё более высоких полосы. Для «похожи ли две дорожки»
    // этого достаточно, а БПФ ради проверки тащить незачем.
    std::vector<f64> cur(s.frames);
    for (u32 i = 0; i < s.frames; ++i) cur[i] = (f64)s.samples[i];
    for (u32 b = 0; b < 4; ++b) {
        f64 sum = 0.0;
        for (f64 v : cur) sum += v * v;
        c.band[b] = std::sqrt(sum / (f64)cur.size());
        for (usize i = cur.size(); i-- > 1; ) cur[i] = cur[i] - cur[i - 1];
        cur[0] = 0.0;
    }
    c.rms = c.band[0];
    return c;
}

namespace {

// ------------------------------------------------------------
// Управление игроком: прыжок, подъём на ступень, бег.
//
// У контроллера персонажа не было НИ ОДНОЙ проверки — поэтому в нём
// и дожило до экрана то, что кнопка прыжка зарегистрирована с
// обработчиком nullptr: `evJump_` не выставлялся никогда, ни с
// экрана, ни с геймпада, и прыжок по кнопке не происходил вовсе.
// ------------------------------------------------------------


/// Полигон: ровный каменный пол на высоте FLOOR и, по желанию,
/// ступень высотой stepH поперёк пути.
///
/// Мир строится НАСТОЯЩИМ ChunkManager: контроллер читает воксели
/// через VoxelReader, и подменять их нечем. Поэтому ждём генерацию,
/// а потом переписываем нужные чанки под себя.
struct Arena {
    static constexpr i32 FLOOR = 40;   // верх пола: стоять на y = 41

    std::unique_ptr<world::ChunkManager> mgr;

    bool build(i32 stepH, i32 stepAtX) {
        world::blocks();
        if (!jobs::gJobs.running()) jobs::gJobs.start(2);
        mgr = std::make_unique<world::ChunkManager>(777, 2);

        std::vector<std::shared_ptr<world::Chunk>> got;
        for (i32 cx = -1; cx <= 1; ++cx)
            for (i32 cz = -1; cz <= 1; ++cz)
                got.push_back(mgr->getChunk(cx, cz));

        // Ждём генерацию: писать в чанк до неё бессмысленно — задача
        // перезапишет всё своим рельефом. Ждём, пока она идёт (правило
        // loadUntilReady): отказ — 10 с без единой сделанной задачи.
        u64 done = jobs::gJobs.jobsDone();
        for (int still = 0, total = 0; still < 2000 * SLOW_BUILD && total < 24000 * SLOW_BUILD; ++total) {
            bool all = true;
            for (auto& c : got)
                if (!c->generated.load(std::memory_order_acquire)) all = false;
            if (all) break;
            const u64 d = jobs::gJobs.jobsDone();
            if (d != done) { done = d; still = 0; }
            else ++still;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        for (auto& c : got)
            if (!c->generated.load(std::memory_order_acquire)) return false;

        for (auto& c : got) {
            // Под замком: соседние чанки в это время уже мешаются на
            // рабочих потоках и читают края этого (TSan это видел).
            std::unique_lock lk(c->voxelMutex);
            for (i32 x = 0; x < world::CHUNK_SIZE; ++x)
                for (i32 z = 0; z < world::CHUNK_SIZE; ++z) {
                    const i32 wx = c->coord.x * world::CHUNK_SIZE + x;
                    for (i32 y = 0; y < world::CHUNK_SIZE_Y; ++y) {
                        u16 b = world::AIR;
                        if (y <= FLOOR) b = world::STONE;
                        // Ступень — стена высотой stepH, начиная с
                        // мировой координаты stepAtX и дальше.
                        if (stepH > 0 && wx >= stepAtX &&
                            y > FLOOR && y <= FLOOR + stepH) b = world::STONE;
                        c->setUnlocked(x, y, z, b);
                    }
                }
            c->version.fetch_add(1, std::memory_order_release);
        }
        return true;
    }
};

} // namespace

// ------------------------------------------------------------
/// Две соседние по сетке super-chunk деревни, между которыми есть
/// дорога. Обе проверки ниже начинают с одного и того же поиска.
struct RoadPair {
    bool found = false;
    world::VillageSite a, b;
};

inline RoadPair findRoadPair(const world::TerrainGenerator& gen, u64 seed) {
    RoadPair p;
    for (i32 r = 0; r < 14 && !p.found; ++r)
        for (i32 sa = -r; sa <= r && !p.found; ++sa)
            for (i32 sb = -r; sb <= r && !p.found; ++sb) {
                if (std::max(std::abs(sa), std::abs(sb)) != r) continue;
                const auto a = world::villageAt(sa, sb, seed, &gen);
                if (!a.exists) continue;
                const auto east = world::villageAt(sa + 1, sb, seed, &gen);
                if (east.exists) { p = { true, a, east }; break; }
                const auto south = world::villageAt(sa, sb + 1, seed, &gen);
                if (south.exists) { p = { true, a, south }; break; }
            }
    return p;
}

// ------------------------------------------------------------
// Текст читается и помещается.
//
// Размер букв раньше задавался в пикселях экрана и от плотности не
// зависел: на телефоне 2400x1080 основной текст выходил в 14
// пикселей, подписи настроек — в 11, и дробные ступени рисовали
// столбцы одной буквы разной ширины. Теперь ступень — доля dp, а
// пиксель шрифта — целый квадрат пикселей экрана. Буквы стали
// крупнее, и проверяется обратная сторона: крупный текст не
// вылезает из своей кнопки и не наезжает на соседний.
// ------------------------------------------------------------
// Экран презентации так, как его заполняет движок (main.cpp,
// updatePresentation): кадр `shot` через три секунды от начала, когда
// текст уже проявился; 99 — мир ролика ещё строится.
inline void presentationView(ui::PresentationView& v, int shot) {
    v = ui::PresentationView{};
    const u32 n = present::shotCount();
    v.shots = n;
    v.markCount = std::min<u32>(n, ui::PresentationView::MAX_MARKS);
    for (u32 i = 0; i < v.markCount; ++i) {
        v.marks[i] = present::shotStart(i) / present::totalDuration();
        v.tags[i]  = present::shots()[i].tag;
    }
    if (shot == 99) { v.loading = true; v.loadProgress = 0.4f; return; }
    const present::Sample S = present::sample(present::shotStart((u32)shot % n) + 3.f);
    const present::Shot& sh = present::shots()[S.shot];
    v.loading = false;
    v.loadProgress = 1.f;
    v.shot = S.shot;
    v.title = sh.title;
    v.body = sh.body;
    v.textAlpha = S.textAlpha;
    v.progress = S.progress;
    v.headline = sh.beat == present::Beat::Title || sh.beat == present::Beat::Finale;
}

namespace {

/// Есть ли среди написанного на экране строка, содержащая `needle`.
bool onScreen(const std::vector<std::string>& sink, const std::string& needle) {
    for (const std::string& s : sink)
        if (s.find(needle) != std::string::npos) return true;
    return false;
}

// ------------------------------------------------------------
// Существа из тех же вокселей, что предметы.
//
// Каждая часть скелета рисовалась цветной коробкой произвольного
// размера, а предмет рядом — моделью из вокселей в 1/32 блока. Овца
// рядом с мечом на земле выглядела вставленной из другой игры.
//
// Проверки спрашивают три вещи: из чего модели (один воксель на
// всех), что на них нарисовано (глаза, копыта, кисти) и что уходит в
// кадр (экземпляры моделей, а не коробки; меч в руке у кисти; метка
// над торговцем).
// ------------------------------------------------------------


/// Все оснастки игры: мобы, все облики всех жителей, игрок.
std::vector<const entity::Rig*> allRigs() {
    std::vector<const entity::Rig*> out;
    for (u16 id = 1; id < mobs::MOB_COUNT; ++id) out.push_back(&mobs::rigFor(id));
    for (u16 id = 1; id < npc::NPC_COUNT; ++id)
        for (u8 v = 0; v < npc::NPC_VARIANTS; ++v) out.push_back(&npc::rigForVariant(id, v));
    out.push_back(&player::rig());
    return out;
}

bool nearInt(f32 v) { return std::fabs(v - std::round(v)) < 1e-3f; }

/// Воксели заданного цвета на передней грани модели (+Z, первый
/// сплошной воксель столбца).
u32 frontCount(const render::VoxelModel& m, u32 color) {
    u32 n = 0;
    for (i32 y = 0; y < m.sy; ++y)
        for (i32 x = 0; x < m.sx; ++x)
            for (i32 z = m.sz - 1; z >= 0; --z) {
                if (!m.solid(x, y, z)) continue;
                if (m.at(x, y, z) == (color | 0xFFu)) ++n;
                break;
            }
    return n;
}

/// Площадка: ровный камень, над ним воздух.
bool flatArena(world::ChunkManager& wd, i32& floorY) {
    if (!loadUntilReady(wd, { 8.f, 70.f, 8.f }, 8, 8)) return false;
    floorY = wd.generator().surfaceHeight(8, 8) + 4;
    for (i32 z = -12; z <= 28; ++z)
        for (i32 x = -12; x <= 28; ++x) {
            wd.setVoxel(x, floorY - 1, z, world::STONE);
            for (i32 y = floorY; y < floorY + 6; ++y) wd.setVoxel(x, y, z, world::AIR);
        }
    return true;
}

} // namespace
