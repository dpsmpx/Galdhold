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

void sound(ecs::Registry& reg, Sound s, const glm::vec3& at, f32 value, u32 extra, u16 block) {
    Cue c;
    c.kind  = Cue::Kind::Sound;
    c.sound = s;
    c.at    = at;
    c.value = value;
    c.extra = extra;
    c.block = block;
    c.burst = false;
    cue(reg, c);
}

void burst(ecs::Registry& reg, const Burst& b) {
    if (b.count == 0) return;
    Cue c;
    c.kind = Cue::Kind::Burst;
    c.puff = b;
    c.at   = b.origin;
    cue(reg, c);
}

namespace {

void playSound(const Cue& c) {
    audio::AudioEvents& ev = audio::events();
    switch (c.sound) {
        case Sound::Footstep:              ev.footstep(c.block, c.at, c.extra); break;
        case Sound::Jump:                  ev.jump(c.at); break;
        case Sound::Land:                  ev.land(c.at, c.value); break;
        case Sound::SwingLight:            ev.swingLight(c.at); break;
        case Sound::SwingHeavy:            ev.swingHeavy(c.at); break;
        case Sound::HitFlesh:              ev.hitFlesh(c.at); break;
        case Sound::ArrowShoot:            ev.arrowShoot(c.at); break;
        case Sound::ArrowHit:              ev.arrowHit(c.at); break;
        case Sound::SpellCast:             ev.spellCast(c.at, (u8)c.extra); break;
        case Sound::SpellHit:              ev.spellHit(c.at, (u8)c.extra); break;
        case Sound::PickupItem:            ev.pickupItem(); break;
        case Sound::PickupCoin:            ev.pickupCoin(); break;
        case Sound::UiClick:               ev.uiClick(); break;
        case Sound::UiError:               ev.uiError(); break;
        case Sound::PlayerHurt:            ev.playerHurt(); break;
        case Sound::PlayerDeath:           ev.playerDeath(); break;
        case Sound::LevelUp:               ev.levelUp(); break;
        case Sound::MobHurt:               ev.mobHurt(c.at); break;
        case Sound::MobDeath:              ev.mobDeath(c.at); break;
        case Sound::MobAttack:             ev.mobAttack(c.at); break;
        case Sound::GuardHit:              ev.guardHit(c.at); break;
        case Sound::GuardBreak:            ev.guardBreak(c.at); break;
        case Sound::Parry:                 ev.parry(c.at); break;
        case Sound::HitBlock:              ev.hitBlock(c.block, c.at); break;
        case Sound::BlockBreak:            ev.blockBreak(c.block, c.at); break;
        case Sound::Eat:                   ev.eat(); break;
        case Sound::Drink:                 ev.drink(); break;
        case Sound::Spill:                 ev.spill(c.at); break;
        case Sound::Finisher:              ev.finisher((u8)c.extra, c.at); break;
        case Sound::ResonanceAwaken:       ev.resonanceAwaken(c.at); break;
        case Sound::ResonanceStep:         ev.resonanceStep(); break;
        case Sound::ResonanceReady:        ev.resonanceReady(); break;
        case Sound::ResonanceFirstRelease: ev.resonanceFirstRelease(c.at); break;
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
