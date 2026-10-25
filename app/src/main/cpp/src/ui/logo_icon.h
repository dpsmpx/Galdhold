/**
 * @file logo_icon.h
 * @brief Значок игры: монограмма «GH» из вектора логотипа, нарисованная
 * в память при запуске.
 *
 * Решение автора 12 октября 2026 (`docs/direction/DECISIONS.md`,
 * история): значок окна и панели задач на компьютере — из вектора
 * логотипа (`docs/brand/galdhold_logo.svg`), нарисованный программой.
 * Решение автора 25 октября 2026: и у файла `Galdhold.exe` — тот же
 * значок; `.ico` рисует сборка Windows (`tools/windows/make_icon.cpp`,
 * encodeLogoIco) и кладёт в ресурсы программы. В репозитории растра
 * нет. Облик — как у значка Android
 * (`res/drawable/ic_launcher_foreground.xml`): монограмма посередине
 * белого поля.
 */
#pragma once
#include "../core/types.h"
#include <vector>

namespace ui {

/// Грань логотипа: многоугольник и линейный градиент от (x1, y1) цветом
/// `from` до (x2, y2) цветом `to` — в координатах рисунка логотипа
/// (`LOGO_W` × `LOGO_H`, ось Y вниз), цвета — 0xRRGGBB.
struct LogoFace {
    u32 first = 0, count = 0;   ///< вершины — в logoPoints(), по две координаты
    f32 x1 = 0.f, y1 = 0.f, x2 = 0.f, y2 = 0.f;
    u32 from = 0, to = 0;
};
constexpr f32 LOGO_W = 455.f;
constexpr f32 LOGO_H = 523.f;

/// Грани в порядке рисования — каждая следующая поверх прежних.
const LogoFace* logoFaces(u32& count);
/// Вершины граней: x, y подряд.
const f32* logoPoints(u32& count);

/// Значок `size` × `size`: белое поле со скруглёнными углами и
/// монограмма посередине, со сглаживанием. RGBA8 по строкам сверху
/// вниз, без премультипликации; вне поля — прозрачно.
void drawLogoIcon(i32 size, std::vector<u8>& rgba);

/// Размеры значка в `.ico` программы Windows — от строки списка
/// проводника до крупных значков.
constexpr i32 LOGO_ICO_SIZES[] = { 16, 24, 32, 48, 64, 256 };

/// Файл `.ico` значка: по кадру drawLogoIcon на каждый LOGO_ICO_SIZES —
/// 32-битный DIB (BGRA, строки снизу вверх) и маска AND (прозрачное —
/// единицей). Без меток времени: одни байты на любой сборке.
void encodeLogoIco(std::vector<u8>& out);

} // namespace ui
