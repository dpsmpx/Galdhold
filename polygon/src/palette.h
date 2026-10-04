/**
 * @file palette.h
 * @brief Полигон: своя палитра блоков из polygon/data/palette.toml.
 *
 * Блоки Galdhold полигону не нужны и недоступны: он собирается только
 * из движка. Реестр блоков движка (world::blocks()) он наполняет сам,
 * из своего файла, — тем же путём, каким игра наполняет его своими.
 */
#pragma once
#include "core/types.h"

namespace platform { class Assets; }
namespace data { class Errors; }

namespace polygon {

/// Номера блоков палитры — их знают тестовые миры.
struct Palette {
    u16 tileLight = 0;
    u16 tileDark  = 0;
    u16 rock      = 0;
    u16 turf      = 0;
    u16 soil      = 0;
    u16 glass     = 0;
    u16 water     = 0;
    u16 lamp      = 0;
    u16 markRed   = 0;
    u16 markBlue  = 0;
    u16 bedrock   = 0;
};

/// Прочитать content/palette.toml и зарегистрировать блоки в движке.
/// Всё, что тестовым мирам нужно, обязано быть описано.
bool loadPalette(const platform::Assets& assets, data::Errors& err);

/// Палитра после loadPalette.
const Palette& palette();

} // namespace polygon
