/**
 * @file player.cpp
 * @brief Игрок: ввод, движение, взаимодействие с миром и NPC.
 */
#include "player.h"
#include "../entity/creature_info.h"
#include "player_rig.h"
#include "gesture.h"
#include "../combat/projectile.h"
#include "../ecs/components.h"
#include "../content/stable_kinds.h"
#include "../content/random_streams.h"
#include "../sim/keyed_random.h"
#include "../combat/status_effects.h"
#include "../combat/focus.h"
#include "../combat/hurt_marks.h"
#include "../combat/hit_detection.h"
#include "../combat/spells.h"
#include "../progression/resource_regen.h"
#include "../items/gathering.h"
#include "../items/item_pickup.h"
#include "../items/item_use.h"
#include "../books/book.h"
#include "../items/throwable.h"
#include "../quests/quest.h"
#include "../npc/npc_ai.h"
#include "../mobs/mob_ai.h"
#include "../crafting/crafting.h"
#include "../world/block_types.h"
#include "../audio/audio_events.h"
#include "../world/particles.h"
#include "../world/start_marker.h"
#include "../world/cues.h"
#include <cmath>
#include <algorithm>
#include <vector>

// Звук финишера — по номеру формы: порядок звуков тот же, что у форм.
static_assert((u32)audio::SOUND_FINISHER_SWEEP - (u32)audio::SOUND_FINISHER_BURST ==
                      (u32)combat::FinisherForm::Sweep &&
                  (u32)audio::SOUND_FINISHER_FLURRY - (u32)audio::SOUND_FINISHER_BURST ==
                      (u32)combat::FinisherForm::Flurry &&
                  (u32)combat::FinisherForm::Burst == 0u,
              "звуки финишера — в порядке combat::FinisherForm");

namespace player {

// ============================================================
// init
// ============================================================
void Player::init(ecs::Registry& reg, const glm::vec3& spawnPos, u32 participant) {
    reg_ = &reg;
    entity_ = reg.create();
    reg.setStableId(entity_, ecs::keyedStableId(content::STABLE_PARTICIPANT, participant));

    ecs::Transform tf;
    tf.position = spawnPos;
    reg.add(entity_, tf);
    lastFooting_ = spawnPos;

    reg.add(entity_, ecs::Velocity{});

    // Ориентация и фаза шага — теми же компонентами, что у мобов и
    // NPC, и обновляются тем же проходом. У игрока не должно быть
    // своего способа поворачиваться: именно из таких «своих способов»
    // и вырастают расхождения.
    reg.add(entity_, ecs::Facing{ 0.f, 0.f, 12.f });
    reg.add(entity_, ecs::Gait{ 0.f, rig().strideLength });
    reg.add(entity_, ecs::Locomotion{});
    reg.add(entity_, Gesture{});
    reg.add(entity_, ecs::Health{100.f, 100.f, 1.f, 0.f});
    reg.add(entity_, ecs::Mana{80.f, 80.f, 3.f});
    reg.add(entity_, ecs::Stamina{100.f, 100.f, 10.f});
    // Утомление — только у игрока: мобы и жители не бегают марафонов
    // и не держат осаду, а лишний компонент в каждом из шести
    // десятков тел ничего не даёт.
    reg.add(entity_, ecs::Fatigue{});
    reg.add(entity_, ecs::Breath{ BREATH_SECONDS, BREATH_SECONDS, 0.f });

    ecs::Attributes attrs{};
    reg.add(entity_, attrs);


    ecs::Collider col;
    col.halfExtents = glm::vec3(0.30f, 0.90f, 0.30f);
    reg.add(entity_, col);

    reg.add(entity_, ecs::Kind{ecs::EntityKind::Player});
    reg.add(entity_, ecs::PlayerTag{});

    combat::Combatant cmb;
    cmb.faction  = combat::Faction::Player;
    cmb.radius   = 0.4f;
    cmb.height   = 1.8f;
    reg.add(entity_, cmb);

    // Руки пустые: игра начинается с нуля. Первое оружие — кулак
    // (combat::WEAPON_NONE бьёт по-настоящему), первое лезвие —
    // кремень из щебня.
    combat::EquippedWeapon eq;
    reg.add(entity_, eq);

    reg.add(entity_, combat::WeaponState{});
    reg.add(entity_, combat::ResonanceState{});
    reg.add(entity_, combat::StatusEffects{});
    reg.add(entity_, combat::GuardState{});
    reg.add(entity_, combat::FocusTarget{});
    // Куда смотреть, когда ударили со спины. Полоса цели отвечает на
    // «кого бью я», отметки урона — на «кто бьёт меня».
    reg.add(entity_, combat::HurtMarks{});

    progression::Progression prog{};
    prog.level = 1;
    prog.availableAttrPoints = 0;
    prog.derivedDirty = true;
    reg.add(entity_, prog);

    progression::SkillTree tree{};
    reg.add(entity_, tree);

    quests::QuestLog qlog{};
    reg.add(entity_, qlog);

    factions::Reputation rep{};
    reg.add(entity_, rep);

    npc::ActiveDialogue dlg{};
    reg.add(entity_, dlg);

    reg.add(entity_, progression::AttributeBuffs{});

    // Защита, парирование, финишер и рывок получают по ходу игры, а не
    // с начала (решение автора 8 октября 2026, «Первые пять минут»).
    reg.add(entity_, progression::Abilities{});
    // Прочитанные книги — пусто: книгу рецептов покупают в стартовой
    // деревне (ROADMAP 3.3.7).
    reg.add(entity_, books::Library{});

    // Точка возвращения по умолчанию — там, где начали. Иначе первая
    // же смерть до ближайшего колодца уносила бы в нулевые координаты.
    ecs::Respawn rp;
    rp.point = spawnPos;
    rp.set   = true;
    reg.add(entity_, rp);
    reg.add(entity_, player::DeathCount{});

    items::Inventory inv{};
    reg.add(entity_, inv);

    // Кошелёк пуст: первое золото — за добытое и проданное.
    items::Wallet wal{};
    reg.add(entity_, wal);

    equipped     = eq;
    weaponState  = combat::WeaponState{};
    resonance    = combat::ResonanceState{};
    statuses     = combat::StatusEffects{};
    combatant    = cmb;

    controller.setPosition(spawnPos);

    // Исходные тиры — сразу, а не на первом кадре: между init() и
    // первым update() репутация уже может уехать (загрузка сейва).
    resyncReputationBaseline();
}

// ============================================================
// Accessors
// ============================================================
progression::Progression* Player::progression() {
    return reg_ ? reg_->get<progression::Progression>(entity_) : nullptr;
}
progression::SkillTree* Player::skillTree() {
    return reg_ ? reg_->get<progression::SkillTree>(entity_) : nullptr;
}
ecs::Attributes* Player::attributes() {
    return reg_ ? reg_->get<ecs::Attributes>(entity_) : nullptr;
}
quests::QuestLog* Player::questLog() {
    return reg_ ? reg_->get<quests::QuestLog>(entity_) : nullptr;
}
factions::Reputation* Player::reputation() {
    return reg_ ? reg_->get<factions::Reputation>(entity_) : nullptr;
}
npc::ActiveDialogue* Player::activeDialogue() {
    return reg_ ? reg_->get<npc::ActiveDialogue>(entity_) : nullptr;
}
items::Inventory* Player::inventory() {
    return reg_ ? reg_->get<items::Inventory>(entity_) : nullptr;
}
items::Wallet* Player::wallet() {
    return reg_ ? reg_->get<items::Wallet>(entity_) : nullptr;
}

const progression::DerivedStats& Player::derived() const {
    static progression::DerivedStats defaultStats{};
    if (!reg_) return defaultStats;
    auto* prog = reg_->get<progression::Progression>(entity_);
    if (!prog) return defaultStats;
    return prog->derived;
}

u16 Player::selectedBlock() const {
    if (!reg_) return legacySelectedBlock;
    auto* inv = reg_->get<items::Inventory>(entity_);
    if (!inv) return legacySelectedBlock;

    const auto& s = inv->activeSlot();
    if (s.empty()) return 0;

    const auto& def = items::items().get(s.itemId);
    if (def.category != items::ItemCategory::Block) return 0;
    return def.payload.blockId;
}

void Player::setActiveHotbar(u8 idx) {
    if (!reg_) return;
    auto* inv = reg_->get<items::Inventory>(entity_);
    if (!inv) return;
    if (idx >= items::INV_HOTBAR_SLOTS) return;
    inv->activeHotbar = idx;
}

u64 Player::selfId() const { return reg_ ? reg_->stableId(entity_) : 0; }

items::UseResult Player::useItem(world::ChunkManager& world, u32 slotIndex) {
    if (!reg_) return items::UseResult::Failed;

    // Метательное уходит своим путём: ему нужны мир и взгляд.
    auto* inv = reg_->get<items::Inventory>(entity_);
    if (inv && slotIndex < items::INV_TOTAL_SLOTS) {
        const auto& st = inv->at(slotIndex);
        if (!st.empty() &&
            items::items().get(st.itemId).category ==
                items::ItemCategory::Throwable)
        {
            return items::throwItemFromSlot(*reg_, world, entity_, slotIndex,
                                            eyePosition(), aimDir_);
        }
    }

    // Что в ячейке — до применения: съеденное из неё уходит.
    const u16 itemId = inv && slotIndex < items::INV_TOTAL_SLOTS
        ? inv->at(slotIndex).itemId : (u16)items::ITEM_NONE;
    auto res = items::useItemFromSlot(*reg_, entity_, slotIndex);

    // Съеденное и выпитое слышно — каким путём ни применено: из сумки,
    // с пояса, кнопкой «Предмет» (ROADMAP 3.3.8).
    if (res == items::UseResult::Consumed) {
        const items::ItemCategory c = items::items().get(itemId).category;
        if (c == items::ItemCategory::Food)        world::soundFor(reg_, selfId(), world::Sound::Eat);
        else if (c == items::ItemCategory::Potion) world::soundFor(reg_, selfId(), world::Sound::Drink);
    }

    if (auto* eq = reg_->get<combat::EquippedWeapon>(entity_)) equipped = *eq;
    return res;
}

items::UseResult Player::tapHotbar(world::ChunkManager& world, u8 index) {
    if (!reg_ || index >= items::INV_HOTBAR_SLOTS) return items::UseResult::Failed;
    auto* inv = reg_->get<items::Inventory>(entity_);
    if (!inv) return items::UseResult::Failed;
    const bool again = inv->activeHotbar == index;
    setActiveHotbar(index);
    const u32 slot = items::INV_HOTBAR_OFFSET + index;
    const auto& st = inv->at(slot);
    if (st.empty()) return items::UseResult::Ok;
    const bool weapon = items::items().get(st.itemId).category == items::ItemCategory::Weapon;
    if (weapon || again) return useItem(world, slot);
    return items::UseResult::Ok;
}

bool Player::dropItem(u32 slotIndex) {
    if (!reg_) return false;
    glm::vec3 pos = controller.state().position + glm::vec3(0, 1.2f, 0);
    return items::dropItemFromSlot(*reg_, entity_, slotIndex, pos, aimDir_);
}

// ============================================================
// tryInteract
// ============================================================
namespace {
/// Отбор растений, которые рвут рукой, — для луча (plantOnRay).
bool pickableWant(world::FloraKind kind, u8 variant) { return items::plantPickable(kind, variant); }
} // namespace

void Player::updateLook(world::ChunkManager& world) {
    look_ = LookTarget{};
    if (!reg_ || dead) return;
    look_.block = mineTarget(world);
    look_.hasPlant = world.plantOnRay(aimOrigin(), aimDir_, INTERACT_REACH, &pickableWant, look_.plant);

    // Существо — ближайшее, в которое упирается луч прицела, и не за
    // стеной: дальше первого твёрдого блока на луче оно не цель.
    const glm::vec3 o = aimOrigin(), d = aimDir_;
    const physics::RayHit wall = physics::raycastVoxels(world, o, d, LOOK_RANGE);
    f32 best = wall.hit ? wall.distance : LOOK_RANGE;
    auto& cols = reg_->pool<ecs::Collider>();
    // Сущность — из пула, значит жива: её компоненты — прямо из их пулов,
    // без проверки сущности на каждом шаге (PERF-001); ответ тот же.
    auto& ais = reg_->pool<npc::NpcAI>();
    auto& mobTags = reg_->pool<mobs::MobTag>();
    auto& health = reg_->pool<ecs::Health>();
    auto& transforms = reg_->pool<ecs::Transform>();
    for (usize i = 0; i < cols.size(); ++i) {
        const ecs::Entity e = cols.entityAt((u32)i);
        if (e == entity_) continue;
        // Только существа: жители и твари, живые.
        const auto* ai = ais.get(e);
        if (!ai && !mobTags.get(e)) continue;
        if (ai && ai->state == npc::NpcAI::Dead) continue;
        if (const auto* hp = health.get(e); hp && hp->current <= 0.f) continue;
        const auto* tf = transforms.get(e);
        if (!tf) continue;
        const glm::vec3 h = cols.at((u32)i).halfExtents;
        const glm::vec3 mn = tf->position - glm::vec3(h.x, 0.f, h.z);
        const glm::vec3 mx = tf->position + glm::vec3(h.x, h.y * 2.f, h.z);
        const f32 t = physics::rayBox(o, d, mn, mx, best);
        if (t < 0.f || t >= best) continue;
        best = t;
        look_.entity = e;
        look_.entityDist = t;
    }
}

Player::InteractWith Player::interactWith(const LookTarget& t, f32 reach) {
    // Растение, которое рвут, само бывает целью добычи (ягодный куст):
    // тогда блок под прицелом — оно же, на том же расстоянии.
    constexpr f32 SAME = 1e-3f;
    const bool being = t.entity.valid() && t.entityDist <= reach &&
                       (!t.block.hit || t.entityDist <= t.block.distance);
    const bool plant = t.hasPlant && t.plant.dist <= reach &&
                       (!t.block.hit || t.plant.dist <= t.block.distance + SAME);
    if (being && (!plant || t.entityDist <= t.plant.dist)) return InteractWith::Being;
    if (plant) return InteractWith::Plant;
    if (t.block.hit && t.block.distance <= reach) return InteractWith::Block;
    return InteractWith::None;
}

void Player::tryInteract(ecs::Registry& reg, world::ChunkManager& world) {
    auto* dlg = reg.get<npc::ActiveDialogue>(entity_);
    if (!dlg) return;
    if (dlg->active) return;

    // Только то, что под прицелом и в досягаемости: житель, станок,
    // алтарь. Поиска по радиусу вокруг игрока больше нет (решение
    // автора 13 октября 2026). Существо ближе блока — оно и цель.
    const InteractWith with = interactWith(look_);
    if (with == InteractWith::Plant) {
        pickPlant(world);
        return;
    }
    if (with == InteractWith::Block) {
        const auto st = crafting::stationOfBlock(look_.block.blockType);
        if (st != crafting::StationType::None) {
            pendingUse_ = { UseKind::Craft, (u8)st };
            world::soundFor(reg_, selfId(), world::Sound::UiClick);
        } else if (look_.block.blockType == world::ENCHANT_ALTAR) {
            pendingUse_ = { UseKind::Altar, 0 };
            world::soundFor(reg_, selfId(), world::Sound::UiClick);
        }
    }
    if (with != InteractWith::Being) return;
    const ecs::Entity npcE = look_.entity;
    const auto* nai = reg.get<npc::NpcAI>(npcE);
    if (!nai || nai->state == npc::NpcAI::Dead) return;

    auto* tag = reg.get<npc::NpcTag>(npcE);
    if (!tag) return;
    const npc::NpcDef& def = npc::npcRegistry().get(tag->id);

    if (npc::startDialogue(reg, world, (u32)entity_, (u32)npcE, def.dialogueRoot)) {
        if (auto* ai = reg.get<npc::NpcAI>(npcE)) {
            ai->state = npc::NpcAI::Talk;
            ai->stateTime = 0.f;
        }
        // Phase 14: звук открытия диалога (используем UI-click).
        world::soundFor(reg_, selfId(), world::Sound::UiClick);
    } else {
        // Отказ тоже надо услышать — и прочесть почему (UXF-008):
        // житель, который не станет говорить с врагом деревни, иначе
        // неотличим от промаха пальцем.
        world::soundFor(reg_, selfId(), world::Sound::UiError);
        factions::ReputationTier tier = factions::ReputationTier::Neutral;
        pendingTalkRefusal = npc::talkRefusal(reg, (u32)entity_, (u32)npcE, &tier);
        refusalTier = tier;
    }
}

// ============================================================
// update / updateWithHash — thin wrappers над updateImpl
// ============================================================
void Player::update(world::ChunkManager& world,
                    const PlayerInput& input,
                    f32 dt,
                    f32 cameraYaw,
                    f32 cameraPitch)
{
    updateImpl(world, nullptr, input, dt, cameraYaw, cameraPitch);
}

void Player::updateWithHash(world::ChunkManager& world,
                            const combat::SpatialHash* hash,
                            const PlayerInput& input,
                            f32 dt,
                            f32 cameraYaw,
                            f32 cameraPitch)
{
    updateImpl(world, hash, input, dt, cameraYaw, cameraPitch);
}

// ============================================================
// updateImpl — основная логика
// ============================================================
void Player::updateImpl(world::ChunkManager& world,
                        const combat::SpatialHash* hash,
                        const PlayerInput& input,
                        f32 dt,
                        f32 cameraYaw,
                        f32 cameraPitch)
{
    if (!reg_) return;

    // ---- Смерть и возвращение ----
    //
    // До всего остального: мёртвый не ходит, не бьёт и не собирает
    // предметы, а лежит. Дать ему ещё кадр обычной жизни значило бы
    // показать труп, идущий по своим делам.
    tickDeath(world, dt);
    watchArmor();
    if (dead) {
        controller.update(world, physics::MoveInput{}, dt);
        look_ = LookTarget{};   // мёртвый никуда не смотрит
        // Смерть замах отменяет: иначе удар сорвался бы у колодца на
        // первом живом такте, а поза держалась бы всю смерть.
        cancelFinisher();
        // Флаги такта сбрасывает живая часть update, до которой мёртвый
        // не доходит. Не сбросить их здесь — и main читал бы «упал»,
        // «захлебнулся», «новый уровень» каждый такт до возвращения, а
        // журнал (3.3.5) повторял бы строку.
        lastFallDamage = 0.f;
        justDrowned = false;
        justLeveledUp = false;
        reputationChanged = false;
        newRespawnPoint = false;
        enteredLair = enteredVillage = false;
        return;
    }

    // ---- Производные характеристики → контроллер ----
    const auto& d = derived();
    controller.walkSpeed   = 4.5f * d.moveSpeedMult;
    controller.sprintSpeed = 7.5f * d.moveSpeedMult;
    controller.jumpVelocity = 9.0f * std::sqrt(std::max(0.1f, d.jumpHeightMult));

    // ---- Диалог блокирует движение / атаку ----
    auto* dlg = reg_->get<npc::ActiveDialogue>(entity_);
    const bool dialogueOpen = dlg && dlg->active;
    // Разговор замах отменяет: удар не ждёт его конца рядом с жителем.
    // Заговорить в замахе нельзя (ниже), так что это — на случай, если
    // разговор открыл кто-то другой.
    if (dialogueOpen) cancelFinisher();

    // ---- Направление движения ----
    const f32 cy = std::cos(cameraYaw);
    const f32 sy = std::sin(cameraYaw);
    const glm::vec3 fwd { sy, 0.f, cy };
    // Вектор «вправо» — это cross(fwd, up), ровно как его строит lookAt.
    // Здесь стояло (cos, 0, -sin), то есть ровно противоположное
    // направление, и шаг вбок уводил не в ту сторону.
    const glm::vec3 right { -cy, 0.f, sy };

    // moveAxis.y уже положителен «вперёд»: экранную ось джойстик
    // переворачивает у себя. Лишний минус здесь разворачивал ход назад.
    glm::vec3 wish = right * input.moveAxis.x + fwd * input.moveAxis.y;
    f32 len = glm::length(wish);
    if (len > 1.f) wish /= len;
    if (dialogueOpen) wish = glm::vec3(0);

    // ---- Защита ----
    //
    // Поднимается ДО движения, потому что движение от неё зависит.
    //
    // Держать её можно только со свободными руками: замах уже начат —
    // значит, закрыться нечем. Отдельного «опустить защиту, чтобы
    // ударить» при этом не нужно: атака выводит оружие из Idle, и
    // защита падает сама. Так нажатие атаки остаётся мгновенным.
    auto* wsNow = reg_->get<combat::WeaponState>(entity_);
    const bool handsFree = !wsNow || wsNow->phase == combat::WeaponState::Idle;

    // Оглушение спрашиваем у КОМПОНЕНТА, а не у копии `statuses`:
    // копия снимается в конце кадра, а оглушают игрока между
    // кадрами — в апдейте тварей. Разница в один кадр здесь и есть
    // разница между «защита упала» и «защита упала, но ещё разок
    // сработала».
    const auto* seNow = reg_->get<combat::StatusEffects>(entity_);
    const bool stunned = seNow && seNow->stunned();

    // Чего участник ещё не получил, того нет ни с кнопки, ни с
    // клавиши, ни с геймпада: проверка здесь, в симуляции, а не у
    // кнопок.
    const auto* ab = reg_->get<progression::Abilities>(entity_);
    auto knows = [ab](progression::Ability a) { return ab && ab->has(a); };

    const bool wantsGuard = input.blockHeld && !dialogueOpen && !dead &&
                            handsFree && !stunned &&
                            knows(progression::ABILITY_GUARD);

    // Смотрит защита ТУДА, КУДА СМОТРИТ КАМЕРА, а не куда идут ноги:
    // ecs::Facing у игрока догоняет направление ходьбы, и отступая
    // спиной он держал бы щит в сторону отступления.
    const glm::vec3 guardDir { fwd.x, 0.f, fwd.z };
    bool guarding = false;
    if (auto* g = reg_->get<combat::GuardState>(entity_)) {
        g->parryKnown = knows(progression::ABILITY_PARRY);
        g->tick(dt, wantsGuard, guardDir);
        guarding = g->up;
        // Копия для интерфейса снимается в конце кадра, вместе с
        // остальными: к тому времени по защите уже могли ударить.
    }

    // Со щитом наперевес не бегают. Это и есть постоянная цена
    // блока: держать его можно сколько угодно, но пока держишь — не
    // убежишь и не догонишь.
    if (guarding) wish *= combat::GUARD_SPEED_MULT;
    // Замедление (удар слизня): идёт медленнее, пока оно действует, —
    // тем же статусом, что замедляет тварей.
    if (seNow && seNow->slowTime > 0.f) wish *= std::clamp(1.f - seNow->slowAmount, 0.1f, 1.f);

    // ---- Оглушение ----
    //
    // Оглушённый игрок не ходит — ровно как оглушённая тварь. Раньше
    // стан на игроке не делал НИЧЕГО, кроме запрета атаковать:
    // накладывать его было некому, и это не замечалось. Пробитая
    // защита — первый в игре источник стана на игроке, и без этого
    // пробитие осталось бы словом без последствий.
    if (stunned) wish = glm::vec3(0.f);

    physics::MoveInput mi;
    mi.wishDir     = { wish.x, wish.z };
    mi.faceDir     = { fwd.x, fwd.z };
    mi.jumpPressed = input.jumpPressed && !dialogueOpen && !stunned;
    mi.jumpHeld    = input.jumpHeld && !dialogueOpen && !stunned;
    mi.crouch      = input.crouch;

    // ---- Бег ----
    //
    // Бег не стоил ничего: держи кнопку — и беги через весь мир.
    // Теперь он тратит выносливость, и тратит её только когда бег
    // ДЕЙСТВИТЕЛЬНО идёт: стоя на месте с зажатой кнопкой никто не
    // устаёт, а плывущему она и так не помогает.
    const bool wantsSprint = input.sprint && !dialogueOpen &&
                            !guarding && !stunned;
    const bool reallyRunning = wantsSprint && !winded_ &&
                               glm::length(mi.wishDir) > 0.1f &&
                               controller.state().onGround &&
                               !controller.state().inWater;
    if (reallyRunning)
        progression::consumeStamina(*reg_, entity_, SPRINT_STAMINA_PER_SEC * dt);
    if (auto* st = reg_->get<ecs::Stamina>(entity_)) {
        // Задохнулся — и не отдышится, пока не наберёт запас. Без
        // этого порога бег превращался бы в дрожь: выносливость
        // капает, кнопка снова срабатывает, и так каждый кадр.
        if (st->current <= 0.01f)               winded_ = true;
        else if (st->current >= SPRINT_RESUME)  winded_ = false;
    }
    mi.sprint = wantsSprint && !winded_;

    // ---- Рывок ----
    //
    // Выносливость снимается ЗДЕСЬ, а не в контроллере: физика не
    // знает ни о каких ресурсах, и знать не должна. Не хватило —
    // рывка просто не происходит, кнопка при этом ничего не тратит.
    // Рывок работает и из защиты: уйти перекатом из-под удара,
    // который нечем держать, — законный ответ, и отнимать его у
    // поднявшего щит незачем. Оглушённый не рвётся: на то и стан.
    mi.dashPressed = false;
    if (input.dashPressed && !dialogueOpen && !stunned &&
        knows(progression::ABILITY_DASH) &&
        controller.state().dashCooldown <= 0.f &&
        !controller.state().dashing())
    {
        if (progression::tryConsumeStamina(*reg_, entity_, DASH_STAMINA))
            mi.dashPressed = true;
    }

    // Запоминаем состояние до апдейта для детекта событий (land, jump).
    const bool wasOnGround = controller.state().onGround;
    const f32  prevVelY    = controller.state().velocity.y;

    // Phase 15: step-up/snap-down работают через controller.update.
    controller.update(world, mi, dt);
    {
        const auto& st = controller.state();
        if (st.onGround && !st.inWater && !st.inLava) lastFooting_ = st.position;
    }

    // ---- Печать вихря ----
    //
    // После движения, а не до: контроллер как раз обнулил падение,
    // приземлив игрока, — и подброс встаёт ровно на место посадки.
    // Горизонтальная скорость при этом сохраняется, поэтому порыв и
    // разгоняет: с разбегу он кидает вперёд, а не только вверх.
    if (reg_) {
        const f32 bounce = items::gustSealLiftAt(
            *reg_, controller.state().position, controller.state().velocity.y);
        if (bounce > 0.f) {
            controller.state().velocity.y = bounce;
            controller.state().onGround   = false;
            // Порыв принял падение целиком: для того печать и кладут.
            controller.state().landingDrop = 0.f;
            world::sound(reg_, world::Sound::Jump, controller.state().position);
        }
    }

    // ---- Детект событий после апдейта ----
    const bool isOnGround = controller.state().onGround;

    // Jump: если только что покинули землю и vy > 0
    if (wasOnGround && !isOnGround && controller.state().velocity.y > 0.5f) {
        world::sound(reg_, world::Sound::Jump, controller.state().position);
    }

    // Land: если только что приземлились и до этого падали вниз
    if (!wasOnGround && isOnGround && prevVelY < -2.f) {
        const glm::vec3 feet = controller.state().position;
        world::sound(reg_, world::Sound::Land, feet, prevVelY);

        // Пыль из-под ног — цветом ТОЙ ЗЕМЛИ, на которую упали.
        //
        // Приземление было единственным событием в игре, которое не
        // оставляло вообще ничего: ни звука мира, ни следа. Падение с
        // высоты и шаг со ступеньки выглядели одинаково.
        //
        // Проба на пять сантиметров ниже ступни, а не «блок под
        // floor(y)»: контроллер ставит ноги ровно на границу блоков,
        // и целая координата попадает то в опору, то в воздух над
        // ней.
        const i32 bx = (i32)std::floor(feet.x);
        const i32 by = (i32)std::floor(feet.y - 0.05f);
        const i32 bz = (i32)std::floor(feet.z);
        world::burst(reg_, world::landingBurstOf(feet, world.getVoxel(bx, by, bz), -prevVelY));
    }

    // ---- Удар о землю ----
    //
    // Падать было не больно: с любой высоты игрок приземлялся целым,
    // и пропасть работала лифтом вниз. Обрыв без этого — не опасность,
    // а декорация.
    //
    // Сколько стоит падение, считает контроллер (landingDrop): от
    // верха полёта, за вычетом того, что погасили вода и мягкая
    // опора. Здесь только цена в здоровье. Раньше вода сбрасывала
    // отсчёт целиком — и лужа по колено ловила падение с любой
    // высоты; теперь глубина гасит нырок постепенно, и не
    // успевший остановиться бьётся о дно.
    lastFallDamage = 0.f;
    {
        const auto& st = controller.state();
        const f32 dmgAmount = fallDamageFor(st.landingDrop);
        if (dmgAmount > 0.f) {
            combat::DamageInstance dmg;
            dmg.amount = dmgAmount;
            dmg.type   = combat::DamageType::Physical;
            dmg.targetEntity = (u32)entity_;
            dmg.sourceName   = "fall";
            lastFallDamage = combat::applyDamage(*reg_, entity_, dmg);
        }

        // Проломленная опора: листва, снег, солома, лёд, стекло
        // приняли удар и ушли из-под ног. Осколки её цвета и звук
        // слома — иначе игрок провалился бы сквозь крону молча.
        if (st.brokeBlock != 0) {
            world::broke(reg_, st.brokeCell, st.brokeBlock, glm::vec3(st.brokeCell) + glm::vec3(0.5f));
        }
    }

    // ---- Направление прицела ----
    //
    // От третьего лица прицел выше середины экрана (CROSSHAIR_RAISE):
    // луч прицела — луч камеры через него. Камера висит позади точки
    // на высоте thirdPersonHeight — на thirdPersonDistance, а у стены
    // ближе: там, где камера участника стоит (PlayerInput::cameraBoom),
    // а не знаем — по physics::cameraBoom, тому же правилу; луч
    // через поднятый прицел повёрнут вверх на угол и на глубине игрока
    // проходит выше этой точки на дальность · tg(угла) — оттуда он и
    // начинается.
    //
    // Взгляд почти отвесно вниз — подъём сходит на нет (AIM_DOWN_FROM):
    // поднятый луч из-за плеча падал перед героем, и блок под ноги было
    // не взять и не поставить.
    const f32 cp = std::cos(cameraPitch);
    const f32 sp = std::sin(cameraPitch);
    lookDir_ = { cp * sy, sp, cp * cy };
    aimDir_ = lookDir_;
    aimLift_ = glm::vec3(0.f);
    aimRaise_ = 0.f;
    if (cameraMode == CameraMode::ThirdPerson && thirdPersonAimRaise > 0.f) {
        const f32 t = std::clamp((AIM_DOWN_FROM - cameraPitch) / (AIM_DOWN_FROM - AIM_DOWN_FULL),
                                 0.f, 1.f);
        const f32 down = t * t * (3.f - 2.f * t);
        // Вверх не дальше отвеса: луч, перевалившийся через зенит,
        // смотрел бы за спину.
        const f32 raise = std::min(thirdPersonAimRaise * (1.f - down),
                                   std::max(0.f, 1.55f - cameraPitch));
        aimRaise_ = raise;
        const glm::vec3 up{ -sp * sy, cp, -sp * cy };
        aimDir_ = lookDir_ * std::cos(raise) + up * std::sin(raise);
        const glm::vec3 pivot = controller.state().position +
                                glm::vec3(0.f, thirdPersonHeight, 0.f);
        // Стрела — там, где камера участника стоит на самом деле (она
        // отходит от стены плавно); не знаем — по стене.
        const f32 boom = input.cameraBoom >= 0.f
                       ? input.cameraBoom
                       : physics::cameraBoom(world, pivot, -lookDir_, thirdPersonDistance);
        aimLift_ = up * (boom * std::tan(raise));
    }

    // Цель взгляда — тем же прицелом: обводка, подсказка и
    // взаимодействие ниже по такту.
    updateLook(world);

    // ---- Синхронизация ECS ----
    if (auto* tf = reg_->get<ecs::Transform>(entity_)) {
        tf->position = controller.state().position;
    }
    if (auto* lo = reg_->get<ecs::Locomotion>(entity_)) {
        // Опору знает контроллер. Угадывать её по вертикальной
        // скорости нельзя: в верхней точке прыжка она нулевая.
        lo->grounded = controller.state().onGround;
    }
    if (auto* v = reg_->get<ecs::Velocity>(entity_)) {
        v->linear = controller.state().velocity;
    }

    // ---- Interact ----
    if (auto* g = reg_->get<Gesture>(entity_)) {
        g->reach    = std::max(0.f, g->reach - dt / GATHER_GESTURE_S);
        // Миг остановки первого финишера — на вершине замаха: поза ждёт.
        if (g->finisherHold > 0.f && g->finisher <= 1.f - FINISHER_WINDUP_S / FINISHER_POSE_S)
            g->finisherHold = std::max(0.f, g->finisherHold - dt);
        else
            g->finisher = std::max(0.f, g->finisher - dt / FINISHER_POSE_S);
    }
    // В замахе финишера руки заняты: заговорить и подобрать — после удара.
    if (input.interactPressed && !dialogueOpen && !finisherPending_.active) {
        tryInteract(*reg_, world);
    }
    // Разговор, начатый этим же тактом, тоже держит руки: иначе финишер,
    // нажатый вместе с «поговорить», потратил бы шкалу, а следующий такт
    // отменил бы удар (повторная проверка PR #197).
    dlg = reg_->get<npc::ActiveDialogue>(entity_);
    const bool talking = dlg && dlg->active;

    // ---- Боевой апдейт ----
    if (!talking) {
        combat::CombatInput ci;
        // В замахе финишера руки заняты: обычный удар ждёт.
        ci.attackPressed = input.attackPressed && !finisherPending_.active;
        ci.attackHeld    = input.attackHeld && !finisherPending_.active;
        ci.finisherInput = input.finisherInput && knows(progression::ABILITY_FINISHER);

        glm::vec3 attackOrigin =
            controller.state().position + glm::vec3(0.f, 1.3f, 0.f);

        // Phase 14: звук замаха в момент входа в Windup.
        // Проверяем фазу до вызова updateCombat.
        auto* wsBefore = reg_->get<combat::WeaponState>(entity_);
        const auto phaseBefore = wsBefore ? wsBefore->phase
                                          : combat::WeaponState::Idle;

        // Phase 15: combat получает spatial hash.
        combat::updateCombat(world, *reg_, hash, entity_,
                             attackOrigin, aimDir_, ci, dt, lastAction);

        // Оружие тупится от работы: удар, пришедшийся в цель,
        // выстрел, заклинание из посоха. Промах не тупит, а руна
        // Древа — не вещь, её не износить.
        const auto* eqNow = reg_->get<combat::EquippedWeapon>(entity_);
        const u16 inHand = eqNow ? eqNow->weaponId : (u16)combat::WEAPON_NONE;
        if (lastAction.didMeleeHit || lastAction.didShoot ||
            (lastAction.didCastSpell && !combat::isTreeSpell(inHand)))
            wearWeapon(1);

        auto* wsAfter = reg_->get<combat::WeaponState>(entity_);
        const auto phaseAfter = wsAfter ? wsAfter->phase
                                        : combat::WeaponState::Idle;

        if (phaseBefore == combat::WeaponState::Idle &&
            phaseAfter == combat::WeaponState::Windup)
        {
            // Определяем "лёгкое" / "тяжёлое" оружие.
            const auto& wdef = combat::weapons().get(equipped.weaponId);
            if (wdef.windupTime > 0.20f) {
                world::sound(reg_, world::Sound::SwingHeavy, attackOrigin);
            } else {
                world::sound(reg_, world::Sound::SwingLight, attackOrigin);
            }
        }

        // Phase 14: звук попадания.
        if (lastAction.didMeleeHit && lastAction.hitCount > 0) {
            world::sound(reg_, world::Sound::HitFlesh, lastAction.hitPoint);

            // Толчок камеры по ВЕСУ оружия. Кинжал едва задевает
            // кадр, топор бьёт заметно — оружие отличается не только
            // числом урона, но и тем, как отзывается экран.
            const auto& wd = combat::weapons().get(equipped.weaponId);
            cameraShake_ += 0.10f + std::min(0.20f, wd.knockback * 0.045f);
            // Из засады (нож охотника, ROADMAP 3.2.11) — толчок как от
            // тяжёлого: лёгкий клинок вошёл в того, кто не ждал.
            if (lastAction.didAmbush) cameraShake_ += 0.15f;
        }

        if (lastAction.didShoot) {
            world::sound(reg_, world::Sound::ArrowShoot, attackOrigin);
        }
        if (lastAction.didCastSpell) {
            world::sound(reg_, world::Sound::SpellCast, attackOrigin, 0.f, (u32)((u8)equipped.enchant.id));
        }

        // ---- Финишер ----
        //
        // Тратится Резонанс КОМПОНЕНТА, а не копии для интерфейса:
        // копию в конце кадра переписывает компонент, и потраченное на
        // ней возвращалось бы — шкала оставалась полной, и финишер
        // бился бы снова с каждым нажатием.
        //
        // Замах (ROADMAP 3.4.1, раздел 8; решение автора 18 октября 2026):
        // шкала тратится сразу, удар — через FINISHER_WINDUP_S. В замахе
        // герой встаёт в позу формы, а свет Резонанса стягивается к
        // оружию — сходящиеся следы (раздел 22). Удар бьёт формой,
        // выбранной при нажатии, — смена оружия в замахе её не меняет.
        auto* rsNow = reg_->get<combat::ResonanceState>(entity_);
        if (ci.finisherInput && rsNow && rsNow->finisherReady && !finisherPending_.active) {
            const f32 spent = rsNow->consumeFinisher();
            if (spent > 0.f) {
                const combat::FinisherForm form =
                    combat::finisherFormOf(combat::weapons().get(equipped.weaponId));
                // Самый первый — достижение, а не открытая кнопка (3.4.1,
                // фаза 5; ответ автора 24 октября 2026): миг остановки на
                // вершине замаха и свет стягивается гуще и издалека.
                const auto* abF = reg_->get<progression::Abilities>(entity_);
                const bool first = abF && !abF->firstFinisherDone;
                const f32 windup = FINISHER_WINDUP_S + (first ? FIRST_FINISHER_HOLD_S : 0.f);
                finisherPending_ = PendingFinisher{ windup, spent * d.finisherDamageMult,
                                                    (u8)form, true, first };
                if (auto* g = reg_->get<Gesture>(entity_)) {
                    g->finisher     = 1.f;
                    g->finisherForm = (u8)form;
                    g->finisherHold = first ? FIRST_FINISHER_HOLD_S : 0.f;
                }
                combat::spawnConvergingTraces(reg_, attackOrigin, first ? 2.8f : 1.8f, windup, first ? 32 : 16,
                                              combat::RESONANCE_TRACE_COLOR,
                                              combat::RESONANCE_TRACE_COLOR2);
            }
        }
        if (finisherPending_.active) finisherPending_.left -= dt;
        if (finisherPending_.active && finisherPending_.left <= 0.f) {
            const f32 mult = finisherPending_.mult;
            const combat::FinisherForm form = (combat::FinisherForm)finisherPending_.form;
            const bool first = finisherPending_.first;
            finisherPending_ = PendingFinisher{};
            {

                // Форма — по оружию в руке (content/finishers.toml): разрез
                // меча дугой перед собой, удар топора в землю перед
                // собой, выпад копья полосой вдаль, тычок кинжала и
                // кулака вплотную, у стрелкового и магического — всплеск
                // вокруг. Вперёд — куда смотрит камера, по горизонтали:
                // наклон камеры не дальше ±1,5 рад, и горизонтальная часть
                // взгляда есть всегда. Поворот модели (ecs::Facing) не
                // годится: его двигает кадр, а не такт.
                const combat::WeaponDef& wdef =
                    combat::weapons().get(equipped.weaponId);
                const combat::FinisherDef& fd = combat::finisherDef(form);
                glm::vec3 fwd{ lookDir_.x, 0.f, lookDir_.z };
                fwd = glm::length(fwd) > 1e-4f ? glm::normalize(fwd) : glm::vec3(0.f, 0.f, 1.f);
                const glm::vec3 center = combat::finisherCenter(fd, attackOrigin, fwd);

                // Кандидаты — шаром, что заведомо накрывает зону формы;
                // кого задело — решает сама форма, с краем тела.
                std::vector<combat::HitTarget> nearby;
                combat::sphereHits(world, *reg_, hash, attackOrigin,
                                   fd.ahead + fd.reach + fd.width + 1.f,
                                   combat::Faction::Player,
                                   entity_,
                                   nearby);
                std::vector<combat::HitTarget> hits;
                for (const auto& h : nearby)
                    if (combat::finisherReaches(fd, attackOrigin, fwd, h.center, h.radius))
                        hits.push_back(h);

                for (const auto& h : hits) {
                    combat::DamageInstance dd{};
                    dd.amount       = wdef.baseDamage * mult * d.meleeDamageMult * fd.damage;
                    dd.type         = wdef.damageType;
                    dd.isCritical   = true;
                    dd.criticalMult = wdef.critMult + d.critDamageBonus;
                    dd.sourceEntity = (u32)entity_;
                    dd.targetEntity = (u32)h.entity;
                    // Добивание защиту не спрашивает — пробивает её
                    // (фехтовальщик, 3.2.7).
                    dd.breaksGuard  = true;
                    combat::applyDamage(*reg_, h.entity, dd);

                    if (auto* v = reg_->get<ecs::Velocity>(h.entity)) {
                        // От места удара; у полосы выпада — вперёд.
                        glm::vec3 kd = fd.width > 0.f ? fwd : h.center - center;
                        kd.y = 0.f;
                        const f32 l = glm::length(kd);
                        kd = l > 0.01f ? kd / l : fwd;
                        v->linear += kd * fd.push;
                        v->linear.y += fd.lift;
                    }
                }

                // Вспышки — по форме: полоса — вдоль взгляда, дуга — по
                // сектору, иначе — шар в месте удара.
                const u32 col = fd.color;
                if (fd.width > 0.f) {
                    for (i32 i = 1; i <= 4; ++i)
                        combat::spawnHitFx(*reg_, attackOrigin + fwd * (fd.reach * (f32)i / 4.f),
                                           col, 0.4f, 1.6f, 0.4f);
                } else if (fd.arc < 360.f) {
                    const f32 half = fd.arc * 0.5f * 0.01745329252f;
                    const glm::vec3 side{ fwd.z, 0.f, -fwd.x };
                    for (i32 i = 0; i <= 4; ++i) {
                        const f32 a = -half + 2.f * half * (f32)i / 4.f;
                        const glm::vec3 dir = fwd * std::cos(a) + side * std::sin(a);
                        combat::spawnHitFx(*reg_, attackOrigin + dir * (fd.reach * 0.7f),
                                           col, 0.4f, 1.8f, 0.4f);
                    }
                } else {
                    combat::spawnHitFx(*reg_, center, col, 0.6f, fd.reach * 0.65f, 0.45f);
                }
                // Удар в землю — комья из-под места удара.
                if (fd.ground) {
                    world::VoxelReader rd(world);
                    const glm::ivec3 cell{ (i32)std::floor(center.x),
                                           (i32)std::floor(controller.state().position.y) - 1,
                                           (i32)std::floor(center.z) };
                    const u16 under = rd.at(cell.x, cell.y, cell.z);
                    if (under != world::AIR && under != world::UNKNOWN &&
                        world::blocks().isSolid(under))
                        world::burst(reg_, world::blockBreakBurstOf(cell, under));
                }
                // Искры формы (раздел 22) — по её раскладке: вдоль полосы
                // выпада, веером по дуге, иначе — во все стороны из места
                // удара. Числа — content/finishers.toml.
                if (fd.sparks > 0) {
                    world::Burst b;
                    b.size = 0.08f; b.life = 0.55f; b.gravity = 5.f;
                    b.color = fd.color; b.color2 = fd.color2;
                    b.speed = fd.sparkSpeed;
                    if (fd.width > 0.f || fd.arc < 360.f) {
                        const f32 half = fd.width > 0.f ? 0.f : fd.arc * 0.5f * 0.01745329252f;
                        const glm::vec3 side{ fwd.z, 0.f, -fwd.x };
                        constexpr u32 POINTS = 4;
                        for (u32 i = 0; i < POINTS; ++i) {
                            const f32 k = ((f32)i + 0.5f) / (f32)POINTS;
                            const f32 a = -half + 2.f * half * k;
                            const glm::vec3 dir = fwd * std::cos(a) + side * std::sin(a);
                            b.origin = fd.width > 0.f ? attackOrigin + fwd * (fd.reach * k)
                                                      : attackOrigin + dir * (fd.reach * 0.7f);
                            b.dir = fd.width > 0.f ? fwd : dir;
                            b.spread = 0.35f;
                            b.count = std::max(1u, fd.sparks / POINTS);
                            world::burst(reg_, b);
                        }
                    } else {
                        b.origin = center;
                        b.dir = glm::vec3(0.f, 1.f, 0.f);
                        b.spread = 1.f;
                        b.count = fd.sparks;
                        world::burst(reg_, b);
                    }
                }
                // Свой звук у каждой формы — из места удара, и музыка на
                // миг стихает (раздел 21).
                world::sound(reg_, world::Sound::Finisher, center, 0.f, (u32)((u8)form));
                pendingMusicDuck = true;
                // Испытание кузнеца засчитывает высвобождение (3.4.1, фаза 4).
                quests::notifyFinisherReleased(*reg_, (u32)entity_);
                // Первый — свой аккорд поверх звука формы, толчок сильнее и
                // строка журнала голосом мира (фаза 5). Отмечается на ударе,
                // а не на нажатии: сорванный замах первым не считается.
                if (first)
                    if (auto* abF = reg_->get<progression::Abilities>(entity_)) {
                        abF->firstFinisherDone = true;
                        abF->firstReleaseFresh = true;
                        world::sound(reg_, world::Sound::ResonanceFirstRelease, center);
                        cameraShake_ += 0.25f;
                    }
                lastAction.hitCount = (i32)hits.size();
                // Добивание — самый сильный удар в игре, и кадр
                // обязан это сказать; сила — по форме.
                cameraShake_ += fd.shake;
            }
        }
    }

    // ---- Чем кончился удар по защите ----
    //
    // Звук и частицы у защиты свои и играются там же, где считается
    // сама защита. Сюда доходит только то, что знает один игрок:
    // насколько тряхнуть камеру и не пора ли объяснить парирование.
    if (auto* g = reg_->get<combat::GuardState>(entity_)) {
        const combat::GuardResult r = g->takeResult();
        if (r != combat::GuardResult::None) {
            switch (r) {
                case combat::GuardResult::Parried:
                    // Отбитый удар — лучшее, что может случиться в
                    // бою, и кадр обязан сказать это громче всего
                    // остального, кроме добивания.
                    cameraShake_ += 0.45f;
                    break;
                case combat::GuardResult::Broken:
                    cameraShake_ += 0.35f;
                    break;
                case combat::GuardResult::Blocked:
                    cameraShake_ += 0.16f;
                    // Заблокировал — значит, защита у него уже в
                    // руках, и про её вторую половину пора
                    // рассказать. До этого момента объяснять было
                    // нечего.
                    // Парировать он должен уже уметь: до урока стража
                    // объяснять вторую половину не о чем.
                    if (!parryHintShown_ && g->parryKnown) {
                        parryHintShown_  = true;
                        pendingParryHint = true;
                    }
                    break;
                default: break;
            }
        }
    }

    // ---- Резонанс открывается в бою ----
    //
    // Первое проявление — всплеск, когда Резонанс впервые отозвался на
    // удар; финишер — урок кузнеца после него (3.4.1, фаза 4), и урок
    // ждёт, когда первый бой позади (решение автора 8 октября 2026: в
    // первом бою — только всплеск, без финишера). Первый бой кончается
    // первым оружием от стража — с ним приходит защита, и без неё кузнец
    // об уроке не заговаривает (npc::startDialogue). Голыми руками шкала
    // доходит до предела за девять ударов подряд, ещё в бою у деревни, —
    // она только звенит. Отмечает симуляция; показывает представление
    // (takeAwakening, takeFresh).
    if (auto* abNow = reg_->get<progression::Abilities>(entity_)) {
        if (const auto* rs = reg_->get<combat::ResonanceState>(entity_)) {
            bool woke = false;
            if (rs->stack >= 1 && abNow->awaken()) {
                // Всплеск: свет, свой звук и толчок — мир отозвался на
                // удар (ROADMAP 3.4.1, раздел 21).
                const glm::vec3 at = controller.state().position + glm::vec3(0.f, 1.2f, 0.f);
                combat::spawnHitFx(*reg_, at, RESONANCE_AWAKENING_COLOR, 0.9f, 4.5f, 0.6f);
                world::sound(reg_, world::Sound::ResonanceAwaken, at);
                cameraShake_ += 0.3f;
                woke = true;
            }
            // Финишер открывает кузнец (3.4.1, фаза 4; ответ автора
            // 24 октября 2026): до его «Попробую» полная шкала только звенит.
            const bool full = rs->finisherReady;
            // Шкала слышна: ступень — тихий звон, полная при знакомом
            // финишере — два звона вверх. До первого проявления она
            // молчит, на такте проявления говорит всплеск.
            const u8 stack = (u8)std::max(0, rs->stack);
            if (abNow->resonanceAwoken && !woke) {
                if (full && !finisherFullSeen_ && abNow->has(progression::ABILITY_FINISHER))
                    world::soundFor(reg_, selfId(), world::Sound::ResonanceReady);
                else if (stack > resonanceStackSeen_)
                    world::soundFor(reg_, selfId(), world::Sound::ResonanceStep);
            }
            resonanceStackSeen_ = stack;
            finisherFullSeen_ = full;
        }
    }

    // ---- Синхронизация ECS → self ----
    if (auto* ws = reg_->get<combat::WeaponState>(entity_))    weaponState = *ws;
    if (auto* rs = reg_->get<combat::ResonanceState>(entity_)) resonance = *rs;
    if (auto* se = reg_->get<combat::StatusEffects>(entity_))  statuses = *se;
    if (auto* eq = reg_->get<combat::EquippedWeapon>(entity_)) equipped = *eq;

    // ---- Новый уровень: строкой журнала ----
    justLeveledUp = false;
    if (auto* prog = reg_->get<progression::Progression>(entity_)) {
        if (prog->pendingLevelUps > 0) {
            justLeveledUp = true;
            lastLevelGained = prog->level;
            prog->pendingLevelUps = 0;

            // Phase 14: звук level-up.
            world::soundFor(reg_, selfId(), world::Sound::LevelUp);
        }
    }

    // ---- Смерть, возвращение и колодцы ----
    //
    // Смерть считается ДО движения: мёртвый не ходит, а лежит, и
    // дать ему ещё кадр ходьбы значило бы показать труп, идущий по
    // своим делам.
    newRespawnPoint = false;
    wellTimer_ += dt;
    if (wellTimer_ >= 0.5f) { wellTimer_ = 0.f; noticeWell(world); }
    if (startHintWait_ > 0.f) startHintWait_ -= dt;
    else if (!startHintShown_ && !dead) noticeStartMarker();

    enteredLair = false;
    enteredVillage = false;
    tickBreath(dt);
    lairTimer_ += dt;
    if (lairTimer_ >= 0.5f) {
        lairTimer_ = 0.f;
        noticeLair(world);
        noticeVillage(world);
        // Руны заклинаний — по Древу: выученное появляется в поясе,
        // сброшенное уходит. Раз в полсекунды хватает с запасом:
        // между нажатием узла и первым броском проходит больше.
        if (const u16 rune = combat::syncSpellRunes(*reg_, entity_)) grantedRune = rune;
        if (auto* eq = reg_->get<combat::EquippedWeapon>(entity_)) equipped = *eq;
    }

    // ---- Смена тира репутации: строкой журнала ----
    reputationChanged = false;
    noticeReputationChange();

    // ---- Head bob ----
    const f32 hs = glm::length(glm::vec2(controller.state().velocity.x,
                                         controller.state().velocity.z));
    if (controller.state().onGround && hs > 0.5f) {
        bobPhase += dt * (hs * 1.7f);
        bobAmount = std::min(1.f, hs / controller.sprintSpeed) * 0.05f;
    } else {
        bobAmount *= std::exp(-dt * 8.f);
    }

    // Последним: к этому месту за кадр случилось всё, отчего бывает
    // больно, — удар твари, урон от падения, тик яда.
    noticeImpacts();

    // И всё, отчего меняется полоса цели: она движется от того же
    // урона, только с другой стороны.
    if (auto* f = reg_->get<combat::FocusTarget>(entity_))
        combat::tickFocus(*reg_, *f, dt);
}

// ============================================================
// Пространственные функции
// ============================================================
glm::vec3 Player::eyePosition() const {
    return controller.state().position + glm::vec3(0.f, firstPersonEye, 0.f);
}


void Player::zoomCamera(f32 factor) {
    if (!(factor > 0.f)) return;
    // Вид уже сменили этим щипком — дальше пальцы только дрожат.
    if (pinchSwitched_) return;
    if (cameraMode == CameraMode::FirstPerson) {
        // Приближать от первого лица некуда; отдаление — выход в третье.
        if (factor <= 1.f) return;
        cameraMode = CameraMode::ThirdPerson;
        thirdPersonDistance = CAM_DIST_MIN;
        pinchSwitched_ = true;
        return;
    }
    const f32 want = thirdPersonDistance * factor;
    if (want < CAM_DIST_MIN) {
        // Ближе метра камера не подходит; приближение сверх этого
        // копится, и раздвинутые ещё на 1/FP_PINCH_IN пальцы переводят
        // в глаза.
        pinchPast_ *= want / CAM_DIST_MIN;
        thirdPersonDistance = CAM_DIST_MIN;
        if (pinchPast_ < FP_PINCH_IN) {
            cameraMode = CameraMode::FirstPerson;
            pinchPast_ = 1.f;
            pinchSwitched_ = true;
        }
        return;
    }
    pinchPast_ = 1.f;
    thirdPersonDistance = std::min(want, CAM_DIST_MAX);
}

void Player::wheelCamera(i32 steps) {
    for (; steps > 0; --steps) {
        if (cameraMode == CameraMode::FirstPerson) return;
        if (thirdPersonDistance <= CAM_DIST_MIN) {
            cameraMode = CameraMode::FirstPerson;
            return;
        }
        thirdPersonDistance = std::max(thirdPersonDistance / WHEEL_ZOOM, CAM_DIST_MIN);
    }
    for (; steps < 0; ++steps) {
        if (cameraMode == CameraMode::FirstPerson) {
            cameraMode = CameraMode::ThirdPerson;
            thirdPersonDistance = CAM_DIST_MIN;
            continue;
        }
        thirdPersonDistance = std::min(thirdPersonDistance * WHEEL_ZOOM, CAM_DIST_MAX);
    }
}

f32 crosshairRaiseAngle(f32 fovDeg) {
    const f32 half = std::clamp(fovDeg, 20.f, 150.f) * 0.5f * 0.01745329252f;
    return std::atan(CROSSHAIR_RAISE * std::tan(half));
}

f32 Player::crosshairRaiseNow() const {
    if (cameraMode == CameraMode::FirstPerson) return 0.f;
    if (thirdPersonAimRaise <= 0.f) return CROSSHAIR_RAISE;
    // Смещение на экране — по тангенсу угла: tg(подъёма) = доля · tg(половины обзора).
    return CROSSHAIR_RAISE * std::tan(aimRaise_) / std::tan(thirdPersonAimRaise);
}

glm::vec3 Player::aimOrigin() const {
    const glm::vec3 feet = controller.state().position;
    return cameraMode == CameraMode::FirstPerson
         ? feet + glm::vec3(0.f, firstPersonEye, 0.f)
         : feet + glm::vec3(0.f, thirdPersonHeight, 0.f) + aimLift_;
}

physics::RayHit Player::targetBlock(world::ChunkManager& world, f32 reach) const {
    return physics::raycastVoxels(world, aimOrigin(), aimDir_, reach,
                                  physics::RayMode::Pick);
}

physics::RayHit Player::mineTarget(world::ChunkManager& world, bool* bush,
                                   world::ChunkManager::PlantHit* which) const {
    physics::RayHit hit = targetBlock(world);
    if (bush) *bush = false;
    // Куст — модель без блока, луч по блокам его не видит. Ближе блока —
    // цель он: с него обламывают ветки и его срезают, и цель зовётся
    // листвой — её звук и крошка.
    world::ChunkManager::PlantHit b;
    if (!world.plantOnRay(aimOrigin(), aimDir_, TARGET_REACH, &world::isBush, b) ||
        (hit.hit && b.dist >= hit.distance))
        return hit;
    if (which) *which = b;
    hit.hit       = true;
    hit.block     = b.cell;
    hit.blockType = world::LEAVES;
    hit.distance  = b.dist;
    // Грань — навстречу лучу по его главной оси.
    i32 axis = 0;
    for (i32 a = 1; a < 3; ++a)
        if (std::fabs(aimDir_[a]) > std::fabs(aimDir_[axis])) axis = a;
    hit.normal = glm::ivec3(0);
    hit.normal[axis] = aimDir_[axis] > 0.f ? -1 : 1;
    if (bush) *bush = true;
    return hit;
}

MineEvents Player::mine(world::ChunkManager& world, bool pressed, bool held, f32 dt) {
    MineEvents ev;
    mining.idle += dt;
    mineRefused = std::max(0.f, mineRefused - dt * 2.2f);

    // Отпустили кнопку: удар прервался, набитое пока помнится.
    const bool wasHeld = mining.holdTime > 0.f;
    if (!held || dead || !reg_) {
        if (wasHeld && mining.holdTime < MINE_TAP && mining.progress > 0.f)
            ev.shortTap = true;
        mining.active   = false;
        mining.holdTime = 0.f;
        if (mining.idle > MINE_FORGET) mining.progress = 0.f;
        return ev;
    }
    mining.holdTime += dt;

    bool onBush = false;
    world::ChunkManager::PlantHit bush;
    const physics::RayHit hit = mineTarget(world, &onBush, &bush);
    if (!hit.hit) {
        mining.active = false;
        return ev;
    }
    ev.block     = hit.block;
    ev.face      = hit.normal;
    ev.blockType = hit.blockType;

    // Другой блок — удар начинается заново: набитое по соседнему
    // камню этому не засчитывается.
    if (hit.block != mining.block || hit.blockType != mining.blockType ||
        mining.idle > MINE_FORGET)
    {
        // Удержание кнопки не прерывается: держат дальше после добытого
        // блока или ветки — это не «короткое касание», и подсказка
        // «держите кнопку» не к месту.
        const f32 hold = mining.holdTime;
        mining = Mining{};
        mining.block     = hit.block;
        mining.blockType = hit.blockType;
        mining.holdTime  = hold;
    }

    auto* inv = reg_->get<items::Inventory>(entity_);
    const auto* hand = reg_->get<combat::EquippedWeapon>(entity_);
    const items::HarvestPlan plan = inv && !onBush
        ? items::planHarvest(*inv, hand, hit.blockType)
        : items::HarvestPlan{};
    // Куст срезают топором или коротким клинком (ROADMAP 3.4.14).
    const items::HarvestPlan cut = inv && onBush
        ? items::planPlantCut(*inv, hand, bush.kind)
        : items::HarvestPlan{};
    // Ветки рукой (решение автора 13 октября 2026): с куста, который
    // нечем срезать, и с дерева, которое нечем рубить. Растение стоит,
    // ствол валит только топор.
    const bool cutting = onBush && cut.possible;
    const bool branch = (onBush && !cutting) || (hit.blockType == world::TRUNK && !plan.possible);
    if (!plan.possible && !branch && !cutting) {
        // Нечем. Говорим об этом один раз — на нажатии, а не каждый
        // кадр удержания.
        mining.active   = false;
        mining.progress = 0.f;
        if (pressed) {
            ev.refused  = true;
            ev.needTool = items::simplestToolFor(hit.blockType);
            mineRefused = 1.f;
        }
        return ev;
    }

    const f32 seconds = cutting ? cut.seconds
                      : !branch ? plan.seconds
                      : onBush  ? items::BUSH_BRANCH_SECONDS
                                : items::TREE_BRANCH_SECONDS;
    mining.active   = true;
    mining.idle     = 0.f;
    mining.seconds  = seconds;
    mining.toolItem = cutting ? cut.toolItem : branch ? items::ITEM_NONE : plan.toolItem;
    // Сменили инструмент посреди удара — набитая ДОЛЯ сохраняется,
    // остаток идёт уже с новой скоростью.
    mining.progress += dt / std::max(seconds, 1e-3f);

    mining.hitTimer -= dt;
    if (mining.hitTimer <= 0.f) {
        ev.hit = true;
        mining.hitTimer = MINE_HIT_PERIOD;
    }

    if (mining.progress >= 1.f || seconds <= MINE_INSTANT) {
        if (cutting) {
            ev.cut       = cutBush(world, bush, cut);
            ev.blockType = world::LEAVES;
        } else if (branch) {
            pullBranch(hit.block, hit.normal, onBush);
            ev.branch    = true;
            ev.fromBush  = onBush;
            ev.blockType = world::LEAVES;
        } else {
            harvest(world, hit, plan);
        }
        ev.broke = true;
        ev.hit   = false;
        const f32 hold = mining.holdTime;
        mining = Mining{};
        // Держат дальше — следующий блок начнёт считаться сам, без
        // «короткого касания» в конце.
        mining.holdTime = hold;
    }
    return ev;
}

u64 Player::harvestKey(const glm::ivec3& cell) const {
    // Ключ — добытчик, такт и место блока: одно и то же место в разные
    // такты даёт разное, а один и тот же удар — одно и то же у всех.
    const u64 where = ((u64)(u32)cell.x << 40) ^ ((u64)(u32)cell.y << 20) ^ (u64)(u32)cell.z;
    return reg_ ? sim::randomKey(reg_->sim().seed, content::RAND_HARVEST,
                                 reg_->stableId(entity_), reg_->sim().tick, where)
                : where;
}

u64 Player::regrowKey(const glm::ivec3& cell) const {
    const u64 where = ((u64)(u32)cell.x << 40) ^ ((u64)(u32)cell.y << 20) ^ (u64)(u32)cell.z;
    return reg_ ? sim::randomKey(reg_->sim().seed, content::RAND_REGROW, where, reg_->sim().tick)
                : where;
}

bool Player::cutBush(world::ChunkManager& world, const world::ChunkManager::PlantHit& bush,
                     const items::HarvestPlan& plan) {
    // Срезанный куст отрастает через пять суток мира (решение автора
    // 14 октября 2026); до того его нет и в сохранении.
    const f64 hold = items::plantRegrowSeconds(bush.kind, true, regrowKey(bush.cell));
    u8 was = 0;
    if (!world.editFlora(bush.cell.x, bush.cell.y, bush.cell.z, bush.kind, world::FLORA_GONE, hold,
                         &was) || was == world::FLORA_GONE)
        return false;
    std::vector<items::ItemStack> drops;
    items::plantCutDrops(bush.kind, was, drops, harvestKey(bush.cell));
    dropHarvest(glm::vec3(bush.cell) + glm::vec3(0.5f, 0.4f, 0.5f), drops, 1);
    if (plan.place == items::ToolPlace::Slot)         wearSlot(plan.slot, 1);
    else if (plan.place == items::ToolPlace::Wielded) wearWeapon(1);
    return true;
}

bool Player::pickPlant(world::ChunkManager& world) {
    if (!look_.hasPlant) return false;
    // Цель взгляда посчитана прошлым тактом: растение могли сорвать или
    // оно отросло. Переспрашиваем — то же место, тот же вид.
    world::ChunkManager::PlantHit p;
    if (!world.plantOnRay(aimOrigin(), aimDir_, INTERACT_REACH, &pickableWant, p) ||
        p.cell != look_.plant.cell || p.kind != look_.plant.kind)
        return false;
    const u8 after = items::plantAfterPick(p.kind, p.variant);
    const f64 hold = items::plantRegrowSeconds(p.kind, false, regrowKey(p.cell));
    u8 was = 0;
    if (!world.editFlora(p.cell.x, p.cell.y, p.cell.z, p.kind, after, hold, &was) || was != p.variant)
        return false;
    std::vector<items::ItemStack> drops;
    items::plantPickDrops(p.kind, p.variant, drops, harvestKey(p.cell));
    const glm::vec3 at = glm::vec3(p.cell) + glm::vec3(0.5f, 0.3f, 0.5f);
    dropHarvest(at, drops, 1);
    gathered_ = { true, p.kind, at };
    if (auto* g = reg_->get<Gesture>(entity_)) g->reach = 1.f;
    look_.hasPlant = false;
    return true;
}

void Player::dropHarvest(const glm::vec3& centre, const std::vector<items::ItemStack>& drops,
                         u32 felled) {
    if (!reg_) return;
    for (usize i = 0; i < drops.size(); ++i) {
        // Каждая доля добычи — своим прыжком: горсть из трёх
        // предметов, упавших в одну точку, читалась одним.
        const f32 a = (f32)i * 2.39996f;
        const f32 spread = i > 0 ? 0.9f : 0.f;
        const glm::vec3 v{ std::cos(a) * spread, 2.2f, std::sin(a) * spread };
        // Со срубленного дерева крона падает сверху, а не из пня.
        const glm::vec3 at = centre + glm::vec3(0.f, i > 0 && felled > 1 ? 1.f : 0.f, 0.f);
        items::spawnPickup(*reg_, at, drops[i], v);
    }
}

void Player::pullBranch(const glm::ivec3& cell, const glm::ivec3& face, bool bush) {
    std::vector<items::ItemStack> drops;
    items::branchDrops(bush, drops, harvestKey(cell));
    // Ветка падает у грани удара: из середины ствола — он стоит —
    // подбор её не достал бы.
    dropHarvest(glm::vec3(cell) + glm::vec3(0.5f) + glm::vec3(face) * 0.6f, drops, 1);
}

void Player::harvest(world::ChunkManager& world, const physics::RayHit& hit,
                     const items::HarvestPlan& plan)
{
    // У дерева рубится весь ствол разом (ChunkManager::setVoxel), и
    // древесины выходит по блоку ствола.
    const u32 felled = world.setVoxel(hit.block.x, hit.block.y, hit.block.z, world::AIR);
    if (hit.blockType == world::PROP_COBWEB) {
        webTorn = true;
        webTornAt = glm::vec3(hit.block) + glm::vec3(0.5f);
    }

    // Добычу роняем на землю, а не кладём прямо в сумку: так же
    // поступают мобы, и полный инвентарь не съедает добытое молча.
    // Подбирается она сама — лежащее рядом подтягивается к игроку
    // (items::updatePickups).
    std::vector<items::ItemStack> drops;
    items::harvestDrops(hit.blockType, felled, drops, harvestKey(hit.block));
    dropHarvest(glm::vec3(hit.block) + glm::vec3(0.5f), drops, felled);

    // Инструмент изнашивается блоком, который он взял. Рука — нет.
    if (plan.toolItem == items::ITEM_NONE) return;
    if (plan.place == items::ToolPlace::Slot)         wearSlot(plan.slot, 1);
    else if (plan.place == items::ToolPlace::Wielded) wearWeapon(1);
}

void Player::noticeWear(u16 itemId, u32 was, u32 left, u32 maxD) {
    if (maxD == 0) return;
    if (left == 0 && was > 0) { brokenItem = itemId; return; }
    // Десятая часть — предупреждение, один раз: на пересечении черты.
    if (left * 10 <= maxD && was * 10 > maxD) wornItem = itemId;
}

void Player::watchArmor() {
    auto* inv = reg_ ? reg_->get<items::Inventory>(entity_) : nullptr;
    if (!inv) return;
    for (u32 i = 0; i < items::INV_ARMOR_SLOTS; ++i) {
        const items::ItemStack& s = inv->at(items::INV_ARMOR_OFFSET + i);
        const u16 id   = s.empty() ? (u16)items::ITEM_NONE : s.itemId;
        const u32 left = s.wears() ? s.durability() : 0u;
        // Та же вещь, и прочности убыло — удар. Другая вещь (надели,
        // сняли, починили) — просто запоминаем.
        if (id != items::ITEM_NONE && id == armorItem_[i] && left < armorLeft_[i])
            noticeWear(id, armorLeft_[i], left, s.def().maxDurability);
        armorItem_[i] = id;
        armorLeft_[i] = left;
    }
}

void Player::wearSlot(u32 slot, u16 amount) {
    if (!reg_) return;
    auto* inv = reg_->get<items::Inventory>(entity_);
    if (!inv || slot >= items::INV_TOTAL_SLOTS) return;
    items::ItemStack& s = inv->at(slot);
    if (!s.wears()) return;
    const u32 was = s.durability();
    items::wearStack(s, amount);
    noticeWear(s.itemId, was, s.durability(), s.def().maxDurability);
}

void Player::wearWeapon(u16 amount) {
    if (!reg_) return;
    auto* eq = reg_->get<combat::EquippedWeapon>(entity_);
    if (!eq || eq->weaponId == combat::WEAPON_NONE) return;
    const u32 maxD = items::wieldedMaxDurability(*eq);
    if (maxD == 0) return;
    const u16 itemId = items::items().itemForWeapon(eq->weaponId);
    const u32 was = eq->wear >= maxD ? 0u : maxD - eq->wear;
    if (!items::wearWielded(*eq, amount)) {
        noticeWear(itemId, was, maxD - eq->wear, maxD);
        equipped = *eq;
        return;
    }
    noticeWear(itemId, was, 0, maxD);

    // Сломанным не дерутся: оружие уходит из руки в сумку — чинить,
    // — а рука остаётся с кулаком. Иначе в руке был бы меч, который
    // бьёт как кулак, и понять, почему, было бы не по чему.
    items::ItemStack back;
    back.itemId  = itemId;
    back.count   = 1;
    back.enchant = eq->enchant;
    back.wear    = eq->wear;
    *eq = combat::EquippedWeapon{};
    equipped = *eq;
    // Поломка фазы Резонанса не стоит (уточнение автора 31 октября 2026,
    // COMBAT-002): рука с кулаком — не смена оружия игроком.
    if (auto* rs = reg_->get<combat::ResonanceState>(entity_)) rs->weaponOf = eq->weaponId;
    auto* inv = reg_->get<items::Inventory>(entity_);
    const items::AddResult r = inv ? inv->addStack(back) : items::AddResult{ 0, 1 };
    if (r.leftover > 0)
        items::spawnPickup(*reg_, controller.state().position + glm::vec3(0.f, 0.8f, 0.f),
                           back, glm::vec3(0.f, 2.f, 0.f));
}

bool Player::tryPlaceBlock(world::ChunkManager& world, u16 blockType) {
    if (blockType == 0) return false;
    auto hit = targetBlock(world);
    if (!hit.hit) return false;

    glm::ivec3 np = hit.block + hit.normal;
    if (np.y < 0 || np.y >= world::CHUNK_SIZE_Y) return false;
    if (world.getVoxel(np.x, np.y, np.z) != world::AIR) return false;

    const glm::vec3 pmin = controller.box.min(controller.state().position);
    const glm::vec3 pmax = controller.box.max(controller.state().position);
    const glm::vec3 bmin{ (f32)np.x,        (f32)np.y,        (f32)np.z };
    const glm::vec3 bmax{ (f32)np.x + 1.f,  (f32)np.y + 1.f,  (f32)np.z + 1.f };

    const bool overlap = !(bmax.x <= pmin.x || bmin.x >= pmax.x ||
                           bmax.y <= pmin.y || bmin.y >= pmax.y ||
                           bmax.z <= pmin.z || bmin.z >= pmax.z);
    if (overlap) return false;

    world.setVoxel(np.x, np.y, np.z, blockType);

    // Блок брался из ниоткуда: selectedBlock() читал активную ячейку
    // пояса и ничего из неё не списывал — стопка не таяла никогда.
    // Списываем ровно ту ячейку, из которой блок и был взят, и только
    // если она и правда держит этот блок.
    consumePlacedBlock(blockType);
    return true;
}

void Player::resyncReputationBaseline() {
    if (!reg_) return;
    auto* rep = reg_->get<factions::Reputation>(entity_);
    if (!rep) return;
    for (u8 i = 0; i < (u8)factions::FactionId::Count; ++i)
        prevRepTiers_[i] = rep->tier((factions::FactionId)i);
    repTiersKnown_ = true;
}

void Player::cancelFinisher() {
    finisherPending_ = PendingFinisher{};
    if (reg_)
        if (auto* g = reg_->get<Gesture>(entity_)) {
            g->finisher = 0.f;
            g->finisherHold = 0.f;
        }
}

void Player::noticeStartMarker() {
    if (!reg_) return;
    const auto* sm = reg_->service<world::StartMarker>();
    const auto* rp = reg_->get<ecs::Respawn>(entity_);
    if (!sm || !rp) return;
    const world::StartHint h = world::startHintFor(*sm, rp->point, controller.state().position);
    if (h == world::StartHint::None) return;
    startHintShown_  = true;
    pendingStartHint = h;
}

void Player::noticeWell(world::ChunkManager& world) {
    if (!reg_) return;
    auto* rp = reg_->get<ecs::Respawn>(entity_);
    if (!rp) return;

    const glm::vec3 p = controller.state().position;
    auto touches = [&p](const glm::ivec3& center, f32 dist) {
        const f32 ddx = (f32)center.x + 0.5f - p.x;
        const f32 ddz = (f32)center.z + 0.5f - p.z;
        return ddx * ddx + ddz * ddz <= dist * dist;
    };
    auto bind = [&](const glm::vec3& spot) {
        const glm::vec3 d = spot - rp->point;
        if (glm::dot(d, d) < 1.f) return;   // этот уже запомнен
        rp->point = spot;
        rp->set   = true;
        newRespawnPoint = true;
        world::soundFor(reg_, selfId(), world::Sound::UiClick);
    };

    // Полевой колодец у точки появления — тем же правилом: подошёл —
    // он и вернёт. Знак — факт мира, сервис реестра (world/start_marker.h).
    if (const auto* sm = reg_->service<world::StartMarker>();
        sm && sm->kind == world::StartMarkerKind::FieldWell &&
        touches(sm->at, FIELD_WELL_TOUCH_DIST)) {
        bind(sm->respawn);
        return;
    }

    const i32 sx = (i32)std::floor(p.x / (f32)world::SUPER_CHUNK_BLOCKS);
    const i32 sz = (i32)std::floor(p.z / (f32)world::SUPER_CHUNK_BLOCKS);

    // Девять супер-чанков: деревня большая, её колодец может лежать
    // в соседней ячейке от той, в которой стоит игрок.
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            const world::VillageSite v = world::villageAt(
                sx + dx, sz + dz, world.seed(), &world.generator());
            if (!v.exists || !touches(v.center, WELL_TOUCH_DIST)) continue;

            // Возвращаемся НА край колодца, а не в него: в середине
            // вода, и респаун туда был бы падением в воду.
            bind({ (f32)v.center.x + 2.5f, (f32)v.center.y + 1.f, (f32)v.center.z + 0.5f });
            return;
        }
}

void Player::noticeLair(world::ChunkManager& world) {
    const glm::vec3 p = controller.state().position;
    const world::LairSite l = world::lairCovering(
        (i32)std::floor(p.x), (i32)std::floor(p.z),
        world.seed(), &world.generator());

    // Событие — это СМЕНА рода, а не нахождение внутри. Иначе
    // сообщение повторялось бы каждые полсекунды всё время, что
    // игрок стоит в логове.
    if (l.kind == lairKind) return;
    lairKind = l.kind;
    if (l.kind == world::LairKind::None) return;

    enteredLair = true;
    world::soundFor(reg_, selfId(), world::Sound::UiClick);
}

void Player::tickBreath(f32 dt) {
    justDrowned = false;
    if (!reg_) return;
    auto* br = reg_->get<ecs::Breath>(entity_);
    if (!br) return;

    // Под водой — голова, а не ноги. По пояс в реке не задыхаются.
    if (!controller.state().submerged) {
        br->current = std::min(br->max,
            br->current + br->max * dt / BREATH_REFILL_SECONDS);
        br->chokeTimer = 0.f;
        return;
    }

    if (br->current > 0.f) {
        br->current = std::max(0.f, br->current - dt);
        return;
    }

    // Воздух кончился. Урон глотками, а не потоком: тонущий должен
    // успеть всплыть, а не умереть за полсекунды.
    br->chokeTimer += dt;
    if (br->chokeTimer < DROWN_INTERVAL) return;
    br->chokeTimer = 0.f;

    combat::DamageInstance dmg;
    dmg.amount       = DROWN_DAMAGE;
    dmg.type         = combat::DamageType::Physical;
    dmg.targetEntity = (u32)entity_;
    dmg.sourceName   = "drown";
    // Захлёб бьёт мимо неуязвимости после удара: иначе получивший по
    // голове тонул бы бесплатно.
    if (auto* hp = reg_->get<ecs::Health>(entity_)) hp->invulnTime = 0.f;
    combat::applyDamage(*reg_, entity_, dmg);
    justDrowned = true;
}

void Player::noticeVillage(world::ChunkManager& world) {
    const glm::vec3 p = controller.state().position;
    const i32 sx = (i32)std::floor(p.x / (f32)world::SUPER_CHUNK_BLOCKS);
    const i32 sz = (i32)std::floor(p.z / (f32)world::SUPER_CHUNK_BLOCKS);

    // Деревня считается «той, в которой стоим», в сорока блоках от
    // колодца: кольцо домов кончается на тридцати пяти, и за ним
    // деревня уже позади.
    constexpr f32 IN_VILLAGE = 40.f;

    world::VillageStyle found = world::VillageStyle::Count;
    for (i32 dz = -1; dz <= 1 && found == world::VillageStyle::Count; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            const world::VillageSite v = world::villageAt(
                sx + dx, sz + dz, world.seed(), &world.generator());
            if (!v.exists) continue;
            const f32 ddx = (f32)v.center.x - p.x;
            const f32 ddz = (f32)v.center.z - p.z;
            if (ddx * ddx + ddz * ddz > IN_VILLAGE * IN_VILLAGE) continue;
            found = v.style;
            break;
        }

    // Событие — СМЕНА, а не нахождение: иначе игрок слушал бы про
    // деревню каждые полсекунды всё время, что по ней ходит.
    if (found == villageStyle) return;
    villageStyle = found;
    if (found == world::VillageStyle::Count) return;
    enteredVillage = true;
}

void Player::noteDeath() {
    DeathNote n;
    n.gold = lostGold;
    n.xp = lostXp;
    n.burned = burnedGold;
    // Причина — по тому, что уже известно телу, без новой игровой
    // логики: удушье и удар о землю прошлого такта — его же флаги
    // (сброс — после этой проверки), удар — последний бьющий; бьющего
    // нет — вид урона, а не выдуманный бьющий.
    const auto* se = reg_->get<combat::StatusEffects>(entity_);
    using C = DeathNote::Cause;
    if (justDrowned) {
        n.cause = C::Drowning;
    } else if (lastFallDamage > 0.f) {
        n.cause = C::Fall;
    } else if (se && se->lastHitSource != 0 && reg_->fromId(se->lastHitSource).valid() &&
               reg_->alive(reg_->fromId(se->lastHitSource))) {
        n.cause = C::Creature;
        n.who = entity::creatureName(*reg_, reg_->fromId(se->lastHitSource));
        if (n.who.empty()) n.cause = C::Unknown;
    } else if (se && (se->poisonTime > 0.f || se->burnTime > 0.f)) {
        // Добил яд или огонь, а бьющего уже нет (ожог и яд идут мимо
        // applyDamage, последний удар — прошлый): вид урона по статусу.
        n.cause = se->poisonTime > 0.f ? C::Poison : C::Fire;
    } else if (se) {
        switch (se->lastHitType) {
            case combat::DamageType::Fire:      n.cause = C::Fire; break;
            case combat::DamageType::Frost:     n.cause = C::Frost; break;
            case combat::DamageType::Lightning: n.cause = C::Lightning; break;
            case combat::DamageType::Poison:    n.cause = C::Poison; break;
            case combat::DamageType::Arcane:    n.cause = C::Arcane; break;
            default:                            n.cause = C::Unknown; break;
        }
    }
    const auto* sm = reg_->service<world::StartMarker>();
    const auto* rp = reg_->get<ecs::Respawn>(entity_);
    if (sm && rp) n.back = world::returnPlaceFor(*sm, rp->point);
    deathNote = std::move(n);
}

void Player::tickDeath(world::ChunkManager& world, f32 dt) {
    if (!reg_) return;
    auto* hp = reg_->get<ecs::Health>(entity_);
    if (!hp) return;

    justDied = justRespawned = false;

    if (!dead) {
        // Павший (combat::Slain) мёртв, даже если в том же такте его
        // подлечило: вампиризм стрелы, долетевшей после удара твари,
        // не поднимает убитого. Иначе метка оставалась на живом, и
        // applyDamage больше не ранил его ничем (INTEG-004).
        if (hp->current > 0.f && !reg_->has<combat::Slain>(entity_)) return;
        hp->current = std::min(hp->current, 0.f);
        dead       = true;
        deathTimer = DEATH_DELAY;
        justDied   = true;
        if (auto* dc = reg_->get<player::DeathCount>(entity_)) {
            ++dc->value;
            dc->fallen = true;
            dc->fallenFor = 0.f;
        }

        // ---- Цена поражения ----
        //
        // До этого смерть не стоила ничего: через две секунды игрок
        // оказывался у колодца с полными полосами. Она была даже
        // ПОЛЕЗНА — быстрый способ вернуться домой и подлечиться.
        // А значит, замах, от которого можно уйти, выносливость,
        // парирование и рывок не имели ставки. Из чего она теперь
        // состоит — см. DeathCost.
        auto* wal  = reg_->get<items::Wallet>(entity_);
        auto* prog = reg_->get<progression::Progression>(entity_);
        const DeathCost cost = deathCostFor(wal ? wal->gold : 0,
                                            prog ? prog->xpWithinLevel() : 0);

        // Прошлый узелок пропадает. Иначе смерть по дороге за ним не
        // стоила бы ничего сверх новой половины, а узелки копились бы
        // по миру, и вернуть их можно было бы когда-нибудь потом.
        lostGold = lostXp = burnedGold = 0;
        // Сгорает только СВОЙ прежний узелок: добыча босса, клад, нож
        // охотника и узелок другого участника ждут дальше (INTEG-005).
        const u64 self = reg_->stableId(entity_);
        {
            auto& pool = reg_->pool<items::ItemPickup>();
            std::vector<ecs::Entity> old;
            for (usize i = 0; i < pool.size(); ++i) {
                const ecs::Entity e = pool.entityAt((u32)i);
                const auto* pk = pool.get(e);
                if (!pk || pk->deathOf == 0 || pk->deathOf != self) continue;
                burnedGold += pk->currencyAmount;
                old.push_back(e);
            }
            for (ecs::Entity e : old) reg_->destroy(e);
        }

        if (wal && cost.gold > 0 && wal->spend(cost.gold)) {
            items::ItemStack drop{};
            drop.itemId = items::ITEM_GOLD_COIN;
            drop.count  = (u16)(cost.gold > 9999 ? 9999 : cost.gold);

            // В лаве и за краем мира узелок не ляжет: он ложится туда,
            // где игрок стоял в последний раз.
            const auto& st = controller.state();
            const glm::vec3 at = (st.inLava || st.position.y < 1.f)
                               ? lastFooting_ : st.position;
            const ecs::Entity e = items::spawnPickup(
                *reg_, at + glm::vec3(0.f, 0.6f, 0.f),
                drop, glm::vec3(0.f, 2.f, 0.f));
            if (auto* pk = reg_->get<items::ItemPickup>(e)) {
                pk->waits = true;
                pk->deathOf = self;
                pk->currencyAmount = cost.gold;
            }
            lostGold = cost.gold;
        }

        if (prog && cost.xp > 0) {
            prog->xp -= cost.xp;
            lostXp = cost.xp;
        }
        noteDeath();
        return;
    }

    deathTimer -= dt;
    if (auto* dc = reg_->get<player::DeathCount>(entity_)) dc->fallenFor = DEATH_DELAY - deathTimer;
    if (deathTimer > 0.f) return;
    respawn(world);
}

void Player::placeAt(const glm::vec3& to) {
    controller.setPosition(to);
    if (!reg_) return;
    if (auto* tf = reg_->get<ecs::Transform>(entity_)) tf->position = to;
    if (auto* v = reg_->get<ecs::Velocity>(entity_)) v->linear = glm::vec3(0.f);
}

void Player::respawn(world::ChunkManager& world) {
    auto* hp = reg_ ? reg_->get<ecs::Health>(entity_) : nullptr;
    if (!hp) return;
    // ---- Возвращение ----
    const auto* rp = reg_->get<ecs::Respawn>(entity_);
    glm::vec3 to = rp && rp->set ? rp->point : controller.state().position;

    // Если под точкой ничего нет — мир мог не догрузиться, — ставим
    // на поверхность по генератору: провалиться сквозь пол хуже, чем
    // появиться на метр выше.
    world::VoxelReader rd(world);
    if (rd.at((i32)std::floor(to.x), (i32)std::floor(to.y) - 1,
              (i32)std::floor(to.z)) == world::UNKNOWN)
    {
        to.y = (f32)world.generator().standHeight((i32)std::floor(to.x),
                                                    (i32)std::floor(to.z)) + 1.f;
    }

    // И сущность — сразу, а не с первого обновления тела: запись до
    // него (загрузка паузы смерти и тут же свёрнутое приложение) несла
    // бы место гибели с полным здоровьем (проверяющий, 1 ноября 2026);
    // и кадр не тянул бы модель от места гибели.
    placeAt(to);
    hp->current = hp->max;
    if (auto* m = reg_->get<ecs::Mana>(entity_))    m->current = m->max;
    if (auto* st = reg_->get<ecs::Stamina>(entity_)) st->current = st->max;
    // Вернувшийся возвращается ОТДОХНУВШИМ. Иначе смерть в затяжном
    // бою оставляла бы игрока вымотанным у колодца — наказание за
    // наказание.
    if (auto* fg = reg_->get<ecs::Fatigue>(entity_)) *fg = ecs::Fatigue{};
    if (auto* br = reg_->get<ecs::Breath>(entity_)) {
        br->current = br->max;
        br->chokeTimer = 0.f;
    }
    winded_ = false;
    if (auto* se = reg_->get<combat::StatusEffects>(entity_)) *se = {};
    // Вернувшийся — снова цель (combat::Slain, INTEG-004).
    reg_->remove<combat::Slain>(entity_);
    if (auto* dc = reg_->get<player::DeathCount>(entity_)) {
        dc->fallen = false;
        dc->fallenFor = 0.f;
    }

    dead          = false;
    deathTimer    = 0.f;
    justRespawned = true;
}

DeathCost deathCostFor(u64 carriedGold, u64 xpIntoLevel) {
    DeathCost c;
    // Половина, а не всё: отнять всё значило бы сделать смерть
    // катастрофой и подтолкнуть к перезагрузке вместо игры.
    c.gold = carriedGold / 2;
    // Пятая часть набранного НА ЭТОМ уровне — не больше: уровень
    // смертью не отнимается.
    c.xp   = xpIntoLevel / 5;
    return c;
}

void Player::clearDeathState(world::ChunkManager& world) {
    if (reg_) reg_->remove<combat::Slain>(entity_);
    dead = justDied = justRespawned = false;
    deathTimer = 0.f;
    // Записанный в паузе смерти: цена взята, и загрузка — то самое
    // возвращение, тем же путём, что у живой игры (SAVE-006). Здоровье
    // ≤ 0 без метки остаётся как есть: смерть ещё не сочтена, и её
    // сочтёт ближайший такт — один раз.
    const auto* dc = reg_ ? reg_->get<player::DeathCount>(entity_) : nullptr;
    if (dc && dc->fallen) {
        respawn(world);
        justRespawned = false;   // это загрузка, а не возвращение в игре
    }
}

void Player::resyncImpactBaseline() {
    prevHealth_ = -1.f;
}

/// Накопить отдачу камеры от того, что случилось с игроком.
///
/// Считается по РАЗНИЦЕ здоровья, а не по перечню источников. Урон
/// приходит из пяти разных мест — тварь, яд, падение, утопление,
/// лава, — и шестое место, где они перечислены заново, разошлось бы
/// с ними при первом же новом источнике. Разница же верна для всех
/// сразу, включая те, которых ещё нет.
///
/// Заодно из этого само собой выходит нужное соотношение: тик яда
/// снимает доли единицы и кадр не трогает, удар Стража снимает
/// четверть полосы и бьёт по экрану заметно.
void Player::noticeImpacts() {
    if (!reg_) return;
    const auto* hp = reg_->get<ecs::Health>(entity_);
    if (!hp) return;

    const f32 now = hp->current;
    const f32 was = prevHealth_;
    prevHealth_ = now;

    if (was < 0.f) return;              // первый кадр или после загрузки
    const f32 taken = was - now;
    if (taken <= 0.f) return;           // лечение камеру не трясёт

    const f32 maxHp = hp->max > 1.f ? hp->max : 1.f;
    cameraShake_ += std::min(0.65f, taken / maxHp * 2.2f);
}

void Player::noticeReputationChange() {
    if (!reg_) return;
    auto* rep = reg_->get<factions::Reputation>(entity_);
    if (!rep) return;

    constexpr u8 N = (u8)factions::FactionId::Count;

    // Исходное состояние берётся при init() и после загрузки. Сюда
    // попадаем только если ни того, ни другого не было — тогда
    // запоминаем молча: объявлять «репутация стала нейтральной»
    // в момент появления на свет незачем.
    if (!repTiersKnown_) { resyncReputationBaseline(); return; }

    for (u8 i = 0; i < N; ++i) {
        const auto now = rep->tier((factions::FactionId)i);
        if (now == prevRepTiers_[i]) continue;
        const bool rose = (i8)now > (i8)prevRepTiers_[i];
        prevRepTiers_[i] = now;

        // Журнал пишет одну смену за такт. Если за такт сменилось
        // несколько — запишется последняя; такое бывает только при
        // загрузке, и там строка не нужна вовсе.
        lastRepFaction    = (factions::FactionId)i;
        lastRepTier       = now;
        reputationRose    = rose;
        reputationChanged = true;
    }
}

void Player::consumePlacedBlock(u16 blockType) {
    if (!reg_) return;
    auto* inv = reg_->get<items::Inventory>(entity_);
    if (!inv) return;

    auto& s = inv->activeSlot();
    if (s.empty()) return;

    const auto& def = items::items().get(s.itemId);
    if (def.category != items::ItemCategory::Block) return;
    if (def.payload.blockId != blockType) return;

    if (s.count > 1) --s.count;
    else             s.clear();
}

} // namespace player
