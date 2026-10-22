/**
 * @file content.cpp
 * @brief Galdhold: содержимое игры в реестрах движка.
 */
#include "content.h"
#include "../audio/sound_registry.h"
#include "../books/book.h"
#include "../combat/resonance.h"
#include "../combat/weapon.h"
#include "../config/localization.h"
#include "../crafting/recipe.h"
#include "../data/toml.h"
#include "../items/gathering.h"
#include "../items/item_def.h"
#include "../items/loot_table.h"
#include "../map/place_words.h"
#include "../mobs/boss_profile.h"
#include "../mobs/mob_def.h"
#include "../npc/dialogue.h"
#include "../npc/npc_def.h"
#include "../quests/story.h"
#include "../render/flora_models.h"
#include "../settlement/profession.h"
#include "../settlement/stocks.h"
#include "../world/block_types.h"
#include "../world/hazards.h"
#include "../world/prop_catalog.h"
#include <string>

namespace content {

bool registerAll(const platform::Assets& assets) {
    world::registerBlockTypes();
    render::registerFloraContent();
    audio::registerSoundBank();

    data::Errors err;
    // Оружие — первым: предметы, мобы и жители ссылаются на него по
    // имени; предметы — до всего, что ссылается на них по ключу.
    combat::WeaponRegistry::load(assets, err);
    combat::loadFinishers(assets, err);
    // Числа опасностей мира (лава) — ни на что не ссылаются.
    hazards::loadHazards(assets, err);
    // Вещи интерьеров сверяются с блоками — после них.
    world::PropRegistry::load(assets, err);
    items::ItemRegistry::load(assets, err);
    crafting::RecipeRegistry::load(assets, err);
    // Книги называют свой предмет ключом — после предметов и рецептов.
    books::BookRegistry::load(assets, err);
    mobs::MobRegistry::load(assets, err);
    // Профили встречи с боссом называют помощника видом — после тварей.
    mobs::loadBossProfiles(assets, err);
    items::LootRegistry::load(assets, err);
    // Клады называют предметы ключами — после них.
    items::loadTreasures(assets, err);
    // Числа собирательства называют предметы ключами — после них.
    items::loadGathering(assets, err);
    npc::NpcRegistry::load(assets, err);
    // Профессии ссылаются на предметы — после предметов.
    settlement::ProfessionRegistry::load(assets, err);
    // Начальные запасы называют предметы ключами — после них.
    settlement::loadStockRules(assets, err);
    npc::DialogueRegistry::load(assets, err);
    quests::loadStory(assets, err);
    // Приметы мест — ни на что не ссылаются.
    map::loadPlaceWords(assets, err);
    config::loadContentTranslations(assets, err);

    // Житель ссылается на диалог ключом: опечатка в npcs.toml иначе
    // молча оставила бы его немым.
    for (u16 i = 1; i < npc::NPC_COUNT; ++i) {
        const npc::NpcDef& d = npc::npcRegistry().get(i);
        if (d.dialogueRoot[0] && npc::dialogues().get(d.dialogueRoot).nodes.empty())
            err.add(std::string("content/npcs.toml: ") + d.name + ": диалога «" +
                    d.dialogueRoot + "» нет в content/dialogues.toml");
    }
    return err.report("содержимое игры");
}

} // namespace content
