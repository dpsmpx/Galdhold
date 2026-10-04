/**
 * @file game_atlas.h
 * @brief Интерфейс Galdhold: атлас игры — кнопки управления и значки предметов.
 */
#pragma once
#include "../core/types.h"
#include "ui_atlas.h"
#include "ui_context.h"

namespace ui {

/// Место значка предмета в сетке; −1 — значка нет (номер пуст).
/// Места раздаются по порядку номеров зарегистрированных предметов,
/// и раскладку атласа и чтение из него задаёт одна эта функция.
i32 itemIconSlot(u16 itemId);

/// UV значка предмета: [u0, v0, u1, v1]. false — значка нет.
bool itemIconUv(u16 itemId, float out[4]);

/// Атлас интерфейса игры: основа движка (шрифт, белый пиксель), значки
/// и подложки кнопок управления и значки предметов. Значки — модели
/// предметов, отрисованные процессором на прозрачном фоне
/// (render::renderVoxelIcon).
UiAtlasData buildUiAtlas();

/// Значок предмета квадратом size. false — у предмета значка нет.
bool itemIcon(UiContext& ui, u16 itemId, float x, float y, float size, UiColor c);

} // namespace ui
