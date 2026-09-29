/**
 * @file content.h
 * @brief VoxelRPG: содержимое игры в реестрах движка.
 */
#pragma once

namespace content {

/// Зарегистрировать содержимое VoxelRPG в реестрах движка: блоки
/// (world::registerBlockTypes), виды растений и их модели
/// (render::registerFloraContent), звуки (audio::registerSoundBank). Звать на старте, до первого мира:
/// движок своего содержимого, кроме воздуха, не знает. Повторный вызов
/// ничего не делает.
void registerAll();

} // namespace content
