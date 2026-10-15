/**
 * @file boss_profile.h
 * @brief Мобы: профиль встречи с боссом — как начинается бой, кто
 *        помогает, к чему склонен хозяин зала (ROADMAP 3.2.10, шаг 6
 *        «Уникальности мест и встреч»).
 *
 * Профиль — запись content/bosses.toml (DECISIONS, Р8), выбор — по
 * ключу встречи (content::encounterIdentity) и событиям ближней
 * деревни: недавно убили жителя или пропал караван — хозяин зала злее
 * (раздел [wrath]). Тот же мир и те же события — тот же бой; разные
 * подземелья — разные допустимые бои одного босса. Профиль задаёт
 * поведение, но не блоки: зал — раскладка подземелья (world/dungeon.h).
 */
#pragma once
#include "../core/types.h"
#include <string>
#include <vector>

namespace platform { class Assets; }
namespace data { class Errors; }

namespace mobs {

struct BossFight;

/// Как начинается бой.
enum class BossStart : u8 {
    Wait = 0,   ///< стережёт середину зала, не бродит
    Sleep,      ///< спит; встаёт, когда подошли ближе wakeRange или ударили
    Prowl,      ///< ходит по залу от колонны к колонне
    Count
};

struct BossProfile {
    std::string key;
    BossStart   start = BossStart::Wait;
    f32         wakeRange = 7.f;    ///< только у Sleep
    /// Помощники: столько тварей вида helperMob поднимается со второй
    /// фазы.
    u8          helpers = 0;
    u16         helperMob = 0;
    /// Множитель отдыха между таранами: меньше — бросается чаще.
    f32         chargeRest = 1.f;
    /// Сколько ударов добавить к серии вида.
    u8          seriesBonus = 0;
    u32         weight = 1;
};

/// Злость: поправки, когда у ближней деревни беда от насилия или с
/// дорог (settlement::Threat::Violence, Roads).
struct BossWrath {
    f32 chargeRest = 1.f;
    u8  helpers = 0;
    u8  seriesBonus = 0;
};

const std::vector<BossProfile>& bossProfiles();
const BossWrath& bossWrath();
/// Музыка боя с хозяином зала (audio::SOUND_MUSIC_BOSS) звучит, пока
/// он гонится или бьёт ближе стольких блоков от героя ([music]).
f32 bossMusicRadius();

/// Читает content/bosses.toml (после mobs.toml: помощник — вид по
/// ключу). При ошибке прежние профили остаются.
bool loadBossProfiles(const platform::Assets& assets, data::Errors& err);

/// Профиль встречи по её ключу — номер в bossProfiles() по весу; нет
/// профилей — -1.
i32 pickBossProfile(u64 encounterIdentity);

/// Профиль и злость — в встречу: начало, помощники, склонность.
/// `wrath` — сила беды ближней деревни, 0 — беды нет.
void applyBossProfile(BossFight& bf, u64 encounterIdentity, u8 wrath);

const char* bossStartName(BossStart s);

} // namespace mobs
