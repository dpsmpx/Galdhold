/**
 * @file weapon.h
 * @brief Бой: урон, оружие, зачарования, система «Резонанс», статусы.
 */
#pragma once
#include "../core/types.h"
#include <string>
#include <string_view>
#include "../entity/locomotion.h"
#include "damage.h"
#include <glm/glm.hpp>

namespace platform { class Assets; }
namespace data { class Errors; }

namespace combat {

/// Класс оружия. Определяет базовое поведение.

enum class AttackStyle : u8 {
    Melee = 0,
    Ranged,
    Magic,
    AoE,
    Buff,
    /// Струя: бьёт, пока держат кнопку, и тратит ману каждый кадр.
    /// Ни замаха, ни отката у неё нет — есть частые тики урона
    /// в конусе. Так устроено пламя из ладони.
    Stream,
};

/// Полное определение оружия. Создаётся один раз в реестре.
struct WeaponDef {
    const char*  name;
    AttackStyle  style;

    DamageType   damageType;
    f32          baseDamage;
    f32          reach;            // метры (для melee — длина конуса)
    f32          coneAngle;        // радианы, полный угол конуса
    f32          projectileSpeed;  // для ranged/magic (м/с)
    f32          projectileGravity;// для ranged (м/с²), 0 у магии
    f32          manaCost;
    f32          staminaCost;
    f32          critChance;       // 0..1
    f32          critMult;
    f32          knockback;        // м/с, отбрасывание

    f32          windupTime;       // сек до активной фазы
    f32          recoveryTime;     // сек после активной фазы

    /// Каким движением бьют. Отличает оружие НА ВЗГЛЯД: по дуге
    /// видно, что в руках, без чтения полоски в углу.
    ///
    /// Поле, а не ветка по WeaponId: одиннадцатое оружие не должно
    /// требовать одиннадцатой ветки в анимации.
    anim::AttackShape shape;

    /// Какую долю удара держит поднятая защита, 0..1.
    ///
    /// Третья грань, по которой оружие отличается от оружия, — после
    /// урона и дуги. Кинжалом отбиваться нечем, и играть им придётся
    /// парированием; топор держит средне; меч — лучше всех
    /// клинков. Отбивает же ЛЮБОЕ оружие одинаково: точность — это
    /// умение игрока, и отнимать его у лёгкого оружия незачем.
    f32 guardFraction;

    /// Летит само оружие, а не стрела из него: метательный нож. Тогда
    /// в полёте рисуется модель самого предмета — тот же нож, что был
    /// в руке и лежал в сумке.
    bool thrown = false;

    /// Короткий клинок: им срезают куст (items/gathering.h). Ножа под
    /// собирательство нет — его роль у кинжала; длинный меч для этого
    /// не годится (решение автора 12 октября 2026).
    bool shortBlade = false;

    /// Удар из засады: по тому, кто бьющего ещё не заметил (тварь или
    /// житель в покое или на обходе, ecs::AIAgent), удар — во столько
    /// раз сильнее обычного и виден как крит. 1 — как всегда. Нож
    /// пропавшего охотника (ROADMAP 3.2.11): подкрадываться выгодно.
    f32 ambushMult = 1.f;
};

/// Реестр. Singleton, создаётся при первом обращении.
enum WeaponId : u16 {
    WEAPON_NONE = 0,
    WEAPON_IRON_SWORD,
    WEAPON_IRON_AXE,
    WEAPON_IRON_SPEAR,
    WEAPON_IRON_DAGGER,
    WEAPON_HUNTING_BOW,
    WEAPON_HEAVY_CROSSBOW,
    WEAPON_THROWING_KNIFE,
    WEAPON_FIRE_STAFF,
    WEAPON_FROST_WAND,
    WEAPON_ARCANE_BRACER,
    /// Заклинания Древа. Предмета-оружия у них нет: их держат в
    /// руке рунами, которые навык кладёт в сумку, а бьют они
    /// маной — см. combat/spells.h.
    WEAPON_ICE_NEEDLES,
    WEAPON_FLAME,
    /// Нож пропавшего охотника — предмет с историей (ROADMAP 3.2.11).
    WEAPON_HUNTER_KNIFE,
    WEAPON_COUNT,
    WEAPON_MAX_DEFS = 64
};

/// Оружие. Числа боя каждого — файл content/weapons.toml
/// (DECISIONS Р8); список — WeaponId: код ссылается на конкретное
/// оружие, а файл обязан описать каждое ровно один раз.
class WeaponRegistry {
public:
    static const WeaponRegistry& instance();
    const WeaponDef& get(u16 id) const;

    /// Описания из content/weapons.toml. Неизвестное оружие, неизвестное
    /// поле, поле не того типа, забытое оружие — ошибки в `err`.
    /// Возвращает, всё ли прочтено без ошибок. Читается раньше мобов и
    /// жителей: они ссылаются на оружие по имени.
    static bool load(const platform::Assets& assets, data::Errors& err);

    /// Запись оружия — из файла или от генератора.
    static void define(u16 id, const WeaponDef& def, std::string name);

private:
    WeaponRegistry();
    static WeaponRegistry& mutableInstance();
    WeaponDef   defs_[WEAPON_MAX_DEFS];
    std::string names_[WEAPON_MAX_DEFS];
};

inline const WeaponRegistry& weapons() { return WeaponRegistry::instance(); }

/// Активная фаза удара — рука проходит сквозь цель (combat_controller).
constexpr f32 ATTACK_ACTIVE_S = 0.05f;
/// Ударов в секунду без прибавок: замах, удар и откат подряд. Его же
/// пишет карточка оружия (аудит AA-готовности, UIC-005).
inline f32 attacksPerSecond(const WeaponDef& d) {
    const f32 cycle = d.windupTime + ATTACK_ACTIVE_S + d.recoveryTime;
    return cycle > 0.f ? 1.f / cycle : 0.f;
}

/// Оружие по английскому имени из реестра; WEAPON_NONE — такого нет.
/// Так на оружие ссылаются файлы контента: по имени, а не по номеру.
u16 weaponByName(std::string_view name);

} // namespace combat
