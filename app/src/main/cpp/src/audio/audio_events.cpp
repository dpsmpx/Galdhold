/**
 * @file audio_events.cpp
 * @brief Звук: движок AAudio, процедурные эффекты, динамическая музыка.
 */
#include "audio_events.h"
#include "../crafting/recipe.h"
#include "../world/block_types.h"
#include <algorithm>
#include <cmath>

namespace audio {

namespace {

// Подбор звука шага по типу блока.
SoundId footstepSoundForBlock(u16 id) {
    using namespace world;
    switch (id) {
        case GRASS:
        case DRY_GRASS: return SOUND_FOOTSTEP_GRASS;
        case SAND:   return SOUND_FOOTSTEP_SAND;
        case GRAVEL: return SOUND_FOOTSTEP_STONE;
        case SNOW:   return SOUND_FOOTSTEP_SAND;   // похоже
        case STONE:  return SOUND_FOOTSTEP_STONE;
        case BEDROCK:return SOUND_FOOTSTEP_STONE;
        case IRON_ORE:
        case GOLD_ORE: return SOUND_FOOTSTEP_STONE;
        case WOOD:
        case TRUNK:  return SOUND_FOOTSTEP_WOOD;
        case LEAVES: return SOUND_FOOTSTEP_GRASS;
        case WATER:  return SOUND_FOOTSTEP_WATER;
        case DIRT:   return SOUND_FOOTSTEP_DIRT;
        case ICE:    return SOUND_FOOTSTEP_STONE;
        default:     return SOUND_FOOTSTEP_DIRT;
    }
}

SoundId hitSoundForBlock(u16 id) {
    using namespace world;
    switch (id) {
        case STONE:
        case BEDROCK:
        case IRON_ORE:
        case GOLD_ORE:
        case GRAVEL:
        case ICE:      return SOUND_HIT_STONE;
        case WOOD:
        case TRUNK:
        case LEAVES:   return SOUND_HIT_WOOD;
        case SAND:
        case DIRT:
        case GRASS:    return SOUND_HIT_WOOD;   // глухой
        default:       return SOUND_HIT_WOOD;
    }
}

} // namespace

void AudioEvents::footstep(u16 blockId, const glm::vec3& worldPos, u32 step) {
    if (!engine_) return;
    SoundId id = footstepSoundForBlock(blockId);
    // Один вариант шага — по номеру шага источника (AUDIO-001): подряд
    // идущие шаги одного источника — разные. Общий счётчик на всех давал
    // шагам тарана между двумя шагами игрока тот же вариант, что у игрока.
    last_ = id;
    engine_->play3D(id, worldPos, 0.7f, false, step);
}

void AudioEvents::jump(const glm::vec3& worldPos) {
    if (!engine_) return;
    say3D(SOUND_JUMP, worldPos, 0.8f);
}

void AudioEvents::land(const glm::vec3& worldPos, f32 impactVelocity) {
    if (!engine_) return;
    f32 gain = std::clamp(std::abs(impactVelocity) / 12.f, 0.3f, 1.2f);
    say3D(SOUND_LAND, worldPos, gain);
}

void AudioEvents::swingLight(const glm::vec3& worldPos) {
    if (!engine_) return;
    say3D(SOUND_SWING_LIGHT, worldPos, 0.7f);
}

void AudioEvents::swingHeavy(const glm::vec3& worldPos) {
    if (!engine_) return;
    say3D(SOUND_SWING_HEAVY, worldPos, 0.8f);
}

void AudioEvents::hitFlesh(const glm::vec3& worldPos) {
    if (!engine_) return;
    say3D(SOUND_HIT_FLESH, worldPos, 0.9f);
}

void AudioEvents::hitBlock(u16 blockId, const glm::vec3& worldPos) {
    if (!engine_) return;
    SoundId id = hitSoundForBlock(blockId);
    say3D(id, worldPos, 0.8f);
}

void AudioEvents::arrowShoot(const glm::vec3& worldPos) {
    if (!engine_) return;
    say3D(SOUND_ARROW_SHOOT, worldPos, 0.75f);
}

void AudioEvents::arrowHit(const glm::vec3& worldPos) {
    if (!engine_) return;
    say3D(SOUND_ARROW_HIT, worldPos, 0.75f);
}

void AudioEvents::spellCast(const glm::vec3& worldPos, u8 /*damageType*/) {
    if (!engine_) return;
    say3D(SOUND_SPELL_CAST, worldPos, 0.8f);
}

void AudioEvents::spellHit(const glm::vec3& worldPos, u8 /*damageType*/) {
    if (!engine_) return;
    say3D(SOUND_SPELL_HIT, worldPos, 0.9f);
}

void AudioEvents::pickupItem() {
    if (!engine_) return;
    say(SOUND_PICKUP_ITEM, 0.7f);
}

void AudioEvents::pickupCoin() {
    if (!engine_) return;
    say(SOUND_PICKUP_COIN, 0.7f);
}

void AudioEvents::dropItem() {
    if (!engine_) return;
    say(SOUND_DROP_ITEM, 0.6f);
}

void AudioEvents::uiClick() {
    if (!engine_) return;
    say(SOUND_UI_CLICK, 0.6f);
}

void AudioEvents::uiBack() {
    if (!engine_) return;
    say(SOUND_UI_BACK, 0.6f);
}

void AudioEvents::uiError() {
    if (!engine_) return;
    say(SOUND_UI_ERROR, 0.7f);
}

void AudioEvents::playerHurt() {
    if (!engine_) return;
    say(SOUND_PLAYER_HURT, 0.9f);
}

void AudioEvents::heartbeat(f32 level) {
    if (!engine_) return;
    say(SOUND_HEARTBEAT, 0.55f + 0.4f * std::clamp(level, 0.f, 1.f));
}

void AudioEvents::playerDeath() {
    if (!engine_) return;
    say(SOUND_PLAYER_DEATH, 1.0f);
}

void AudioEvents::levelUp() {
    if (!engine_) return;
    say(SOUND_LEVEL_UP, 1.0f);
}

void AudioEvents::mobHurt(const glm::vec3& worldPos) {
    if (!engine_) return;
    say3D(SOUND_MOB_HURT, worldPos, 0.8f);
}

void AudioEvents::mobDeath(const glm::vec3& worldPos) {
    if (!engine_) return;
    say3D(SOUND_MOB_DEATH, worldPos, 0.9f);
}

void AudioEvents::mobAttack(const glm::vec3& worldPos) {
    if (!engine_) return;
    say3D(SOUND_MOB_ATTACK, worldPos, 0.7f);
}

void AudioEvents::guardHit(const glm::vec3& worldPos) {
    if (!engine_) return;
    say3D(SOUND_GUARD_HIT, worldPos, 0.8f);
}

void AudioEvents::guardBreak(const glm::vec3& worldPos) {
    if (!engine_) return;
    say3D(SOUND_GUARD_BREAK, worldPos, 0.95f);
}

void AudioEvents::parry(const glm::vec3& worldPos) {
    // Громче прочего: отбитый удар — событие, а не шорох.
    if (!engine_) return;
    say3D(SOUND_PARRY, worldPos, 1.0f);
}

void AudioEvents::setRain(f32 intensity) {
    if (!engine_) return;

    const f32 want = intensity < 0.f ? 0.f : (intensity > 1.f ? 1.f : intensity);

    // Петля заводится при первой же капле и глушится, когда дождь
    // кончился совсем. Держать её включённой в ясную погоду с нулевой
    // громкостью — значит занимать голос из шестидесяти четырёх
    // ничем.
    if (want <= 0.01f) {
        if (rainVoice_.valid()) {
            // С затуханием: дождь не обрывается, он стихает.
            engine_->stop(rainVoice_, 1.5f);
            rainVoice_ = VoiceHandle{};
        }
        rainGain_ = 0.f;
        return;
    }

    if (!rainVoice_.valid()) {
        rainVoice_ = engine_->play(SOUND_RAIN, 0.f, true);
        rainGain_ = 0.f;
    }
    if (!rainVoice_.valid()) return;

    // Громкость растёт не линейно: вдвое более сильный дождь звучит
    // далеко не вдвое громче.
    const f32 target = std::sqrt(want) * 0.85f;
    if (std::fabs(target - rainGain_) > 0.01f) {
        rainGain_ = target;
        engine_->setVoiceGain(rainVoice_, rainGain_);
    }
}

void AudioEvents::blockBreak(u16 blockId, const glm::vec3& worldPos) {
    if (!engine_) return;
    SoundId id = (blockId == world::STONE || blockId == world::IRON_ORE ||
                  blockId == world::GOLD_ORE)
        ? SOUND_HIT_STONE
        : SOUND_BLOCK_BREAK;
    say3D(id, worldPos, 0.8f);
}

void AudioEvents::blockPlace(u16 /*blockId*/, const glm::vec3& worldPos) {
    if (!engine_) return;
    say3D(SOUND_BLOCK_PLACE, worldPos, 0.7f);
}

void AudioEvents::craft(u16 stationBlock, crafting::Work work, const glm::vec3& worldPos) {
    if (!engine_) return;
    SoundId id = SOUND_CRAFT_HAND;
    switch (stationBlock) {
        case world::WORKBENCH:     id = SOUND_CRAFT_WORKBENCH; break;
        case world::ANVIL:         id = SOUND_CRAFT_ANVIL;     break;
        case world::ALCHEMY_TABLE: id = SOUND_CRAFT_ALCHEMY;   break;
        default:
            // Руками — то, что делают: тешут, жарят, вяжут, оббивают.
            switch (work) {
                case crafting::Work::Hew:   id = SOUND_CRAFT_HEW;   break;
                case crafting::Work::Roast: id = SOUND_CRAFT_ROAST; break;
                case crafting::Work::Bind:  id = SOUND_CRAFT_BIND;  break;
                default:                    break;
            }
            break;
    }
    say3D(id, worldPos, 0.9f);
}

void AudioEvents::repair(crafting::Work work, const glm::vec3& worldPos) {
    if (!engine_) return;
    // Латают тем, из чего сделано: сталь точат, кожу шьют, дерево
    // строгают, кремень оббивают.
    SoundId id = SOUND_REPAIR;
    switch (work) {
        case crafting::Work::Stitch: id = SOUND_REPAIR_STITCH; break;
        case crafting::Work::Plane:  id = SOUND_REPAIR_PLANE;  break;
        case crafting::Work::Knap:   id = SOUND_CRAFT_HAND;    break;
        default:                     break;
    }
    say3D(id, worldPos, 0.85f);
}

void AudioEvents::enchant(const glm::vec3& worldPos) {
    if (!engine_) return;
    say3D(SOUND_ENCHANT, worldPos, 0.9f);
}

void AudioEvents::eat() {
    if (!engine_) return;
    say(SOUND_EAT, 0.8f);
}

void AudioEvents::drink() {
    if (!engine_) return;
    say(SOUND_DRINK, 0.8f);
}

void AudioEvents::gather(const glm::vec3& worldPos) {
    if (!engine_) return;
    say3D(SOUND_GATHER, worldPos, 0.8f);
}

void AudioEvents::turnPage() {
    if (!engine_) return;
    say(SOUND_PAGE, 0.7f);
}

void AudioEvents::trade(const glm::vec3& worldPos) {
    if (!engine_) return;
    say3D(SOUND_TRADE, worldPos, 0.8f);
}

void AudioEvents::spill(const glm::vec3& worldPos) {
    if (!engine_) return;
    say3D(SOUND_SPILL, worldPos, 0.85f);
}

void AudioEvents::finisher(u8 form, const glm::vec3& worldPos) {
    if (!engine_) return;
    const u32 id = (u32)SOUND_FINISHER_BURST + form;
    // Добивание — самый сильный удар в игре: громче всего прочего.
    say3D(id <= (u32)SOUND_FINISHER_FLURRY ? (SoundId)id : SOUND_FINISHER_BURST, worldPos, 1.0f);
}

void AudioEvents::resonanceAwaken(const glm::vec3& worldPos) {
    if (!engine_) return;
    say3D(SOUND_RESONANCE_AWAKEN, worldPos, 1.0f);
}

void AudioEvents::resonanceStep() {
    if (!engine_) return;
    say(SOUND_RESONANCE_STEP, 0.45f);
}

void AudioEvents::resonanceReady() {
    if (!engine_) return;
    say(SOUND_RESONANCE_READY, 0.8f);
}

void AudioEvents::resonanceFirstRelease(const glm::vec3& worldPos) {
    if (!engine_) return;
    say3D(SOUND_RESONANCE_FIRST, worldPos, 1.0f);
}

void AudioEvents::say(SoundId id, f32 gain) {
    last_ = id;
    engine_->play(id, gain);
}

void AudioEvents::say3D(SoundId id, const glm::vec3& worldPos, f32 gain) {
    last_ = id;
    engine_->play3D(id, worldPos, gain);
}

} // namespace audio
