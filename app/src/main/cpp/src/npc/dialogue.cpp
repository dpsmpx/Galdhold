/**
 * @file dialogue.cpp
 * @brief NPC: роли, диалоги с ветвлением, поведение жителей.
 */
#include "dialogue.h"
#include "../config/localization.h"
#include "npc_def.h"
#include "../ecs/components.h"
#include "../factions/faction.h"
#include "../quests/quest.h"
#include "../quests/quest_generator.h"
#include "../quests/story.h"
#include "../world/village_deeds.h"
#include "../world/slice.h"
#include "../map/known_map.h"
#include "../map/place_words.h"
#include "../settlement/memory.h"
#include "../settlement/settlement.h"
#include "../settlement/situation.h"
#include "../progression/progression.h"
#include "../progression/resource_regen.h"
#include "../items/currency.h"
#include "../items/inventory.h"
#include "../items/item_use.h"
#include "../items/item_pickup.h"
#include "../progression/abilities.h"
#include "../combat/components.h"
#include "../combat/weapon.h"
#include "../core/log.h"
#include "../data/toml.h"
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace npc {


using namespace factions;

// ============================================================
// DialogueRegistry — шаблоны из content/dialogues.toml
// ============================================================
namespace {

DialogueNode readNode(data::Table& t, data::Errors& err) {
    DialogueNode n{};
    n.id   = (u32)t.integer("id", err);
    n.text = t.string("text", err);
    if (n.id == 0) t.fail(err, "id", "номер узла — больше нуля");
    for (data::Table& c : t.tables("choices", err)) {
        DialogueChoice ch{};
        ch.text   = c.string("text", err);
        ch.action = (DialogueAction)c.choice(
            "action",
            { "none", "accept_quest", "complete_quest", "open_trade", "open_craft",
              "heal", "end", "gift_weapon", "teach_parry",
              "learn_resonance", "ask_around", "atone" },
            (u32)DialogueAction::None, err);
        ch.nextNodeId = (u32)c.integer("next", 0, err);
        c.finish(err);
        n.choices.push_back(std::move(ch));
    }
    t.finish(err);
    return n;
}

} // namespace

DialogueRegistry& DialogueRegistry::mutableInstance() {
    static DialogueRegistry r;
    return r;
}

const DialogueRegistry& DialogueRegistry::instance() { return mutableInstance(); }

void DialogueRegistry::define(std::string key, DialogueTemplate tmpl) {
    DialogueRegistry& r = mutableInstance();
    for (Entry& e : r.entries_)
        if (e.key == key) { e.tmpl = std::move(tmpl); return; }
    Entry e;
    e.key  = std::move(key);
    e.tmpl = std::move(tmpl);
    r.entries_.push_back(std::move(e));
}

bool DialogueRegistry::load(const platform::Assets& assets, data::Errors& err) {
    const usize before = err.count();
    data::Document doc;
    if (!doc.load(assets, "content/dialogues.toml", err)) return false;
    data::Table root = doc.root();

    mutableInstance().entries_.clear();
    for (const std::string& k : root.keys()) {
        data::Table t = root.table(k, err);
        if (!t.valid()) continue;
        DialogueTemplate tmpl{};
        for (data::Table& nt : t.tables("node", err)) {
            DialogueNode n = readNode(nt, err);
            for (const DialogueNode& other : tmpl.nodes)
                if (other.id == n.id && n.id != 0)
                    nt.fail(err, "id", "узел с этим номером уже есть");
            tmpl.nodes.push_back(std::move(n));
        }
        if (tmpl.nodes.empty()) {
            t.fail(err, "node", "в диалоге нет ни одного узла");
            continue;
        }
        // Переход — только к узлу этого же диалога: иначе выбор вёл
        // бы в пустоту, и разговор обрывался бы молча.
        for (const DialogueNode& n : tmpl.nodes)
            for (const DialogueChoice& c : n.choices) {
                if (c.nextNodeId == 0) continue;
                bool found = false;
                for (const DialogueNode& m : tmpl.nodes) found |= m.id == c.nextNodeId;
                if (!found)
                    t.fail(err, "node", "«" + c.text + "» ведёт к узлу " +
                                        std::to_string(c.nextNodeId) + ", которого нет");
            }
        tmpl.rootNodeId = tmpl.nodes.front().id;
        t.finish(err);
        define(k, std::move(tmpl));
    }

    const bool ok = err.count() == before;
    LOGI("DialogueRegistry: из %s — %zu диалогов%s", doc.name().c_str(),
         mutableInstance().entries_.size(), ok ? "" : ", с ошибками");
    return ok;
}

const DialogueTemplate& DialogueRegistry::get(const char* rootKey) const {
    if (rootKey) {
        for (const auto& e : entries_) {
            if (e.key == rootKey) return e.tmpl;
        }
    }
    // Возврат пустого, если ключа нет
    static DialogueTemplate empty{};
    return empty;
}

namespace {

/// Перевести реплику на язык игрока.
///
/// Реестр диалогов строится один раз, статически, до того как игра
/// прочитала настройки, — перевести его на месте значило бы
/// заморозить язык, который был в силе при первом обращении. Поэтому
/// в реестре лежит английский текст, он же ключ словаря, а перевод
/// происходит при начале разговора.
///
/// Единственная реплика с подстановкой — цена у целителя; цена в
/// игре одна, поэтому и подстановка одна. Строка без процента
/// проходит мимо snprintf: случайный процент в чужой реплике иначе
/// стоил бы разбора аргумента, которого нет.
std::string sayLine(const std::string& en) {
    const char* s = config::tr(en.c_str());
    if (std::strchr(s, '%') == nullptr) return s;

    char buf[192];
    std::snprintf(buf, sizeof(buf), s, (unsigned)HEAL_COST);
    return buf;
}

void translateNodes(std::vector<DialogueNode>& nodes) {
    for (auto& n : nodes) {
        n.text = sayLine(n.text);
        for (auto& c : n.choices) c.text = sayLine(c.text);
    }
}

} // namespace

u32 memoryNode(const settlement::Memory& m) {
    using settlement::Bond;
    using settlement::MemoryKind;
    if (m.kind == MemoryKind::None || m.weight < MEMORY_SPEAK_WEIGHT) return 0;
    const bool close = m.bond == Bond::Friend || m.bond == Bond::Neighbor;
    switch (m.kind) {
        case MemoryKind::Killed:
            return m.bond == Bond::Friend ? 1u : m.bond == Bond::Neighbor ? 2u : 3u;
        case MemoryKind::Starved:     return close ? 4u : 5u;
        case MemoryKind::CaravanLost: return 6u;
        case MemoryKind::Left:        return m.bond == Bond::Friend ? 7u : 8u;
        case MemoryKind::Arrived:     return m.bond == Bond::Self ? 9u : 10u;
        case MemoryKind::Hunger:      return 11u;
        case MemoryKind::SiteGone:    return m.bond == Bond::Self ? 12u : 13u;
        case MemoryKind::BossSlain:   return 14u;
        case MemoryKind::TookOver:    return m.bond == Bond::Self ? 15u : 16u;
        default:                      return 0;
    }
}

u32 keepsakeNode(ecs::Registry& reg, u32 player, bool homeIsSliceStart) {
    if (!homeIsSliceStart) return 0;
    const ecs::Entity e = reg.fromId(player);
    const auto* inv = reg.get<items::Inventory>(e);
    const auto* eq  = reg.get<combat::EquippedWeapon>(e);
    const bool knife = (inv && inv->countOf(items::ITEM_HUNTER_KNIFE) > 0) ||
                       (eq && eq->weaponId == combat::WEAPON_HUNTER_KNIFE);
    return knife ? 1u : 0u;
}

u32 situationNode(const settlement::Situation& s, bool trader) {
    using settlement::Need;
    using settlement::Threat;
    using settlement::Trend;
    if (trader && (s.need == Need::Food || s.need == Need::Goods) && s.needLevel >= 1) return 9;
    auto threatLine = [&]() -> u32 {
        switch (s.threat) {
            case Threat::Beasts:   return 1;
            case Threat::Violence: return 2;
            case Threat::Roads:    return 3;
            default:               return 0;
        }
    };
    auto needLine = [&]() -> u32 {
        switch (s.need) {
            case Need::Food:  return 4;
            case Need::Goods: return 5;
            case Need::Work:  return 6;
            default:          return 0;
        }
    };
    if (s.threatLevel >= 2 && threatLine()) return threatLine();
    if (s.needLevel >= 2 && needLine()) return needLine();
    if (s.threatLevel >= 1 && threatLine()) return threatLine();
    if (s.needLevel >= 1 && needLine()) return needLine();
    if (s.trend == Trend::Growing) return 7;
    if (s.trend == Trend::Declining) return 8;
    if (s.plenty) return 10;
    return 0;
}

u32 victoryNode(NpcRole role, u64 residentKey) {
    switch (role) {
        case NpcRole::Guard:      return 2;
        case NpcRole::Trader:     return 3;
        case NpcRole::QuestGiver: return 4;
        default:                  return (residentKey & 1u) ? 5u : 1u;
    }
}

Greeting greetingOf(u32 memoryLine, bool deeds, u32 situationLine, bool freed) {
    if (memoryLine != 0) return Greeting::Memory;
    if (freed) return Greeting::Victory;
    if (deeds) return Greeting::Deeds;
    if (situationLine != 0) return Greeting::Situation;
    return Greeting::Plain;
}

namespace {

/// Очередная глава сюжета от раздатчика `npcEntity`. Предложенная и не
/// взятая прежде (у него же или у другого — тот мог уйти из памяти)
/// цепочку не держит: её предложение снимается, и кто её предлагал —
/// забывает (quests::releaseStoryOffer). Глава «нужда» спрашивает
/// деревню раздатчика.
ecs::Entity offerNextChapter(ecs::Registry& reg, world::ChunkManager& world,
                             u32 playerEntity, u32 npcEntity, const glm::ivec3& npcPos) {
    const ecs::Entity player = reg.fromId(playerEntity);
    if (const u32 dropped = quests::releaseStoryOffer(reg, player)) {
        auto& ais = reg.pool<NpcAI>();
        for (usize i = 0; i < ais.size(); ++i)
            if (auto* other = reg.get<NpcAI>(ais.entityAt((u32)i))) other->forgetOffer(dropped);
    }
    const auto* tag = reg.get<NpcTag>(npcEntity);
    return quests::offerStoryChapter(reg, world, player, npcPos,
                                     tag ? tag->home : settlement::NO_SETTLEMENT);
}

/// Поселение жителя (NpcTag::home): его склад и казна. Посыльный — ничей.
settlement::Settlement* npcHome(ecs::Registry& reg, u32 npcEntity) {
    const auto* tag = reg.get<NpcTag>(npcEntity);
    auto* all = reg.service<settlement::Settlements>();
    return tag && hasHome(*tag) && all ? all->find(tag->home) : nullptr;
}

} // namespace

bool givesQuests(u16 npcTypeId) {
    return npcTypeId == NPC_QUEST_GIVER || npcTypeId == NPC_TRADER || npcTypeId == NPC_HEALER;
}

namespace {

/// Отметка «напал» у деревни жителя на участника (NPC-008).
bool assaultMarked(ecs::Registry& reg, const NpcTag& tag, u32 playerEntity) {
    const auto* all = reg.service<settlement::Settlements>();
    return all && hasHome(tag) &&
           all->assaultedBy(tag.home, reg.stableId(reg.fromId(playerEntity)));
}

/// Гонится ли за участником стража деревни `home` (NpcAI::grudge):
/// тревога ещё идёт. Отгнать — `calm`.
bool guardsAfter(ecs::Registry& reg, u64 home, u32 playerEntity, bool calm = false) {
    bool after = false;
    auto& pool = reg.pool<NpcAI>();
    for (usize i = 0; i < pool.size(); ++i) {
        const ecs::Entity g = pool.entityAt((u32)i);
        NpcAI* ai = pool.get(g);
        const NpcTag* t = reg.get<NpcTag>(g);
        if (!ai || !t || t->home != home || ai->grudge != playerEntity || ai->grudgeTimer <= 0.f)
            continue;
        after = true;
        if (calm) {
            ai->grudge = 0;
            ai->grudgeTimer = 0.f;
            if (ai->guardTarget == playerEntity) ai->guardTarget = 0;
        }
    }
    return after;
}

/// Сутки поселений, которые закроет полночь (settlement::dayOf + 1).
u64 settlementDay(ecs::Registry& reg) {
    const auto* all = reg.service<settlement::Settlements>();
    return all ? settlement::dayOf(all->time()) + 1 : 0;
}

/// Можно ли взять «доставь» у этой деревни: одно за раз — вещь со склада
/// уже в сумке, второе взятие тянуло бы склад без дела; и одно на
/// деревню в сутки — иначе дело без труда, взятое раз в пять секунд,
/// кормило бы наградой из казны (Settlement::errandDay).
bool canTakeDelivery(ecs::Registry& reg, u32 playerEntity, const settlement::Settlement& home) {
    if (home.errandDay == settlementDay(reg)) return false;
    if (const auto* log = reg.get<quests::QuestLog>(playerEntity))
        for (auto qe : log->activeQuests)
            if (const auto* q = reg.get<quests::Quest>(qe);
                q && q->tmpl.type == quests::QuestType::Deliver && q->isActive())
                return false;
    return true;
}

/// Узел предложения: описание задания `offered`, где его место —
/// словами для того, кто слушает (map::questWay), и «взять» или «не
/// сейчас». Предлагать нечего — вариантов нет.
void fillOfferNode(ecs::Registry& reg, world::ChunkManager& world, u32 playerEntity,
                   DialogueNode& node, u32 offered) {
    node.choices.clear();
    auto* q = reg.get<quests::Quest>(offered);
    if (!q || q->state != quests::QuestState::Available) return;
    DialogueChoice accept{};
    accept.text = config::tr("Accept quest.");
    accept.action = DialogueAction::AcceptQuest;
    node.choices.push_back(accept);
    DialogueChoice decline{};
    decline.text = config::tr("Not now.");
    decline.action = DialogueAction::EndDialogue;
    node.choices.push_back(decline);
    node.text = quests::questDescription(*q);
    glm::vec3 from{ 0.f };
    if (const auto* tf = reg.get<ecs::Transform>(playerEntity)) from = tf->position;
    const std::string way = map::questWay(*q, reg.get<map::KnownMap>(playerEntity), from,
                                          world.seed(), world.generator());
    if (!way.empty()) node.text += "\n" + way;
}

/// Сдаётся ли задание `q` жителю `npcEntity` (устойчивый номер
/// `speaker`). Испытание стали — любому кузнецу: житель смертен, а
/// отказаться от испытания нельзя, и у погибшего оно бы застряло в
/// журнале (проверяющий 24 октября 2026). Прочее — quests::turnsInWith.
bool turnsInHere(ecs::Registry& reg, const quests::Quest& q, u32 npcEntity, u64 speaker,
                 const items::Inventory* inv) {
    if (q.tmpl.type == quests::QuestType::Release) {
        const auto* tag = reg.get<NpcTag>(npcEntity);
        return q.state == quests::QuestState::Completed && tag &&
               npcRegistry().get(tag->id).role == NpcRole::Blacksmith;
    }
    // Главу сюжета — любому старейшине: раздатчик смертен, и с ним
    // цепочка глав вставала навсегда (аудит AA-готовности, INTEG-001).
    if (q.isStory() && q.state == quests::QuestState::Completed) {
        const auto* tag = reg.get<NpcTag>(npcEntity);
        if (tag && npcRegistry().get(tag->id).role == NpcRole::QuestGiver) return true;
    }
    return quests::turnsInWith(q, speaker, inv);
}

} // namespace

TalkRefusal talkRefusal(ecs::Registry& reg, u32 playerEntity, u32 npcEntity, factions::ReputationTier* tierOut) {
    auto* tag = reg.get<NpcTag>(npcEntity);
    if (!tag) return TalkRefusal::None;
    const NpcDef& ndef = npcRegistry().get(tag->id);
    if (ndef.faction != FactionId::None) {
        if (auto* rep = reg.get<Reputation>(playerEntity)) {
            const factions::ReputationTier tier = rep->tier(ndef.faction);
            if (tierOut) *tierOut = tier;
            const auto mods = factions::modifiersFor(tier);
            // Раздатчик при «Враждебны» говорит — ради искупления
            // (SETL-001): у репутации есть путь вверх. При «Ненависти»
            // фракция нападает, и говорить не с кем.
            if (!mods.talksToPlayer) {
                if (mods.hostile) return TalkRefusal::Attacks;
                if (!givesQuests(tag->id)) return TalkRefusal::Relation;
            }
        }
    }
    // Ударившего жителя деревня эти сутки не слушает — кроме старосты:
    // у него вину заглаживают (NPC-008).
    if (tag->id != NPC_QUEST_GIVER && assaultMarked(reg, *tag, playerEntity)) return TalkRefusal::Assault;
    return TalkRefusal::None;
}

// ============================================================
// startDialogue
// ============================================================
bool startDialogue(ecs::Registry& reg,
                   world::ChunkManager& world,
                   u32 playerEntity,
                   u32 npcEntity,
                   const char* dialogueRoot)
{
    auto* active = reg.get<ActiveDialogue>(playerEntity);
    if (!active) return false;

    // Заговорит ли он вообще (talkRefusal). RelationModifiers::
    // talksToPlayer существовал с самого начала и не читался нигде:
    // вырезав полдеревни, игрок подходил к следующему жителю и спокойно
    // брал у него квест.
    if (talkRefusal(reg, playerEntity, npcEntity) != TalkRefusal::None) return false;
    bool redemption = false;
    if (auto* tag = reg.get<NpcTag>(npcEntity)) {
        const NpcDef& ndef = npcRegistry().get(tag->id);
        if (ndef.faction != FactionId::None)
            if (auto* rep = reg.get<Reputation>(playerEntity))
                redemption = !factions::modifiersFor(rep->tier(ndef.faction)).talksToPlayer;
    }

    // ---- Страж учит («Первые пять минут») ----
    //
    // Пока у участника нет защиты, страж вместо «Стой, кто идёт» отдаёт
    // ему первое оружие; пока не умеет парировать — предлагает урок.
    // Решает разговор, а не место: так же учит страж любой деревни,
    // если стартовой нет.
    u32 startNode = 0;
    if (auto* tag = reg.get<NpcTag>(npcEntity);
        tag && npcRegistry().get(tag->id).role == NpcRole::Guard)
        if (const auto* ab = reg.get<progression::Abilities>(playerEntity)) {
            if (!ab->has(progression::ABILITY_GUARD)) {
                dialogueRoot = GUARD_GIFT_DIALOGUE;
            } else if (!ab->has(progression::ABILITY_PARRY)) {
                dialogueRoot = GUARD_GIFT_DIALOGUE;
                startNode = GUARD_LESSON_NODE;
            }
        }
    // ---- Кузнец объясняет Резонанс (3.4.1, фазы 2–4) ----
    //
    // После первого проявления — пока не объяснил: сталь звенела сама, и
    // кузнец это слышал. Тоже разговор, а не место: так же скажет кузнец
    // любой деревни. Заговаривает раз за запуск: «не сейчас» — и дальше
    // с ним обычный разговор, ремесло и задания урока не ждут. Урок
    // открывает финишер, поэтому ждёт, когда первый бой позади — защита
    // от стража уже есть (решение автора 8 октября 2026: в первом бою —
    // только всплеск; проверяющий 24 октября 2026).
    if (auto* tag = reg.get<NpcTag>(npcEntity);
        tag && npcRegistry().get(tag->id).role == NpcRole::Blacksmith && !active->resonanceOffered)
        if (const auto* ab = reg.get<progression::Abilities>(playerEntity);
            ab && ab->resonanceAwoken && !ab->resonanceTaught && ab->has(progression::ABILITY_GUARD)) {
            dialogueRoot = BLACKSMITH_RESONANCE_DIALOGUE;
            active->resonanceOffered = true;
        }
    if (redemption) dialogueRoot = REDEMPTION_DIALOGUE;
    // Урок и искупление — не обычный разговор: ни приветствия по
    // памяти, ни расспросов о месте.
    const bool teaching = std::strcmp(dialogueRoot, GUARD_GIFT_DIALOGUE) == 0 ||
                          std::strcmp(dialogueRoot, BLACKSMITH_RESONANCE_DIALOGUE) == 0 ||
                          redemption;

    const auto& tmpl = dialogues().get(dialogueRoot);
    if (tmpl.nodes.empty()) return false;

    active->active        = true;
    active->npcEntity     = npcEntity;
    active->playerEntity  = playerEntity;
    active->nodes         = tmpl.nodes;

    // ---- Чем житель здоровается (greetingOf) ----
    //
    // Деревня узнаёт того, кто ей помогал: факелы у колодца видно
    // глазами (вид следа), но последствие должно ещё и называться словами,
    // и помнит его поселение, а не факелы, — иначе
    // игрок решит, что деревня всегда так и стояла. Здоровается иначе
    // всякий её житель, а не только раздатчик заданий: помогали
    // деревне, а не ему лично.
    //
    // Сильнее — память: вид на журнал поселения (settlement/memory.h);
    // у кого убили друга, тот говорит о нём. Слабее — то, чем деревня
    // живёт сейчас: зверь у околицы, кровь, опасные дороги, нехватка,
    // рост или упадок (settlement::situationOf); торговец при нужде —
    // о пустом прилавке. Урок стража — не приветствие: его не заменяют.
    if (!teaching) {
        // Помогал ли этот участник деревне — помнит поселение (журнал,
        // Settlement::helpers; INTEG-003, решение автора 2 ноября 2026), а
        // не факелы у колодца: факел игрока памяти не даёт, снятый её не
        // стирает. Помнит — того, кто помогал (Р3), а не всякого.
        bool deeds = false;
        if (auto* tag = reg.get<NpcTag>(npcEntity); tag && hasHome(*tag))
            if (const auto* all = reg.service<settlement::Settlements>())
                deeds = all->remembersHelp(tag->home, reg.stableId(reg.fromId(playerEntity)));

        u32 memoryLine = 0, situationLine = 0, victoryLine = 0;
        if (auto* tag = reg.get<NpcTag>(npcEntity); tag && hasHome(*tag) && tag->persistKey)
            if (const auto* all = reg.service<settlement::Settlements>()) {
                memoryLine = memoryNode(settlement::recall(*all, tag->home, tag->persistKey));
                if (const settlement::Settlement* s = all->find(tag->home)) {
                    // Освобождённая деревня говорит о победе (С3).
                    if (s->freed != 0)
                        victoryLine = victoryNode(npcRegistry().get(tag->id).role, tag->persistKey);
                    if (memoryLine == 0 && !deeds && victoryLine == 0)
                        situationLine = situationNode(settlement::situationOf(*s, &world.generator()),
                                                      tag->id == NPC_TRADER);
                }
            }

        auto say = [&](const char* section, u32 line) {
            for (const DialogueNode& n : dialogues().get(section).nodes)
                if (n.id == line)
                    if (auto* root = active->findNode(tmpl.rootNodeId)) root->text = n.text;
        };
        // Вещь с историей у собеседника житель узнаёт раньше всего
        // (ROADMAP 3.2.11): нож охотника — житель его родной деревни,
        // стартовой. Решает родная деревня жителя, а не та, где он стоит;
        // пришлый, что поселился в ней позже, охотника не знал
        // (проверяющий, 16 октября 2026).
        bool sliceStart = false;
        if (const auto* tag = reg.get<NpcTag>(npcEntity); tag && hasHome(*tag)) {
            sliceStart = world::sliceRoleAt(settlement::settlementX(tag->home),
                                            settlement::settlementZ(tag->home),
                                            world.generator().seed()) == world::SliceRole::StartVillage;
            if (sliceStart && tag->persistKey)
                if (const auto* all = reg.service<settlement::Settlements>())
                    if (const settlement::Settlement* s = all->find(tag->home))
                        for (const settlement::Resident& r : s->residents)
                            if (r.key == tag->persistKey && r.newcomer) sliceStart = false;
        }
        if (const u32 keepsake = keepsakeNode(reg, playerEntity, sliceStart)) {
            say(KEEPSAKE_DIALOGUE, keepsake);
        } else switch (greetingOf(memoryLine, deeds, situationLine, victoryLine != 0)) {
            case Greeting::Memory:    say(MEMORY_DIALOGUE, memoryLine); break;
            case Greeting::Situation: say(SITUATION_DIALOGUE, situationLine); break;
            case Greeting::Victory:   say(VICTORY_DIALOGUE, victoryLine); break;
            case Greeting::Deeds:
                if (auto* root = active->findNode(tmpl.rootNodeId))
                    root->text = "Good to see you again. The village "
                                 "remembers what you did.";
                break;
            case Greeting::Plain:
                break;
        }
    }

    translateNodes(active->nodes);

    // ---- «Что тут поблизости?» (3.3.9, шаг 11) ----
    //
    // Житель деревни рассказывает о месте поблизости — у всякого, кто в
    // ней живёт; урок стража и кузнеца — не разговор о дороге.
    if (!teaching)
        if (const auto* tag = reg.get<NpcTag>(npcEntity); tag && hasHome(*tag))
            if (auto* root = active->findNode(tmpl.rootNodeId)) {
                DialogueChoice ask{};
                ask.text   = config::tr("What is there around here?");
                ask.action = DialogueAction::AskAround;
                auto end = std::find_if(root->choices.begin(), root->choices.end(),
                                        [](const DialogueChoice& c) {
                                            return c.action == DialogueAction::EndDialogue;
                                        });
                root->choices.insert(end, ask);
            }

    // ---- Загладить вину (NPC-008) ----
    //
    // Отметка «напал» — у старосты её снимают золотом; вариант —
    // первым: ради него к старосте и пришли.
    // Заглаживают вину после тревоги: пока стража гонится — не до слов.
    if (const auto* tag = reg.get<NpcTag>(npcEntity);
        !teaching && tag && tag->id == NPC_QUEST_GIVER && assaultMarked(reg, *tag, playerEntity) &&
        !guardsAfter(reg, tag->home, playerEntity))
        if (auto* root = active->findNode(tmpl.rootNodeId)) {
            DialogueChoice amends{};
            amends.text   = config::trf("Make amends (%u gold)", (unsigned)ATONE_COST);
            amends.action = DialogueAction::Atone;
            root->choices.insert(root->choices.begin(), amends);
        }

    active->currentNodeId = startNode != 0 && active->findNode(startNode) ? startNode
                                                                          : tmpl.rootNodeId;
    active->highlightedChoice = -1;

    // Обработка элдера: динамически подставляем квесты
    auto* ai = reg.get<NpcAI>(npcEntity);
    auto* npcTag = reg.get<NpcTag>(npcEntity);
    if (ai && npcTag && givesQuests(npcTag->id)) {
        // Предложение — своё у каждого участника (Р3): есть — обновляем
        // опции, нет — генерируем по его знанию и его уровню.
        const u64 asker = reg.stableId(reg.fromId(playerEntity));
        // Предложенное до ссоры — не искупление: уступает ему место.
        if (redemption && ai->offeredTo(asker) != 0) {
            const u32 had = ai->offeredTo(asker);
            const auto* off = reg.get<quests::Quest>(had);
            if (!off || (off->state == quests::QuestState::Available && !off->isStory() &&
                         off->rewards.reputationDelta < factions::REP_REDEMPTION)) {
                if (off) reg.destroy(reg.fromId(had));
                ai->offerTo(asker, 0);
            }
        }
        if (ai->offeredTo(asker) == 0) {
            // Найдём позицию NPC
            glm::ivec3 npcPos{0};
            if (auto* tf = reg.get<ecs::Transform>(npcEntity)) {
                npcPos = { (i32)tf->position.x, (i32)tf->position.y, (i32)tf->position.z };
            }

            u32 playerLevel = 1;
            if (auto* prog = reg.get<progression::Progression>(playerEntity)) {
                playerLevel = prog->level;
            }

            quests::QuestGenOptions opts{};
            opts.giverId      = reg.stableId(reg.fromId(npcEntity));
            opts.ownerId      = reg.stableId(reg.fromId(playerEntity));
            // Фракция — раздатчика (SETL-001): задания торговца поднимают
            // «Торговцев», лекаря — «Магов».
            opts.faction      = npcRegistry().get(npcTag->id).faction != FactionId::None
                                    ? npcRegistry().get(npcTag->id).faction : FactionId::Villagers;
            opts.redemption   = redemption;
            opts.giverPos     = npcPos;
            opts.playerLevel  = playerLevel;
            opts.allowKill    = true;
            opts.allowCollect = true;
            opts.allowExplore = true;
            // И собранное с округи — ягоды, цветы, волокно (ROADMAP
            // 3.4.14): деревне это к столу и знахарю.
            opts.allowGather  = true;
            // Подсказку к тайнику даёт не всякий: клад помнит тот,
            // кто и так рассказывает истории — раздатчик заданий, а
            // не кузнец у наковальни.
            if (auto* tag = reg.get<NpcTag>(npcEntity))
                opts.allowTreasure =
                    npcRegistry().get(tag->id).role == NpcRole::QuestGiver;
            // Случайность — по ключу (DECISIONS, раздел 4): от
            // устойчивого номера жителя, а не от номера сущности,
            // который у того же жителя в каждом появлении свой.
            opts.seed         = opts.giverId * 0xABCDEFULL + playerLevel;
            // Разведка — к месту, которого игрок не знает (3.3.4, 6.2).
            opts.known        = reg.get<map::KnownMap>(playerEntity);
            // Дело к жителю своей деревни — «доставь» и «защити»
            // (решение автора 22 октября 2026). «Доставь» — одно за
            // раз и одно на деревню в сутки (canTakeDelivery).
            if (settlement::Settlement* home = npcHome(reg, npcEntity)) {
                opts.village      = home;
                opts.giverKey     = npcTag->persistKey;
                opts.allowDefend  = true;
                opts.allowDeliver = canTakeDelivery(reg, playerEntity, *home);
            }

            // Репутация — у той же фракции.
            if (auto* rep = reg.get<Reputation>(playerEntity)) {
                opts.repTier = rep->tier(opts.faction);
            }

            // Сюжетная глава идёт ПЕРЕД побочным поручением: если
            // очередная глава готова, раздатчик предлагает её, и
            // только когда цепочка кончилась или её цели нет рядом —
            // обычное поручение.
            ecs::Entity qe{};
            if (auto* tag = reg.get<NpcTag>(npcEntity)) {
                if (npcRegistry().get(tag->id).role == NpcRole::QuestGiver && !redemption)
                    qe = offerNextChapter(reg, world, playerEntity, npcEntity, npcPos);
            }
            if (!qe.valid()) qe = quests::generateQuest(reg, world, opts);
            if (qe.valid()) {
                if (auto* q = reg.get<quests::Quest>(qe)) {
                    q->giverId = opts.giverId;
                    // Деревня раздатчика — у каждого задания: по ней
                    // видно, жив ли он (quests::resolveGiverFate, INTEG-001).
                    if (q->villageId == settlement::NO_SETTLEMENT)
                        if (const auto* tag = reg.get<NpcTag>(npcEntity)) q->villageId = tag->home;
                }
            }
            ai->offerTo(asker, (u32)qe);
        }

        // Обновляем узел 2 — опции про квест
        if (auto* node = active->findNode(2))
            fillOfferNode(reg, world, playerEntity, *node, ai->offeredTo(asker));
    }

    // CompleteQuest — всегда добавляем опцию «сдать квест», если есть готовые
    {
        auto* log = reg.get<quests::QuestLog>(playerEntity);
        if (log) {
            bool anyReady = false;
            const u64 speaker = reg.stableId(reg.fromId(npcEntity));
            const auto* inv = reg.get<items::Inventory>(playerEntity);
            for (auto qe : log->activeQuests) {
                auto* q = reg.get<quests::Quest>(qe);
                if (q && turnsInHere(reg, *q, npcEntity, speaker, inv)) { anyReady = true; break; }
            }
            if (anyReady) {
                // Добавляем к корневому узлу вариант «сдать квест»
                auto* root = active->findNode(tmpl.rootNodeId);
                if (root) {
                    DialogueChoice c{};
                    c.text   = config::tr("I have completed my task.");
                    c.action = DialogueAction::CompleteQuest;
                    c.nextNodeId = 0;
                    root->choices.insert(root->choices.begin(), c);
                }
            }
        }
    }

    return true;
}

// ============================================================
// applyChoice
// ============================================================
bool applyChoice(ecs::Registry& reg,
                 world::ChunkManager& world,
                 ActiveDialogue& dlg,
                 const DialogueChoice& choice)
{
    switch (choice.action) {

    case DialogueAction::EndDialogue:
        dlg.active = false;
        return false;

    case DialogueAction::AskAround: {
        // Ближайшее, о чём участник не знает, — на его карту областью,
        // со слов жителя (решение автора 21 октября 2026). Сторона и
        // даль — от жителя к середине области, как в журнале и на
        // карте, даль — словами: точку житель не называет. О своей
        // деревне житель не рассказывает, как бы далеко от колодца ни
        // стоял.
        glm::ivec3 at{ 0 };
        if (const auto* tf = reg.get<ecs::Transform>(dlg.npcEntity))
            at = { (i32)tf->position.x, (i32)tf->position.y, (i32)tf->position.z };
        if (!reg.get<map::KnownMap>(dlg.playerEntity)) reg.add(dlg.playerEntity, map::KnownMap{});
        map::KnownMap* km = reg.get<map::KnownMap>(dlg.playerEntity);
        const auto* tag = reg.get<NpcTag>(dlg.npcEntity);
        DialogueNode tale{};
        tale.id = TALE_NODE;
        map::Place p{}, home{};
        bool hasHomeVillage = false;
        if (tag && hasHome(*tag))
            for (const map::Place& h : map::placesIn(settlement::settlementX(tag->home),
                                                     settlement::settlementZ(tag->home),
                                                     world.seed(), world.generator()))
                if (h.kind == map::PlaceKind::Village) { home = h; hasHomeVillage = true; }
        if (km && map::nearestUntold(km, world.seed(), world.generator(), at, p, map::DISCOVER_RADIUS,
                                     map::TALE_RADIUS, map::ALL_PLACE_KINDS,
                                     hasHomeVillage ? &home : nullptr)) {
            km->learn(p, map::KNOWN_HEARD, tag ? tag->id : (u16)0);
            const glm::vec2 mid = map::areaCenter(p);
            const f32 dx = mid.x - (f32)at.x, dz = mid.y - (f32)at.z;
            const f32 dist = std::sqrt(dx * dx + dz * dz);
            char buf[256];
            std::snprintf(buf, sizeof(buf), config::tr("Around here? %s — %s, %s."),
                          config::tr(map::placeName(p)), config::tr(map::compassDir(dx, dz)),
                          config::tr(map::distanceWord(dist)));
            tale.text = buf;
            // Как узнать на месте — та же примета, что в задании.
            if (*map::placeSign(p.kind)) {
                tale.text += '\n';
                tale.text += config::trf("Sign: %s", config::tr(map::placeSign(p.kind)));
            }
            DialogueChoice more{};
            more.text   = config::tr("Anything else nearby?");
            more.action = DialogueAction::AskAround;
            tale.choices.push_back(more);
        } else {
            tale.text = config::tr("I know of nothing nearby that you have not seen yourself.");
        }
        DialogueChoice bye{};
        bye.text   = config::tr("Farewell.");
        bye.action = DialogueAction::EndDialogue;
        tale.choices.push_back(bye);
        std::erase_if(dlg.nodes, [](const DialogueNode& n) { return n.id == TALE_NODE; });
        dlg.nodes.push_back(std::move(tale));
        dlg.currentNodeId = TALE_NODE;
        dlg.highlightedChoice = -1;
        return true;
    }

    case DialogueAction::Atone: {
        // Плата — в казну деревни, отметка «напал» снята (NPC-008;
        // решение автора 31 октября 2026). Золота мало — староста так и
        // говорит, отметка остаётся.
        DialogueNode reply{};
        reply.id = ATONE_NODE;
        auto* wal = reg.get<items::Wallet>(dlg.playerEntity);
        const auto* tag = reg.get<NpcTag>(dlg.npcEntity);
        auto* all = reg.service<settlement::Settlements>();
        const u64 who = reg.stableId(reg.fromId(dlg.playerEntity));
        if (tag && all && hasHome(*tag) && all->assaultedBy(tag->home, who) &&
            wal && wal->spend(ATONE_COST)) {
            all->atone(tag->home, who);
            // Откуп принят — стража больше не гонится.
            guardsAfter(reg, tag->home, dlg.playerEntity, true);
            if (settlement::Settlement* home = all->find(tag->home)) {
                home->put(items::ITEM_GOLD_COIN, (u32)ATONE_COST);
                home->touched = true;
            }
            reply.text = config::tr("So be it. The village will let it go — this time.");
        } else {
            reply.text = config::tr("Words cost nothing. Come back with the gold.");
        }
        DialogueChoice bye{};
        bye.text   = config::tr("Farewell.");
        bye.action = DialogueAction::EndDialogue;
        reply.choices.push_back(bye);
        std::erase_if(dlg.nodes, [](const DialogueNode& n) { return n.id == ATONE_NODE; });
        dlg.nodes.push_back(std::move(reply));
        dlg.currentNodeId = ATONE_NODE;
        dlg.highlightedChoice = -1;
        return true;
    }

    case DialogueAction::AcceptQuest: {
        auto* ai = reg.get<NpcAI>(dlg.npcEntity);
        if (!ai) { dlg.active = false; return false; }
        const u64 asker = reg.stableId(reg.fromId(dlg.playerEntity));
        const u32 offered = ai->offeredTo(asker);
        auto* q = reg.get<quests::Quest>(offered);
        if (!q) { dlg.active = false; return false; }
        if (q->state != quests::QuestState::Available) {
            dlg.active = false; return false;
        }
        // Журнал полон (quests::ACTIVE_QUESTS_MAX) — житель так и
        // говорит, а задание остаётся предложенным: сдаст игрок что-то —
        // возьмёт. Иначе журнал рос бы без предела, а сохранение с ним
        // больше не читалось бы (аудит AA-готовности, SAVE-003).
        if (const auto* full = reg.get<quests::QuestLog>(dlg.playerEntity); full && full->full()) {
            DialogueNode reply{};
            reply.id = STORY_REPLY_NODE;
            reply.text = config::tr("You already carry plenty of work. Finish something first, "
                                    "then come back.");
            DialogueChoice bye{};
            bye.text   = config::tr("Farewell.");
            bye.action = DialogueAction::EndDialogue;
            reply.choices.push_back(bye);
            std::erase_if(dlg.nodes, [](const DialogueNode& n) { return n.id == STORY_REPLY_NODE; });
            dlg.nodes.push_back(std::move(reply));
            dlg.currentNodeId = STORY_REPLY_NODE;
            dlg.highlightedChoice = -1;
            return true;
        }

        // «Доставь»: вещь — со склада деревни в сумку (решение автора
        // 22 октября 2026). Склад с тех пор, как задание предложили,
        // убыл — нести, сколько есть; нечего — задание не берётся.
        if (q->tmpl.type == quests::QuestType::Deliver) {
            settlement::Settlement* home = npcHome(reg, dlg.npcEntity);
            auto* inv = reg.get<items::Inventory>(dlg.playerEntity);
            const u16 item = q->tmpl.targetItemId;
            // Предложено раньше — правило то же, что при выдаче: одно за
            // раз и одно на деревню в сутки.
            const bool may = home && inv && canTakeDelivery(reg, dlg.playerEntity, *home);
            const u32 got = may && q->tmpl.requiredCount > 0
                          ? home->take(item, (u32)q->tmpl.requiredCount) : 0u;
            if (got == 0) { dlg.active = false; return false; }
            home->errandDay = settlementDay(reg);
            home->touched = true;
            q->tmpl.requiredCount = (i32)got;
            const items::AddResult res = inv->addItem(item, (u16)got);
            // Не влезло в сумку — к ногам, как всякая выданная вещь.
            if (res.leftover > 0)
                if (const auto* tf = reg.get<ecs::Transform>(dlg.playerEntity)) {
                    items::ItemStack drop{};
                    drop.itemId = item;
                    drop.count  = res.leftover;
                    items::spawnPickup(reg, tf->position + glm::vec3(0.f, 0.6f, 0.f),
                                       drop, glm::vec3(0.f, 2.5f, 0.f));
                }
        }

        // Переводим квест в Active
        q->state = quests::QuestState::Active;
        q->ownerId     = reg.stableId(reg.fromId(dlg.playerEntity));
        q->progress    = 0;

        // Добавляем в журнал игрока
        auto* log = reg.get<quests::QuestLog>(dlg.playerEntity);
        if (log) {
            log->addActive(reg.fromId(offered));
        }

        // Предложение снято — этому участнику житель предложит новое.
        ai->offerTo(asker, 0);
        ai->offerCooldown = 5.f;

        LOGI("Quest accepted: %s (id=%u)", quests::questTitle(*q).c_str(), q->id);

        dlg.active = false;
        return false;
    }

    case DialogueAction::CompleteQuest: {
        auto* log = reg.get<quests::QuestLog>(dlg.playerEntity);
        if (!log) { dlg.active = false; return false; }

        // Сдаём только квест этого NPC — по устойчивому номеру: он тот
        // же и после загрузки, и после того, как житель ушёл из памяти
        // и вернулся.
        const u64 speaker = reg.stableId(reg.fromId(dlg.npcEntity));
        const auto* inv = reg.get<items::Inventory>(dlg.playerEntity);
        const char* storyReply = nullptr;
        bool trialDone = false;
        for (auto qe : log->activeQuests) {
            auto* q = reg.get<quests::Quest>(qe);
            if (!q || !turnsInHere(reg, *q, dlg.npcEntity, speaker, inv)) continue;
            // Испытание стали — не дело деревни: ни склада, ни казны, ни
            // факела; кузнец отмечает его словом (3.4.1, фаза 5).
            if (q->tmpl.type == quests::QuestType::Release) {
                trialDone = true;
                q->state = quests::QuestState::TurnedIn;
                log->addHistory(*q);
                log->removeActive(qe);
                LOGI("Quest turned in: %s", quests::questTitle(*q).c_str());
                reg.destroy(qe);
                break;
            }

            // «Принеси» — это обмен: сперва отдать, потом получить.
            // Не хватило принесённого — квест не сдаётся, и игрок
            // остаётся при своём.
            const u16 carried = quests::carriedItemOf(*q);
            if (!quests::consumeCarried(reg, dlg.playerEntity, *q)) continue;

            // Награда — золото из казны деревни раздатчика, сколько в ней
            // есть, и ответ на беду, о которой поручение (quests::
            // payReward — то же правило, что у «дела погибшего»).
            // «Доставь» сдают получателю, а он мог уйти к соседям
            // (INTEG-002, б): деревня задания — раздатчика (villageId),
            // её казна платит и её память помнит, а получатель — там, где
            // живёт теперь.
            const bool deliver = q->tmpl.type == quests::QuestType::Deliver;
            settlement::Settlement* speakerHome = npcHome(reg, dlg.npcEntity);
            settlement::Settlement* home = speakerHome;
            if (deliver)
                if (auto* all = reg.service<settlement::Settlements>()) home = all->find(q->villageId);
            const quests::GrantedRewards got = quests::payReward(reg, dlg.playerEntity, *q, home);
            dlg.lastRewards = got;

            // Принесённое — на склад деревни раздатчика (решение автора
            // 18 октября 2026; аудит связности: принесённое исчезало).
            // Нужда уходит сама: принесённое — на складе.
            if (home) {
                // Доставленное — получателю в руки, в его личный запас:
                // склад отдал его при взятии задания.
                settlement::Resident* to = deliver && speakerHome ? speakerHome->resident(q->partnerKey)
                                                                  : nullptr;
                if (to && carried != items::ITEM_NONE && q->tmpl.requiredCount > 0)
                    settlement::addStock(to->own, carried, (u32)q->tmpl.requiredCount);
                else if (carried != items::ITEM_NONE && q->tmpl.requiredCount > 0)
                    home->put(carried, (u32)q->tmpl.requiredCount);
            }

            // Сюжет двигается ТОЛЬКО сдачей: дойти до места мало,
            // надо вернуться и рассказать. Иначе следующая глава
            // выдавалась бы игроку прямо посреди леса.
            bool freed = false;
            if (q->isStory()) {
                const quests::StoryChapter& ch = quests::storyChapter(q->storyChapter);
                if (quests::completeStoryChapter(reg, reg.fromId(dlg.playerEntity), q->id))
                    storyReply = ch.reply;
                // Глава освобождает деревню раздатчика (С3, решение
                // автора 18 октября 2026): угроза снята — стража уходит
                // с околицы, у колодца горят все огни, жители говорят о
                // победе.
                if (ch.freesVillage && home)
                    if (auto* all = reg.service<settlement::Settlements>())
                        freed = all->markFreed(home->id);
            }

            // ---- След в мире ----
            //
            // За сделанное для деревни в ней зажигается факел. Это
            // и есть память о работе игрока: блок записан в дельту
            // мира, дельта едет в сохранении, а ночью деревня,
            // которой он помог, светится — соседняя нет.
            //
            // Отдельной таблицы «сколько сдано в деревне (sx, sz)»
            // нет намеренно: она была бы вторым местом, где живёт
            // одно и то же, и разойтись с миром могла бы молча.
            if (auto* gtf = reg.get<ecs::Transform>(dlg.npcEntity)) {
                const glm::ivec3 at{ (i32)gtf->position.x,
                                     (i32)gtf->position.y,
                                     (i32)gtf->position.z };
                const world::VillageSite v = world::villageAtPoint(world, at);
                if (v.exists) world::lightVillageDeed(world, v);
                for (u32 i = 0; freed && v.exists && i < world::VILLAGE_DEED_SPOTS; ++i)
                    if (!world::lightVillageDeed(world, v)) break;
            }

            // Обновляем состояние и историю
            q->state = quests::QuestState::TurnedIn;
            log->addHistory(*q);
            log->removeActive(qe);

            LOGI("Quest turned in: %s", quests::questTitle(*q).c_str());

            // Удалить сущность квеста
            reg.destroy(qe);
            break;
        }

        // Кузнец отмечает первый настоящий финишер одной репликой (3.4.1,
        // фаза 5; ответ автора 24 октября 2026): без наград и без «новой
        // способности» — достижение, а не открытая кнопка.
        if (trialDone) {
            DialogueNode reply{};
            reply.id = STORY_REPLY_NODE;
            reply.text = config::tr("I heard it from the forge: the steel answered you. Now it will "
                                    "answer every time you earn it.");
            DialogueChoice bye{};
            bye.text = config::tr("Farewell.");
            bye.action = DialogueAction::EndDialogue;
            reply.choices.push_back(bye);
            std::erase_if(dlg.nodes, [](const DialogueNode& n) { return n.id == STORY_REPLY_NODE; });
            dlg.nodes.push_back(std::move(reply));
            dlg.currentNodeId = STORY_REPLY_NODE;
            dlg.highlightedChoice = -1;
            return true;
        }

        // Раздатчик отвечает на сданную главу и даёт следующую (С3,
        // решение автора 18 октября 2026): вернулся к нему — он говорит,
        // чем кончилось, и что дальше.
        if (storyReply) {
            auto* ai = reg.get<NpcAI>(dlg.npcEntity);
            const u64 asker = reg.stableId(reg.fromId(dlg.playerEntity));
            if (ai && ai->offeredTo(asker) != 0) {
                // Поручение, предложенное, пока глава была на руках,
                // уступает место следующей главе.
                const u32 had = ai->offeredTo(asker);
                const auto* off = reg.get<quests::Quest>(had);
                if (!off || (off->state == quests::QuestState::Available && !off->isStory())) {
                    if (off) reg.destroy(reg.fromId(had));
                    ai->offerTo(asker, 0);
                }
            }
            if (ai && ai->offeredTo(asker) == 0) {
                glm::ivec3 npcPos{ 0 };
                if (auto* tf = reg.get<ecs::Transform>(dlg.npcEntity))
                    npcPos = { (i32)tf->position.x, (i32)tf->position.y, (i32)tf->position.z };
                const ecs::Entity next = offerNextChapter(reg, world, dlg.playerEntity, dlg.npcEntity, npcPos);
                if (auto* nq = reg.get<quests::Quest>(next)) {
                    nq->giverId = speaker;
                    ai->offerTo(asker, next.id);
                }
            }
            DialogueNode reply{};
            reply.id = STORY_REPLY_NODE;
            reply.text = config::tr(storyReply);
            DialogueNode* offerNode = dlg.findNode(2);
            if (ai && ai->offeredTo(asker) != 0 && offerNode) {
                fillOfferNode(reg, world, dlg.playerEntity, *offerNode, ai->offeredTo(asker));
                if (!offerNode->choices.empty()) {
                    DialogueChoice next{};
                    next.text = config::tr("What next?");
                    next.nextNodeId = 2;
                    reply.choices.push_back(next);
                }
            }
            DialogueChoice bye{};
            bye.text = config::tr("Farewell.");
            bye.action = DialogueAction::EndDialogue;
            reply.choices.push_back(bye);
            std::erase_if(dlg.nodes, [](const DialogueNode& n) { return n.id == STORY_REPLY_NODE; });
            dlg.nodes.push_back(std::move(reply));
            dlg.currentNodeId = STORY_REPLY_NODE;
            dlg.highlightedChoice = -1;
            return true;
        }

        dlg.active = false;
        return false;
    }

    case DialogueAction::OpenTrade:
    case DialogueAction::OpenCraft:
        // Экран открывает главный цикл: диалог не знает об интерфейсе.
        dlg.pendingAction = choice.action;
        dlg.active = false;
        // Торговец держится у прилавка, пока идёт сделка (tradeHold).
        if (choice.action == DialogueAction::OpenTrade) {
            dlg.tradeNpc  = dlg.npcEntity;
            dlg.tradeHold = TRADE_HOLD_S;
        }
        return false;

    case DialogueAction::Heal: {
        // В самом варианте ответа написано «за 50 золотых», а списания
        // не было: целитель лечил бесплатно и сколько угодно раз.
        auto* h   = reg.get<ecs::Health>(dlg.playerEntity);
        auto* wal = reg.get<items::Wallet>(dlg.playerEntity);
        if (h && wal && h->current < h->max && wal->spend(HEAL_COST)) {
            h->current = h->max;
            // Плата — в казну деревни лекаря (решение автора 18 октября
            // 2026; аудит связности: она исчезала).
            if (settlement::Settlement* home = npcHome(reg, dlg.npcEntity)) {
                home->put(items::ITEM_GOLD_COIN, (u32)HEAL_COST);
                home->touched = true;
            }
            LOGI("Целитель: восстановил здоровье за %u золотых",
                 (unsigned)HEAL_COST);
        }
        dlg.active = false;
        return false;
    }

    // ---- Страж учит ----
    case DialogueAction::GiftWeapon:
    case DialogueAction::TeachParry: {
        auto* ab = reg.get<progression::Abilities>(dlg.playerEntity);
        if (!ab) { dlg.active = false; return false; }
        if (choice.action == DialogueAction::TeachParry) {
            ab->grant(progression::ABILITY_PARRY);
        } else if (ab->grant(progression::ABILITY_GUARD)) {
            // Оружие — в руку, если она пуста; в сумку, если в руке
            // уже что-то; под ноги, если и сумка полна: обещанное не
            // пропадает.
            const ecs::Entity p = reg.fromId(dlg.playerEntity);
            auto* inv = reg.get<items::Inventory>(dlg.playerEntity);
            const auto* eq = reg.get<combat::EquippedWeapon>(dlg.playerEntity);
            const bool handsEmpty = !eq || eq->weaponId == combat::WEAPON_NONE;
            if (inv && inv->addItem(GUARD_GIFT_ITEM, 1).added == 1) {
                const i32 slot = inv->findItem(GUARD_GIFT_ITEM);
                if (handsEmpty && slot >= 0) items::useItemFromSlot(reg, p, (u32)slot);
            } else if (auto* tf = reg.get<ecs::Transform>(dlg.playerEntity)) {
                items::ItemStack drop{};
                drop.itemId = GUARD_GIFT_ITEM;
                drop.count  = 1;
                items::spawnPickup(reg, tf->position + glm::vec3(0.f, 0.6f, 0.f), drop,
                                   glm::vec3(0.f, 2.5f, 0.f));
            }
            LOGI("Страж отдал первое оружие: защита получена");
        }
        if (choice.nextNodeId != 0 && dlg.findNode(choice.nextNodeId)) {
            dlg.currentNodeId = choice.nextNodeId;
            dlg.highlightedChoice = -1;
            return true;
        }
        dlg.active = false;
        return false;
    }

    // ---- Кузнец объяснил Резонанс ----
    case DialogueAction::LearnResonance: {
        // «Попробую» (3.4.1, фаза 4; ответ автора 24 октября 2026):
        // финишер открыт с этой минуты, и кузнец велит испытать сталь —
        // одно поручение в журнале, сдать ему же. До разговора полная
        // шкала только звенела.
        if (auto* ab = reg.get<progression::Abilities>(dlg.playerEntity)) {
            ab->resonanceTaught = true;
            ab->grant(progression::ABILITY_FINISHER);
        }
        quests::offerResonanceTrial(reg, reg.fromId(dlg.playerEntity),
                                    reg.stableId(reg.fromId(dlg.npcEntity)));
        if (choice.nextNodeId != 0 && dlg.findNode(choice.nextNodeId)) {
            dlg.currentNodeId = choice.nextNodeId;
            dlg.highlightedChoice = -1;
            return true;
        }
        dlg.active = false;
        return false;
    }

    case DialogueAction::None:
    default:
        if (choice.nextNodeId != 0) {
            dlg.currentNodeId = choice.nextNodeId;
            dlg.highlightedChoice = -1;
            return true;
        }
        dlg.active = false;
        return false;
    }
}

void endDialogue(ecs::Registry& reg, u32 playerEntity) {
    auto* dlg = reg.get<ActiveDialogue>(playerEntity);
    if (dlg) {
        dlg->active = false;
    }
}

} // namespace npc
