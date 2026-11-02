/**
 * @file cues.cpp
 * @brief События такта: в отчёт такта или сразу (аудит AA-готовности, RC-01).
 */
#include "cues.h"
#include "block_types.h"
#include "../audio/audio_events.h"
#include "../ecs/registry.h"

namespace world {

void cue(ecs::Registry& reg, const Cue& c) {
    if (const CueSink* sink = reg.service<CueSink>(); sink && sink->out) {
        sink->out->push_back(c);
        return;
    }
    playCue(c);
}

void cue(ecs::Registry* reg, const Cue& c) {
    if (reg) cue(*reg, c);
    else     playCue(c);
}

namespace {

Cue soundCue(Sound s, const glm::vec3& at, f32 value, u32 extra, u16 block) {
    Cue c;
    c.kind  = Cue::Kind::Sound;
    c.sound = s;
    c.at    = at;
    c.value = value;
    c.extra = extra;
    c.block = block;
    c.burst = false;
    return c;
}

Cue burstCue(const Burst& b) {
    Cue c;
    c.kind = Cue::Kind::Burst;
    c.puff = b;
    c.at   = b.origin;
    return c;
}

} // namespace

void sound(ecs::Registry& reg, Sound s, const glm::vec3& at, f32 value, u32 extra, u16 block) {
    cue(reg, soundCue(s, at, value, extra, block));
}

void sound(ecs::Registry* reg, Sound s, const glm::vec3& at, f32 value, u32 extra, u16 block) {
    cue(reg, soundCue(s, at, value, extra, block));
}

namespace {

Cue brokeCue(const glm::ivec3& cell, u16 block, const glm::vec3& at) {
    Cue c;
    c.kind  = Cue::Kind::BlockBreak;
    c.block = block;
    c.burst = true;
    c.cell  = cell;
    c.at    = at;
    return c;
}

} // namespace

void broke(ecs::Registry& reg, const glm::ivec3& cell, u16 block, const glm::vec3& at) {
    cue(reg, brokeCue(cell, block, at));
}

void broke(ecs::Registry* reg, const glm::ivec3& cell, u16 block, const glm::vec3& at) {
    cue(reg, brokeCue(cell, block, at));
}

void soundFor(ecs::Registry& reg, u64 who, Sound s) {
    Cue c = soundCue(s, glm::vec3(0.f), 0.f, 0, 0);
    c.who = who;
    cue(reg, c);
}

void soundFor(ecs::Registry* reg, u64 who, Sound s) {
    Cue c = soundCue(s, glm::vec3(0.f), 0.f, 0, 0);
    c.who = who;
    cue(reg, c);
}

void burst(ecs::Registry& reg, const Burst& b) {
    if (b.count > 0) cue(reg, burstCue(b));
}

void burst(ecs::Registry* reg, const Burst& b) {
    if (b.count > 0) cue(reg, burstCue(b));
}

namespace {

// Вызовы — именем события звука (audio::events().имя): проверка звука
// ищет каждое событие по вызову (testEveryAudioEventIsFired).
void playSound(const Cue& c) {
    switch (c.sound) {
        case Sound::Footstep:              audio::events().footstep(c.block, c.at, c.extra); break;
        case Sound::Jump:                  audio::events().jump(c.at); break;
        case Sound::Land:                  audio::events().land(c.at, c.value); break;
        case Sound::SwingLight:            audio::events().swingLight(c.at); break;
        case Sound::SwingHeavy:            audio::events().swingHeavy(c.at); break;
        case Sound::HitFlesh:              audio::events().hitFlesh(c.at); break;
        case Sound::ArrowShoot:            audio::events().arrowShoot(c.at); break;
        case Sound::ArrowHit:              audio::events().arrowHit(c.at); break;
        case Sound::SpellCast:             audio::events().spellCast(c.at, (u8)c.extra); break;
        case Sound::SpellHit:              audio::events().spellHit(c.at, (u8)c.extra); break;
        case Sound::PickupItem:            audio::events().pickupItem(); break;
        case Sound::PickupCoin:            audio::events().pickupCoin(); break;
        case Sound::UiClick:               audio::events().uiClick(); break;
        case Sound::UiError:               audio::events().uiError(); break;
        case Sound::PlayerHurt:            audio::events().playerHurt(); break;
        case Sound::PlayerDeath:           audio::events().playerDeath(); break;
        case Sound::LevelUp:               audio::events().levelUp(); break;
        case Sound::MobHurt:               audio::events().mobHurt(c.at); break;
        case Sound::MobDeath:              audio::events().mobDeath(c.at); break;
        case Sound::MobAttack:             audio::events().mobAttack(c.at); break;
        case Sound::GuardHit:              audio::events().guardHit(c.at); break;
        case Sound::GuardBreak:            audio::events().guardBreak(c.at); break;
        case Sound::Parry:                 audio::events().parry(c.at); break;
        case Sound::HitBlock:              audio::events().hitBlock(c.block, c.at); break;
        case Sound::BlockBreak:            audio::events().blockBreak(c.block, c.at); break;
        case Sound::Eat:                   audio::events().eat(); break;
        case Sound::Drink:                 audio::events().drink(); break;
        case Sound::Spill:                 audio::events().spill(c.at); break;
        case Sound::Finisher:              audio::events().finisher((u8)c.extra, c.at); break;
        case Sound::ResonanceAwaken:       audio::events().resonanceAwaken(c.at); break;
        case Sound::ResonanceStep:         audio::events().resonanceStep(); break;
        case Sound::ResonanceReady:        audio::events().resonanceReady(); break;
        case Sound::ResonanceFirstRelease: audio::events().resonanceFirstRelease(c.at); break;
    }
}

} // namespace

void playCue(const Cue& c) {
    switch (c.kind) {
        case Cue::Kind::BlockPlace:
            audio::events().blockPlace(c.block, c.at);
            break;
        case Cue::Kind::BlockBreak:
            audio::events().blockBreak(c.block, c.at);
            if (c.burst) blockBreakBurst(c.cell, c.block);
            break;
        case Cue::Kind::BlockHit:
            audio::events().hitBlock(c.block, c.at);
            if (c.burst) blockChipBurst(c.cell, c.block, c.face);
            break;
        case Cue::Kind::Gather:
            // Сорвано рукой: шорох листвы с надломом стебля (ROADMAP
            // 3.3.8) и горсть листочков там, где росло (3.4.14).
            audio::events().gather(c.at);
            if (c.burst) blockBreakBurst(c.cell, LEAVES);
            break;
        case Cue::Kind::Sound:
            playSound(c);
            break;
        case Cue::Kind::Burst:
            particles().emit(c.puff);
            break;
    }
}

} // namespace world
