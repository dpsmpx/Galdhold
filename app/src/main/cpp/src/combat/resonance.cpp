/**
 * @file resonance.cpp
 * @brief Бой: урон, оружие, зачарования, система «Резонанс», статусы.
 */
#include "resonance.h"
#include "weapon.h"
#include "../core/log.h"
#include "../data/toml.h"
#include "../world/particles.h"
#include "../world/cues.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace combat {

namespace {
ResonanceBonuses BONUSES[RESONANCE_MAX_STACKS + 1] = {
    {  1.00f,  1.00f, 0.00f, 1.00f },
    {  1.05f,  1.03f, 0.02f, 1.02f },
    {  1.10f,  1.06f, 0.04f, 1.04f },
    {  1.18f,  1.10f, 0.06f, 1.06f },
    {  1.28f,  1.15f, 0.09f, 1.09f },
    {  1.40f,  1.20f, 0.12f, 1.12f },
};
} // namespace

const ResonanceBonuses& resonanceBonuses(i32 stack) {
    if (stack < 0) stack = 0;
    if (stack > RESONANCE_MAX_STACKS) stack = RESONANCE_MAX_STACKS;
    return BONUSES[stack];
}

void ResonanceState::onHit(bool wasCritical, f32 gainMult) {
    if (gainMult < 0.f) gainMult = 0.f;

    const f32 base = wasCritical ? RESONANCE_PER_CRIT : RESONANCE_PER_HIT;
    const f32 gain = base * gainMult;

    value = std::min(maxValue, value + gain);
    timeSinceHit = 0.f;
    ++comboCounter;
    recentHitFlash = RESONANCE_HIT_FLASH_S;

    const f32 perStack = RESONANCE_MAX / (f32)RESONANCE_MAX_STACKS;
    i32 newStack = (i32)(value / perStack);
    if (newStack > RESONANCE_MAX_STACKS) newStack = RESONANCE_MAX_STACKS;
    stack = newStack;

    if (stack >= RESONANCE_MAX_STACKS && finisherCooldown <= 0.f) {
        finisherReady = true;
    }
}

void ResonanceState::onParry(f32 gainMult) {
    // Тот же путь, что у крита (вспышка, счёт серии, готовность
    // финишера), с приростом парирования.
    onHit(true, gainMult * (RESONANCE_PER_PARRY / RESONANCE_PER_CRIT));
}

void spawnConvergingTraces(ecs::Registry* reg, const glm::vec3& center, f32 radius, f32 time, u32 count,
                           u32 color, u32 color2) {
    if (count == 0 || radius <= 0.f || time <= 0.f) return;
    for (u32 i = 0; i < count; ++i) {
        // Кольцо — по кругу и слегка вверх-вниз: след идёт к центру с
        // разных высот, а не плоским диском.
        const f32 a = 6.2831853f * (f32)i / (f32)count;
        const f32 h = (i % 3u == 0u) ? 0.35f : (i % 3u == 1u ? -0.15f : 0.1f);
        const glm::vec3 off{ std::cos(a) * radius, h * radius, std::sin(a) * radius };
        world::Burst b;
        b.origin  = center + off;
        b.dir     = -glm::normalize(off);
        b.count   = 1;
        b.speed   = glm::length(off) / time;
        b.spread  = 0.f;
        b.size    = 0.07f;
        b.life    = time;
        b.gravity = 0.f;
        b.color   = (color2 != 0u && (i & 1u)) ? color2 : color;
        b.color2  = 0;
        world::burst(reg, b);
    }
}

void ResonanceState::onMiss() {
    comboCounter = 0;
}

bool ResonanceState::holdWeapon(u16 weaponId) {
    const u16 was = weaponOf;
    weaponOf = weaponId;
    if (was == WEAPON_UNSEEN || was == weaponId) return false;
    const f32 perStack = RESONANCE_MAX / (f32)RESONANCE_MAX_STACKS;
    value = std::max(0.f, value - perStack);
    i32 newStack = (i32)(value / perStack);
    if (newStack > RESONANCE_MAX_STACKS) newStack = RESONANCE_MAX_STACKS;
    stack = newStack;
    if (stack < RESONANCE_MAX_STACKS) finisherReady = false;
    return true;
}

void ResonanceState::update(f32 dt) {
    timeSinceHit += dt;
    if (finisherCooldown > 0.f) {
        finisherCooldown = std::max(0.f, finisherCooldown - dt);
    }
    if (recentHitFlash > 0.f) {
        recentHitFlash = std::max(0.f, recentHitFlash - dt);
    }

    if (timeSinceHit > RESONANCE_DECAY_DELAY + holdBonus) {
        value = std::max(0.f, value - RESONANCE_DECAY_RATE * dt);
        const f32 perStack = RESONANCE_MAX / (f32)RESONANCE_MAX_STACKS;
        i32 newStack = (i32)(value / perStack);
        if (newStack < stack) {
            stack = newStack;
            if (stack < RESONANCE_MAX_STACKS) finisherReady = false;
        }
    }

    if (stack >= RESONANCE_MAX_STACKS && finisherCooldown <= 0.f) {
        finisherReady = true;
    } else {
        finisherReady = false;
    }
}

f32 ResonanceState::consumeFinisher() {
    if (!finisherReady) return 0.f;

    f32 mult = 3.0f + 2.0f * (value / RESONANCE_MAX);

    value = 0.f;
    stack = 0;
    finisherReady = false;
    finisherCooldown = FINISHER_COOLDOWN;
    timeSinceHit = 999.f;
    comboCounter = 0;

    return mult;
}

// ============================================================
// Формы финишера
// ============================================================
namespace {

std::array<FinisherDef, (usize)FinisherForm::Count>& mutableFinishers() {
    static std::array<FinisherDef, (usize)FinisherForm::Count> defs{};
    return defs;
}

/// Разделы файла — по формам, в порядке FinisherForm.
constexpr const char* FORM_KEYS[(usize)FinisherForm::Count] = { "burst", "slash", "chop", "thrust",
                                                               "stab" };

} // namespace

FinisherForm finisherFormOf(const WeaponDef& w) {
    if (w.style != AttackStyle::Melee) return FinisherForm::Burst;
    switch (w.shape) {
        case anim::AttackShape::Slash:  return FinisherForm::Sweep;
        case anim::AttackShape::Chop:   return FinisherForm::Smash;
        case anim::AttackShape::Thrust: return FinisherForm::Lance;
        case anim::AttackShape::Stab:   return FinisherForm::Flurry;
        default:                        return FinisherForm::Burst;
    }
}

const FinisherDef& finisherDef(FinisherForm f) {
    const usize i = (usize)f < (usize)FinisherForm::Count ? (usize)f : 0;
    return mutableFinishers()[i];
}

bool loadFinishers(const platform::Assets& assets, data::Errors& err) {
    const usize before = err.count();
    data::Document doc;
    if (!doc.load(assets, "content/finishers.toml", err)) return false;
    data::Table root = doc.root();

    std::array<FinisherDef, (usize)FinisherForm::Count> defs{};
    for (usize i = 0; i < defs.size(); ++i) {
        data::Table t = root.table(FORM_KEYS[i], err);
        if (!t.valid()) continue;
        FinisherDef& d = defs[i];
        d.ahead  = t.number("ahead", 0.f, err);
        d.reach  = t.number("reach", err);
        d.arc    = t.number("arc", 360.f, err);
        d.width  = t.number("width", 0.f, err);
        d.damage = t.number("damage", 1.f, err);
        d.push   = t.number("push", 0.f, err);
        d.lift   = t.number("lift", 0.f, err);
        d.shake  = t.number("shake", 0.f, err);
        d.ground = t.boolean("ground", false, err);
        d.color  = t.color("color", err);
        d.sparks     = (u32)std::max<i64>(0, t.integer("sparks", 0, err));
        d.color2     = t.has("color2") ? t.color("color2", err) : 0u;
        d.sparkSpeed = t.number("spark_speed", 6.f, err);
        if (d.sparks > 64) t.fail(err, "sparks", "искр — не больше 64: пул частиц общий");
        if (!(d.sparkSpeed > 0.f && d.sparkSpeed <= 20.f))
            t.fail(err, "spark_speed", "скорость искр — больше 0 и не больше 20");
        if (!(d.reach > 0.f && d.reach <= 12.f)) t.fail(err, "reach", "дальность — больше 0 и не больше 12");
        if (!(d.ahead >= 0.f && d.ahead <= d.reach)) t.fail(err, "ahead", "от 0 до reach");
        if (!(d.arc >= 30.f && d.arc <= 360.f)) t.fail(err, "arc", "сектор — от 30 до 360 градусов");
        if (!(d.width >= 0.f && d.width <= 3.f)) t.fail(err, "width", "полуширина — от 0 до 3");
        if (d.width > 0.f && (d.arc < 360.f || d.ahead > 0.f))
            t.fail(err, "width", "полоса — вдоль взгляда от героя: без arc и ahead");
        if (!(d.damage > 0.f && d.damage <= 3.f)) t.fail(err, "damage", "множитель — больше 0 и не больше 3");
        if (!(d.push >= 0.f && d.lift >= 0.f && d.shake >= 0.f && d.shake <= 1.5f))
            t.fail(err, "push", "толчки — не меньше нуля, камера — не больше 1,5");
        t.finish(err);
    }
    root.finish(err);

    const bool ok = err.count() == before;
    if (ok) mutableFinishers() = defs;
    LOGI("Финишеры: из %s%s", doc.name().c_str(), ok ? "" : " — с ошибками, прежние числа");
    return ok;
}

bool finisherReaches(const FinisherDef& d, const glm::vec3& origin, const glm::vec3& forward,
                     const glm::vec3& target, f32 targetR) {
    const glm::vec3 rel = target - origin;
    if (d.width > 0.f) {
        // Полоса вдоль взгляда: от героя вперёд на reach.
        const f32 along = glm::dot(rel, forward);
        if (along < -targetR || along > d.reach + targetR) return false;
        return glm::length(rel - forward * along) <= d.width + targetR;
    }
    if (glm::length(target - finisherCenter(d, origin, forward)) > d.reach + targetR) return false;
    if (d.arc >= 360.f) return true;
    // Сектор перед героем; кто вплотную — задет с любой стороны.
    glm::vec3 flat{ rel.x, 0.f, rel.z };
    const f32 len = glm::length(flat);
    if (len <= targetR + 0.5f) return true;
    return glm::dot(flat / len, forward) >= std::cos(d.arc * 0.5f * 0.01745329252f);
}

} // namespace combat
