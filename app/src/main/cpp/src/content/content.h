/**
 * @file content.h
 * @brief Galdhold: содержимое игры в реестрах движка.
 */
#pragma once

namespace platform { class Assets; }

namespace content {

/// Зарегистрировать содержимое Galdhold. Звать на старте, до первого
/// мира: движок своего содержимого, кроме воздуха, не знает.
///
/// Два источника (DECISIONS Р8). Кодом — то, что генерируется или
/// связано с кодом рендера: блоки (world::registerBlockTypes), виды
/// растений и их модели (render::registerFloraContent), звуки
/// (audio::registerSoundBank). Файлами TOML из ассетов (`content/…`,
/// на Android — из APK, на компьютере — с диска) — то, что правится
/// без компиляции: оружие (content/weapons.toml) и формы финишера
/// по нему (content/finishers.toml), вещи интерьеров
/// (content/props.toml), предметы (content/items.toml), рецепты
/// (content/recipes.toml), книги (content/books.toml), виды мобов
/// (content/mobs.toml), добыча с них (content/loot.toml),
/// собирательство (content/gathering.toml), виды жителей
/// (content/npcs.toml), их ремёсла (content/professions.toml), диалоги
/// (content/dialogues.toml), главы сюжета (content/story.toml) и
/// перевод всего этого (content/lang/*.toml).
///
/// Возвращает false, если в файлах контента нашлись ошибки; они уже
/// в журнале, а игра идёт дальше с тем, что прочлось.
bool registerAll(const platform::Assets& assets);

} // namespace content
