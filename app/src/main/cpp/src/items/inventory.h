/**
 * @file inventory.h
 * @brief Предметы: определения, инвентарь, лут, подбор, использование.
 */
#pragma once
#include "../core/types.h"
#include "item_stack.h"
#include <array>

namespace items {

/// Инвентарь:
///   - 27 основных слотов
///   -  9 слотов хотбара
///   -  4 слота брони (голова, тело, ноги, ступни)
///   -  3 слота украшений (кольцо, амулет, пояс)
/// Итого 43 слота. Оружие в руке лежит не здесь, а в
/// combat::EquippedWeapon.
constexpr u32 INV_MAIN_SLOTS    = 27;
constexpr u32 INV_HOTBAR_SLOTS  =  9;
constexpr u32 INV_ARMOR_SLOTS   =  4;
/// Аксессуары: кольцо, амулет и пояс (пояс — ROADMAP 3.2.11: на нём
/// висит фонарь смотрителя).
constexpr u32 INV_ACC_SLOTS     =  3;

constexpr u32 INV_MAIN_OFFSET   = 0;
constexpr u32 INV_HOTBAR_OFFSET = INV_MAIN_SLOTS;
constexpr u32 INV_ARMOR_OFFSET  = INV_HOTBAR_OFFSET + INV_HOTBAR_SLOTS;
constexpr u32 INV_ACC_OFFSET    = INV_ARMOR_OFFSET + INV_ARMOR_SLOTS;
constexpr u32 INV_TOTAL_SLOTS   = INV_ACC_OFFSET + INV_ACC_SLOTS;  // 43

/// Слоты брони по назначению.
enum ArmorSlot : u32 {
    ARMOR_HEAD  = 0,
    ARMOR_CHEST = 1,
    ARMOR_LEGS  = 2,
    ARMOR_FEET  = 3,
};

/// Слоты аксессуаров по назначению.
enum AccessorySlot : u32 {
    ACC_RING   = 0,
    ACC_AMULET = 1,
    ACC_BELT   = 2,
};

/// Ячейка сумки, куда надевается предмет с этим местом;
/// INV_TOTAL_SLOTS — никуда (не экипировка).
u32 equipSlotIndex(EquipSlot slot);

/// Ячейка экипировки (брони или украшения)?
inline bool isEquipSlot(u32 slot) {
    return slot >= INV_ARMOR_OFFSET && slot < INV_TOTAL_SLOTS;
}

/// Можно ли положить предмет в ячейку. Обычные ячейки берут всё; в
/// ячейку экипировки ложится только то, что надевается именно туда:
/// меч в ячейке шлема не защищал бы ничего, а сапоги на пальце
/// давали бы защиту кольца. Пустое (ITEM_NONE) — можно везде.
bool slotAccepts(u32 slot, u16 itemId);

/// Индекс активного слота хотбара: 0..8
using HotbarIndex = u8;

/// Результат попытки добавить предмет. Может быть частичным.
struct AddResult {
    u16 added  = 0;    // сколько реально добавлено
    u16 leftover = 0;  // сколько не влезло

    bool full()      const { return leftover == 0; }
    bool noneAdded() const { return added == 0; }
};

/// Inventory — компонент ECS, но также самостоятельная структура.
/// Все операции — потокобезопасно только через внешний mutex
/// (в игровом потоке).
struct Inventory {
    std::array<ItemStack, INV_TOTAL_SLOTS> slots{};
    HotbarIndex activeHotbar = 0;

    /// ---- Прямой доступ к слоту ----
    ItemStack&       at(u32 index)       { return slots[index]; }
    const ItemStack& at(u32 index) const { return slots[index]; }

    /// ---- Хотбар ----
    ItemStack&       hotbarSlot(u32 i)       { return slots[INV_HOTBAR_OFFSET + i]; }
    const ItemStack& hotbarSlot(u32 i) const { return slots[INV_HOTBAR_OFFSET + i]; }
    ItemStack&       activeSlot()            { return hotbarSlot(activeHotbar); }
    const ItemStack& activeSlot() const      { return hotbarSlot(activeHotbar); }

    /// ---- Основные операции ----
    /// Добавить стек. Возвращает, сколько влезло и сколько осталось.
    AddResult addStack(const ItemStack& stack);

    /// Добавить N одного и того же предмета.
    AddResult addItem(u16 itemId, u16 count);

    /// Удалить N предметов с этого itemId. Возвращает,
    /// сколько реально удалено.
    u16 removeItem(u16 itemId, u16 count);

    /// Удалить с конкретного слота N штук.
    u16 removeFromSlot(u32 slotIndex, u16 count);

    /// Обменять содержимое двух слотов. false — обмен не сделан:
    /// номер вне сумки или предмет не годится в ячейку экипировки
    /// (slotAccepts).
    bool swapSlots(u32 a, u32 b);

    /// Взять полностью стек из слота (для курсора drag-and-drop).
    /// Возвращает содержимое, слот становится пустым.
    ItemStack takeStack(u32 slotIndex);

    /// Положить стек в слот. Возвращает leftover (сколько
    /// не влезло). Если слот не пуст и не совместим — не трогаем;
    /// в ячейку экипировки — только то, что туда надевается.
    AddResult putStack(u32 slotIndex, const ItemStack& stack);

    /// ---- Поиск / количество ----
    u32  countOf(u16 itemId) const;
    bool has(u16 itemId, u16 amount) const;
    /// Влезет ли столько в сумку и пояс — туда, куда кладёт
    /// addStack. Ячейки экипировки не в счёт: подобранное туда не
    /// ложится.
    bool hasSpaceFor(u16 itemId, u16 amount) const;

    /// Найти первый слот с этим itemId. Возвращает -1, если нет.
    i32  findItem(u16 itemId) const;

    /// ---- Массовые операции ----
    void clearAll();

    bool isEmpty() const;

    /// ---- Сортировка ----
    /// Сортирует основные слоты (не хотбар) по: категория → itemId.
    void sortMain();

    /// ---- Экипировка ----
    /// Что даёт всё надетое вместе; сломанное не в счёт.
    EquipBonus wornBonus() const;
    /// Каким блоком светит надетое (ItemDef::lightBlock: фонарь на
    /// поясе, ROADMAP 3.2.11); 0 — ничто надетое не светит. Сломанное
    /// не светит, как и не защищает.
    u16 wornLightBlock() const;

    /// Отпечаток надетого: меняется, когда надели, сняли или что-то
    /// из надетого сломалось. По нему прогрессия узнаёт, что
    /// производные пора пересчитать, не пересчитывая их каждый кадр.
    u32 equipmentSignature() const;

    /// Пропущенный удар тупит надетую броню на единицу. Возвращает,
    /// сколько вещей этим сломалось.
    u32 wearArmor();

    /// ---- Сводки для UI ----
    u32 usedSlotCount()  const;      // сколько слотов занято
};

} // namespace items
