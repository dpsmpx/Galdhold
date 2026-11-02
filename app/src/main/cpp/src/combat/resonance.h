/**
 * @file resonance.h
 * @brief Бой: урон, оружие, зачарования, система «Резонанс», статусы.
 */
#pragma once
#include "../core/types.h"
#include <glm/glm.hpp>
#include <algorithm>

namespace platform { class Assets; }
namespace data { class Errors; }

namespace ecs { class Registry; }

namespace combat {

struct WeaponDef;

constexpr i32 RESONANCE_MAX_STACKS  = 5;
/// Сколько секунд шкала вспыхивает после удара, поднявшего её (HUD).
constexpr f32 RESONANCE_HIT_FLASH_S = 0.15f;
constexpr f32 RESONANCE_MAX         = 100.f;
constexpr f32 RESONANCE_PER_HIT     = 12.f;
constexpr f32 RESONANCE_PER_CRIT    = 20.f;
/// Отбитый удар — сильнее крита (ROADMAP 3.4.1, раздел 12; решение
/// автора 18 октября 2026): крит даёт ровно ступень (100 / 5), отбитый
/// удар — полторы: ступень поднимается всегда, а с остатком шкалы — и
/// вторая.
constexpr f32 RESONANCE_PER_PARRY   = 30.f;
constexpr f32 RESONANCE_DECAY_RATE  = 45.f;
constexpr f32 RESONANCE_DECAY_DELAY = 3.0f;
constexpr f32 FINISHER_COOLDOWN     = 2.5f;

struct ResonanceBonuses {
    f32 damageMult;
    f32 speedMult;
    f32 critBonus;
    f32 rangeMult;
};

/// Бонусы за текущий стек резонанса.
/// @param stack число накопленных зарядов, 0..RESONANCE_MAX
/// @return таблица множителей урона, скорости и крита
const ResonanceBonuses& resonanceBonuses(i32 stack);

struct ResonanceState {
    f32  value              = 0.f;

    /// Личный потолок резонанса. Базовый — RESONANCE_MAX; узел
    /// «Resonance Master» поднимает его.
    ///
    /// Ступени при этом остаются на прежних АБСОЛЮТНЫХ отметках:
    /// пятая по-прежнему на 100. Иначе «+15% максимума» оказался бы
    /// не усилением, а ослаблением — вся польза резонанса в ступенях,
    /// и растянутая шкала означала бы, что до пятой надо дольше
    /// бить. Поднятый потолок даёт запас СВЕРХ пятой ступени: он
    /// утекает первым, и ступень держится дольше, а финишер,
    /// считающий множитель от заполнения, бьёт сильнее.
    f32  maxValue           = RESONANCE_MAX;

    /// Сколько секунд заряд держится после удара сверх
    /// RESONANCE_DECAY_DELAY — от надетого (колокольчик Полого Владыки,
    /// ROADMAP 3.2.10). Ставит бой каждый такт из производных.
    f32  holdBonus          = 0.f;

    i32  stack              = 0;
    f32  timeSinceHit       = 999.f;
    f32  finisherCooldown   = 0.f;
    bool finisherReady      = false;
    i32  comboCounter       = 0;
    f32  recentHitFlash     = 0.f;

    /// Залпы (COMBAT-002; решение автора 31 октября 2026): снаряды
    /// одного броска несут общий номер (Projectile::volley), и
    /// прибавку даёт только первый, что ранил. volleys — счёт бросков
    /// владельца, credited — последние засчитанные: залпы в полёте
    /// бывают вперемешку. Не хранятся.
    static constexpr u32 CREDITED_KEEP = 4;
    u32  volleys                  = 0;
    u32  credited[CREDITED_KEEP]  = {};
    /// Оружие в руке на прошлом такте боя: сменилось — минус фаза
    /// (решение автора 31 октября 2026). WEAPON_UNSEEN — ещё не видели
    /// (новый мир, загрузка): первая встреча фазы не стоит.
    static constexpr u16 WEAPON_UNSEEN = 0xFFFF;
    u16  weaponOf           = WEAPON_UNSEEN;

    /// Phase 9: gainMult — множитель накопления резонанса.
    void onHit(bool wasCritical, f32 gainMult = 1.f);
    /// Отбитый удар (ROADMAP 3.4.1, раздел 12; решение автора 18 октября
    /// 2026): как крит, но прирост — RESONANCE_PER_PARRY, с тем же
    /// множителем накопления: точность защиты стоит больше любого удара.
    void onParry(f32 gainMult = 1.f);
    void onMiss();
    void update(f32 dt);

    /// Номер нового залпа — для снарядов одного броска; не ноль.
    u32 newVolley() {
        if (++volleys == 0) ++volleys;
        return volleys;
    }
    /// Засчитать попадание снаряда залпа `volley`: снаряд сам по себе
    /// (0) — всегда, снаряд уже засчитанного залпа — нет.
    bool creditVolley(u32 volley) {
        if (volley == 0) return true;
        for (const u32 c : credited) if (c == volley) return false;
        credited[volley % CREDITED_KEEP] = volley;
        return true;
    }
    /// В руке теперь `weaponId`: сменилось оружие — шкала падает на
    /// одну фазу, набранное сверх неё остаётся (решение автора
    /// 31 октября 2026, COMBAT-002). @return сменилось ли
    bool holdWeapon(u16 weaponId);

    /// Возвращает множитель урона финишера.
    f32 consumeFinisher();

    const ResonanceBonuses& bonuses() const { return resonanceBonuses(stack); }
    f32 fill() const { return value / std::max(1.f, maxValue); }

    f32 stackFill() const {
        const f32 perStack = RESONANCE_MAX / (f32)RESONANCE_MAX_STACKS;
        f32 inStack = value - (f32)stack * perStack;
        if (inStack < 0.f) inStack = 0.f;
        return inStack / perStack;
    }
};

/// Форма финишера — по семейству оружия (ROADMAP «Резонанс — главная
/// механика», раздел 9: у каждого оружия свой характер высвобождения).
/// Семейство — форма удара оружия (`shape` в weapons.toml): разрез
/// меча, удар топора сверху, выпад копья, тычок кинжала и кулака; у
/// стрелкового и магического — всплеск вокруг.
enum class FinisherForm : u8 { Burst = 0, Sweep, Smash, Lance, Flurry, Count };

/// Сходящиеся следы (ROADMAP 3.4.1, раздел 22; мотив — решение автора
/// 18 октября 2026): свет Резонанса стягивается к `center` из кольца
/// радиуса `radius` за `time` с — `count` искр по кругу, без случая.
/// Представление: только частицы — событиями такта (world::burst, RC-01).
void spawnConvergingTraces(ecs::Registry* reg, const glm::vec3& center, f32 radius, f32 time, u32 count,
                           u32 color, u32 color2 = 0);
/// Цвет следов Резонанса — цвет его шкалы.
constexpr u32 RESONANCE_TRACE_COLOR  = 0xB38CFFFFu;
constexpr u32 RESONANCE_TRACE_COLOR2 = 0xF2EAFFFFu;

/// Числа формы — content/finishers.toml (DECISIONS Р8). Зона удара —
/// шар радиуса reach с центром в ahead блоках перед героем; arc —
/// сектор перед ним, градусы (360 — во все стороны); width > 0 —
/// вместо шара полоса вдоль взгляда длиной reach и полушириной width.
struct FinisherDef {
    f32  ahead  = 0.f;
    f32  reach  = 0.f;
    f32  arc    = 360.f;
    f32  width  = 0.f;
    f32  damage = 1.f;     ///< множитель урона формы
    f32  push   = 0.f;     ///< толчок от места удара (у полосы — вперёд)
    f32  lift   = 0.f;     ///< толчок вверх
    f32  shake  = 0.f;     ///< толчок камеры
    bool ground = false;   ///< бьёт в землю: комья из-под места удара
    u32  color  = 0xFFFFFFFFu;
    /// Искры формы (ROADMAP 3.4.1, раздел 22) — горсть воксельных частиц
    /// по раскладке формы (world::particles): сколько, второй цвет (0 —
    /// только color) и скорость разлёта, блоков/с.
    u32  sparks     = 0;
    u32  color2     = 0;
    f32  sparkSpeed = 6.f;
};

/// Форма финишера оружия: по стилю (не ближний бой — всплеск) и форме
/// удара.
FinisherForm finisherFormOf(const WeaponDef& w);
const FinisherDef& finisherDef(FinisherForm f);

/// Прочитать content/finishers.toml: у каждой формы — свой раздел. При
/// ошибке остаются прежние числа (до первого чтения — нули: финишер
/// никого не задевает).
bool loadFinishers(const platform::Assets& assets, data::Errors& err);

/// Задета ли формой цель с центром `target` и радиусом `targetR`: бьют
/// из `origin`, лицом по `forward` (по горизонтали, единичный).
bool finisherReaches(const FinisherDef& d, const glm::vec3& origin, const glm::vec3& forward,
                     const glm::vec3& target, f32 targetR);

/// Откуда форма бьёт: середина зоны — для толчка и вспышки.
inline glm::vec3 finisherCenter(const FinisherDef& d, const glm::vec3& origin,
                                const glm::vec3& forward) {
    return origin + forward * d.ahead;
}

} // namespace combat
