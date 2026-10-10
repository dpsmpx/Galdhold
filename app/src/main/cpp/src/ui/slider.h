/**
 * @file slider.h
 * @brief Интерфейс: immediate-mode UI поверх Vulkan, HUD, меню.
 */
#pragma once
#include "ui_context.h"
#include <functional>
#include <string>

namespace ui {

/// Слайдер: горизонтальный трек с бегунком.
/// Использует UiContext::pointerX() для корректного drag.
///
/// Возвращает true, если значение изменилось в этом кадре.
/// Как показать значение ползунка. Голые «1.20», «0.15», «300» игрок
/// не читает: доля это, секунды или пиксели (docs/audits/UI_UX_AUDIT_V1.md,
/// И21).
enum class SliderUnit : u8 {
    Plain,       ///< число как есть
    Percent,     ///< доля или множитель: 0.85 → «85%»
    PercentInt,  ///< уже в процентах: 85 → «85%»
    PercentOf,   ///< к норме: значение / base → «100%» по умолчанию
    Degrees,     ///< «70°»
    Minutes,     ///< секунды → «5 мин», «5 мин 30 с»
    Meters,      ///< чанки → метры: × base блоков, блок — метр
};

/// Строка значения — та же, что пишет ползунок; для проверок.
std::string sliderValueText(float value, float step, SliderUnit unit, float base);

/// Ползунок. `onChanged` получает новое значение и обязан сохранить
/// его сам: шаг с клавиатуры и геймпада (К5, W6) приходит между
/// кадрами, когда `value` может указывать на переменную ушедшего кадра,
/// и пишет только через `onChanged`.
bool sliderWidget(UiContext& ui,
                  Rect r,
                  float* value,
                  float minV,
                  float maxV,
                  const std::string& label,
                  float step = 0.f,
                  const std::function<void(float)>& onChanged = nullptr,
                  SliderUnit unit = SliderUnit::Plain,
                  float base = 1.f);

/// Включённый переключатель «горит»: заливка акцентом поверх
/// приподнятой панели с такой непрозрачностью (из 255).
constexpr u8 TOGGLE_ON_ALPHA = 84;

/// Переключатель и выбор из списка ТОЛЬКО РИСУЮТ.
///
/// Интерактивную область заводит место вызова: оно одно знает, что
/// делать по тапу, и оно же хранит значение. Виджету нужен лишь номер
/// этой области — чтобы показать нажатие.
///
/// Раньше оба заводили СВОЮ область поверх чужой, с пустым
/// обработчиком. Тап разбирается с конца списка, побеждает
/// зарегистрированный последним — и обработчик места вызова не
/// срабатывал никогда. Девять переключателей настроек, включая язык,
/// автосохранение и снятие ограничения кадров, рисовались, нажимались
/// и не делали ничего.
void toggleWidget(UiContext& ui,
                  Rect r,
                  int interactiveIdx,
                  const bool* value,
                  const std::string& label);

/// Кнопка с двумя состояниями цвета опасности — для настройки, которая
/// может критически снизить производительность («Разрешить тяжёлую
/// нагрузку»): та же форма, что у toggleWidget, но включённая «горит»
/// красным, а подпись своя у каждого состояния.
void dangerToggleWidget(UiContext& ui,
                        Rect r,
                        int interactiveIdx,
                        bool on,
                        const std::string& label);

/// Строка, которой ещё нечего делать: подпись приглушённая и пометка
/// «позже» (`later`). Касаний не берёт.
void laterWidget(UiContext& ui, Rect r, const std::string& label, const std::string& later);

void cycleWidget(UiContext& ui,
                 Rect r,
                 int interactiveIdx,
                 const std::string& label,
                 const char* const* options,
                 u32 count,
                 const u32* index);

} // namespace ui
