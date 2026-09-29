/**
 * @file ui_atlas.h
 * @brief Интерфейс: атлас — шрифт, белый пиксель и сетка значков.
 *
 * Движок кладёт в атлас шрифт и пиксель заливки; что рисовать в
 * остальной полосе и в сетке значков, решает игра (у VoxelRPG —
 * ui/game_atlas.h: кнопки управления и значки предметов).
 */
#pragma once
#include "../core/types.h"
#include <vector>

namespace ui {

/// ---- Раскладка атласа интерфейса ----
///
/// Атлас один на весь интерфейс: шрифт, белый пиксель заливки и
/// значки. Один атлас — один набор дескрипторов и один
/// вызов отрисовки на кадр, сколько бы значков ни было на экране.
///
/// Шрифт — в левом верхнем углу 128×64, как было всегда; под ним
/// сетка значков по ICON_SIZE пикселей.
constexpr u32 UI_ATLAS_W    = 1024;
constexpr u32 UI_ATLAS_H    = 512;
constexpr u32 FONT_REGION_H = 64;
/// Значок, пикселей. Шестьдесят четыре — столько, сколько
/// занимает ячейка пояса на телефоне: выборка ближайшего текселя
/// ни растягивает, ни прореживает значок заметно.
constexpr u32 ICON_SIZE     = 64;
constexpr u32 ICON_COLS     = UI_ATLAS_W / ICON_SIZE;
constexpr u32 ICON_ROWS     = (UI_ATLAS_H - FONT_REGION_H) / ICON_SIZE;
constexpr u32 ICON_CAPACITY = ICON_COLS * ICON_ROWS;

/// Левый верхний угол клетки значка в атласе, пикселей.
inline u32 iconSlotX(i32 slot) { return ((u32)slot % ICON_COLS) * ICON_SIZE; }
inline u32 iconSlotY(i32 slot) { return FONT_REGION_H + ((u32)slot / ICON_COLS) * ICON_SIZE; }

/// UV клетки значка: [u0, v0, u1, v1]. false — такой клетки нет.
bool iconSlotUv(i32 slot, float out[4]);

struct UiAtlasData {
    std::vector<u8> pixels;
    u32 width  = UI_ATLAS_W;
    u32 height = UI_ATLAS_H;
    /// Размер ячейки шрифта (с паддингом)
    u32 cellW = 6;
    u32 cellH = 8;
    // UV белого пикселя (центр текселя)
    float whiteU = 0.f;
    float whiteV = 0.f;
    /// UV клетки символа по коду Юникода: [u0,v0,u1,v1].
    /// Латиница и кириллица лежат в одном атласе.
    void glyphUv(int codepoint, float out[4]) const;
};

/// Основа атласа: шрифт 5x7 и белый пиксель, остальное прозрачно.
/// Генерируется в памяти без внешних файлов; значки дорисовывает
/// игра поверх.
UiAtlasData buildBaseAtlas();

} // namespace ui
