/**
 * @file screen_action.cpp
 * @brief Исполнение действий из экранов интерфейса — в такте, за участника.
 */
#include "screen_action.h"
#include "player.h"
#include "../combat/components.h"
#include "../crafting/crafting.h"
#include "../ecs/components.h"
#include "../items/inventory.h"
#include "../items/item_def.h"
#include "../map/known_map.h"
#include "../npc/dialogue.h"
#include "../npc/npc_def.h"
#include "../progression/attributes.h"
#include "../progression/progression.h"
#include "../progression/skill_tree.h"
#include "../trade/trade.h"
#include "../world/chunk_manager.h"
#include "../world/enchant_altar.h"
#include <algorithm>
#include <glm/glm.hpp>

namespace player {

static_assert(npc::TRADE_REACH == Player::INTERACT_REACH * 2.f,
              "досягаемость сделки — две досягаемости касания");

namespace {

/// Кузнец работает как переносная мастерская: у него открываются
/// рецепты наковальни, даже если своей наковальни рядом нет.
bool smithNearby(ecs::Registry& reg, const glm::vec3& at, glm::vec3* where) {
    // С кузнецом заговаривают взглядом с досягаемости до его тела
    // (Player::INTERACT_REACH); от ступней до его середины — с
    // полублоком запаса, как у станка.
    const f32 REACH = Player::INTERACT_REACH + 0.5f;
    auto& pool = reg.pool<npc::NpcTag>();
    for (usize i = 0; i < pool.size(); ++i) {
        const ecs::Entity e = pool.entityAt((u32)i);
        if (pool.at((u32)i).id != npc::NPC_BLACKSMITH) continue;
        const auto* tf = reg.get<ecs::Transform>(e);
        if (!tf) continue;
        glm::vec3 d = tf->position - at;
        d.y = 0.f;
        if (glm::dot(d, d) > REACH * REACH) continue;
        // Наковальня кузнеца — он сам: звук работы — от него.
        if (where) *where = tf->position + glm::vec3(0.f, 1.f, 0.f);
        return true;
    }
    return false;
}

/// Станок, у которого стоит участник. Экран говорит, у какого станка
/// он открыт, но верить на слово нельзя: действие исполняется такт
/// спустя, и за этот такт можно отойти.
crafting::StationType stationAt(ActionScene s, const glm::vec3& at,
                                crafting::StationType claimed, glm::vec3* where) {
    // Станок открывают взглядом с досягаемости (Player::INTERACT_REACH,
    // по лучу от прицела); от ступней по горизонтали он не дальше её с
    // полублоком запаса.
    const f32 reach = Player::INTERACT_REACH + 0.5f;
    // Экран открыт у того станка, на который смотрели. Рядом может
    // стоять и другой, ближе (верстак бок о бок с наковальней), —
    // сверяется именно заявленный, а не ближайший.
    if (claimed != crafting::StationType::None &&
        crafting::detectNearbyStation(s.world, at, reach, claimed, where) == claimed)
        return claimed;
    if (claimed == crafting::StationType::Anvil && smithNearby(s.reg, at, where))
        return crafting::StationType::Anvil;
    return crafting::detectNearbyStation(s.world, at, reach, crafting::StationType::None, where);
}

/// Перенос пальцем: положить сколько влезет, остальное снять с
/// источника. Если не влезло ничего, а несут стек ЦЕЛИКОМ и цель
/// занята несовместимым — меняем ячейки местами: это то, чего игрок и
/// ждёт, перетаскивая предмет на занятое место.
bool moveBetweenSlots(items::Inventory& inv, u32 src, u32 dst, u16 count) {
    if (src == dst || count == 0) return false;
    if (src >= items::INV_TOTAL_SLOTS || dst >= items::INV_TOTAL_SLOTS) return false;

    const items::ItemStack from = inv.at(src);
    if (from.empty()) return false;
    if (count > from.count) count = from.count;

    items::ItemStack moving = from;
    moving.count = count;

    const items::AddResult res = inv.putStack(dst, moving);
    if (res.added > 0) {
        inv.removeFromSlot(src, res.added);
        return true;
    }
    if (count == from.count && !inv.at(dst).canStackWith(moving))
        return inv.swapSlots(src, dst);
    return false;
}

} // namespace

ScreenOutcome perform(ActionScene s, Player& actor, const ScreenAction& a) {
    ScreenOutcome o;
    o.kind = a.kind;
    items::Inventory* inv = actor.inventory();
    const glm::vec3 pos = actor.controller.state().position;
    // Своё дело звучит у самого участника — на высоте рук.
    o.at = pos + glm::vec3(0.f, 1.f, 0.f);
    auto itemIn = [inv](u32 slot) -> u16 {
        return (inv && slot < items::INV_TOTAL_SLOTS) ? inv->at(slot).itemId
                                                      : (u16)items::ITEM_NONE;
    };

    // Павший лежит до возвращения, а тело живёт и под открытым экраном
    // (ARCH-001): пить и есть из сумки, торговать, работать у станка и
    // у алтаря ему нечем. Перебрать сумку, поставить метку и закрыть
    // разговор — можно (проверяющий 31 октября 2026).
    if (actor.dead) {
        switch (a.kind) {
        case ScreenActionKind::UseItem:
        case ScreenActionKind::TapHotbar:
            o.result = (i32)items::UseResult::NoEffect;
            return o;
        case ScreenActionKind::Craft:
        case ScreenActionKind::Repair:
            o.result = (i32)crafting::CraftStatus::MissingStation;
            return o;
        case ScreenActionKind::Enchant:
            o.result = (i32)world::EnchantResult::NoAltar;
            return o;
        case ScreenActionKind::TradeBuy:
        case ScreenActionKind::TradeSell:
            o.result = (i32)trade::TradeResult::NotAllowed;
            return o;
        default:
            break;
        }
    }

    switch (a.kind) {
    case ScreenActionKind::UseItem:
        o.itemId = itemIn(a.slot);
        o.result = (i32)actor.useItem(s.world, a.slot);
        break;

    case ScreenActionKind::EquipHotbar:
        if (a.slot >= items::INV_HOTBAR_OFFSET &&
            a.slot < items::INV_HOTBAR_OFFSET + items::INV_HOTBAR_SLOTS) {
            actor.setActiveHotbar((u8)(a.slot - items::INV_HOTBAR_OFFSET));
            o.result = 1;
        }
        break;

    case ScreenActionKind::TapHotbar:
        if (a.slot < items::INV_HOTBAR_SLOTS) {
            o.itemId = itemIn(items::INV_HOTBAR_OFFSET + a.slot);
            o.result = (i32)actor.tapHotbar(s.world, (u8)a.slot);
        }
        break;

    case ScreenActionKind::MoveItem:
        // В ячейку экипировки — только то, что туда надевается.
        o.result = inv && a.dst >= 0 && a.slot < items::INV_TOTAL_SLOTS &&
                   (u32)a.dst < items::INV_TOTAL_SLOTS &&
                   inv->swapSlots(a.slot, (u32)a.dst);
        break;

    case ScreenActionKind::DragItem:
        o.result = inv && a.dst >= 0 && moveBetweenSlots(*inv, a.slot, (u32)a.dst, a.count);
        break;

    case ScreenActionKind::DropItem:
        o.result = actor.dropItem(a.slot);
        break;

    case ScreenActionKind::SortBag:
        if (inv) { inv->sortMain(); o.result = 1; }
        break;

    case ScreenActionKind::Craft:
    case ScreenActionKind::Repair: {
        if (!inv) break;
        crafting::CraftContext ctx{};
        ctx.inventory = inv;
        ctx.skillTree = actor.skillTree();
        const auto* prog = actor.progression();
        ctx.playerLevel = prog ? prog->level : 1;
        glm::vec3 stationPos = o.at;
        ctx.nearbyStation = stationAt(s, pos, (crafting::StationType)a.item, &stationPos);
        ctx.craftTierBonus = actor.derived().craftTierBonus;
        ctx.hand = s.reg.get<combat::EquippedWeapon>(actor.entity());
        // Какой станок делает работу: у рецепта — свой, у починки — по
        // правилу вещи. Звучит работа того станка, а не любого рядом:
        // кремнёвый нож у верстака всё равно бьют кремнём (ROADMAP 3.3.8).
        crafting::StationType need;
        if (a.kind == ScreenActionKind::Craft) {
            need = crafting::recipes().get((u16)a.recipe).station;
            o.work = (u8)crafting::recipes().get((u16)a.recipe).work;
        } else {
            const u16 item = a.dst == crafting::REPAIR_HAND
                ? (ctx.hand ? items::items().itemForWeapon(ctx.hand->weaponId)
                            : (u16)items::ITEM_NONE)
                : itemIn((u32)a.dst);
            need = crafting::repairRuleFor(item).station;
            o.work = (u8)crafting::repairRuleFor(item).work;
        }
        const crafting::CraftStatus st = a.kind == ScreenActionKind::Craft
            ? crafting::craft(ctx, crafting::recipes().get((u16)a.recipe))
            : crafting::repair(ctx, a.dst);
        if (ctx.hand) actor.equipped = *ctx.hand;
        o.result = (i32)st;
        o.station = crafting::stationBlock(need);
        if (need != crafting::StationType::None && need == ctx.nearbyStation) o.at = stationPos;
        break;
    }

    case ScreenActionKind::Enchant:
        // Как у станка: за такт от нажатия можно отойти от алтаря;
        // открывают его взглядом с досягаемости.
        o.result = world::altarNearby(s.world, pos, Player::INTERACT_REACH + 0.5f, &o.at)
            ? (i32)world::applyEnchantment(s.reg, actor.entity(), (u16)a.recipe)
            : (i32)world::EnchantResult::NoAltar;
        break;

    case ScreenActionKind::TradeBuy:
    case ScreenActionKind::TradeSell: {
        // Торговец — по устойчивому номеру: ушёл из памяти — сделки нет.
        const ecs::Entity trader = s.reg.byStableId(a.target);
        if (!trader.valid() || !s.reg.alive(trader)) {
            o.result = (i32)trade::TradeResult::NotAllowed;
            break;
        }
        // Монеты отсчитывают у прилавка — у торговца, и только рядом с
        // ним: экран торговли живёт, пока его не закроют, а тело —
        // каждый такт (ARCH-001), и без меры сделка шла бы с другого
        // конца деревни. Мера — две досягаемости: торговлю открывают
        // разговором с досягаемости, а вокруг прилавка ходят.
        const auto* ttf = s.reg.get<ecs::Transform>(trader);
        if (!ttf) {
            o.result = (i32)trade::TradeResult::NotAllowed;
            break;
        }
        o.at = ttf->position + glm::vec3(0.f, 1.f, 0.f);
        {
            const glm::vec3 d = ttf->position - pos;
            if (glm::dot(d, d) > npc::TRADE_REACH * npc::TRADE_REACH) {
                o.result = (i32)trade::TradeResult::TooFar;
                break;
            }
        }
        // Сделка продлевает торговлю: торговец ещё постоит у прилавка.
        if (npc::ActiveDialogue* dlg = actor.activeDialogue(); dlg && dlg->tradeNpc == (u32)trader)
            dlg->tradeHold = npc::TRADE_HOLD_S;
        o.result = (i32)(a.kind == ScreenActionKind::TradeBuy
            ? trade::buy(s.reg, actor.entity(), trader, a.item, a.count)
            : trade::sell(s.reg, actor.entity(), trader, a.item, a.count,
                          a.dst >= 0 ? (u32)a.dst : trade::ANY_SLOT));
        break;
    }

    case ScreenActionKind::DialogueChoice: {
        npc::ActiveDialogue* d = actor.activeDialogue();
        // Тот же разговор и тот же узел, что видел экран: иначе выбор
        // относился бы к реплике, которой уже нет.
        if (!d || !d->active || (i32)d->currentNodeId != a.dst ||
            s.reg.stableId(s.reg.fromId(d->npcEntity)) != a.target) {
            o.dialogueGoesOn = d && d->active;
            break;
        }
        const npc::DialogueNode* n = d->findNode(d->currentNodeId);
        if (!n || a.slot >= n->choices.size()) break;
        // Копия: applyChoice может сменить узел, а выбор живёт в нём.
        const npc::DialogueChoice chosen = n->choices[a.slot];
        o.dialogueGoesOn = npc::applyChoice(s.reg, s.world, *d, chosen);
        if (!o.dialogueGoesOn) npc::endDialogue(s.reg, (u32)actor.entity());
        o.result = 1;
        break;
    }

    case ScreenActionKind::CloseDialogue:
        npc::endDialogue(s.reg, (u32)actor.entity());
        o.dialogueGoesOn = false;
        o.result = 1;
        break;

    case ScreenActionKind::SpendAttributes: {
        auto* prog = actor.progression();
        auto* attr = actor.attributes();
        if (!prog || !attr) break;
        i32* rows[4] = { &attr->strength, &attr->agility,
                         &attr->intelligence, &attr->endurance };
        i32 spent = 0;
        for (u32 i = 0; i < 4; ++i) {
            // Черновик не верится на слово: очков могло стать меньше,
            // пока экран был открыт, а строка — упереться в потолок.
            i32 add = std::max(0, (i32)a.attrs[i]);
            add = std::min(add, prog->availableAttrPoints - spent);
            add = std::min(add, progression::ATTR_MAX - *rows[i]);
            if (add <= 0) continue;
            *rows[i] += add;
            spent += add;
        }
        prog->availableAttrPoints -= spent;
        if (spent > 0) prog->derivedDirty = true;
        o.spent = spent;
        o.result = spent > 0;
        break;
    }

    case ScreenActionKind::UnlockSkill:
        if (auto* tree = actor.skillTree())
            o.result = tree->unlock((progression::SkillNodeId)a.recipe);
        break;

    // Свои метки — в карте того участника, чьё действие (Р3).
    case ScreenActionKind::AddMarker:
    case ScreenActionKind::EditMarker:
    case ScreenActionKind::RemoveMarker: {
        const ecs::Entity e = actor.entity();
        if (!s.reg.alive(e)) break;
        if (!s.reg.get<map::KnownMap>(e)) s.reg.add(e, map::KnownMap{});
        map::KnownMap* km = s.reg.get<map::KnownMap>(e);
        if (!km) break;
        if (a.kind == ScreenActionKind::AddMarker) {
            u32 number = 0;
            if (km->addMarker(a.at, a.text, a.color, &number)) o.result = (i32)number + 1;
        } else if (a.kind == ScreenActionKind::EditMarker) {
            o.result = km->editMarker(a.marker, a.text, a.color);
        } else {
            o.result = km->removeMarker(a.marker);
        }
        break;
    }
    }
    return o;
}

} // namespace player
