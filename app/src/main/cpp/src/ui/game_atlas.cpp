/**
 * @file game_atlas.cpp
 * @brief Интерфейс VoxelRPG: атлас игры — кнопки управления и значки предметов.
 */
#include "game_atlas.h"
#include "control_icons.h"
#include "../items/item_def.h"
#include "../items/item_models.h"
#include "../render/voxel_model.h"
#include <vector>

namespace ui {

namespace {

/// Места значков по номерам предметов, по порядку регистрации.
const std::vector<i16>& iconSlots() {
    static const std::vector<i16> slots = [] {
        std::vector<i16> t(items::ITEM_MAX_DEFS, (i16)-1);
        i16 next = 0;
        for (u16 id = 1; id < items::ITEM_MAX_DEFS; ++id) {
            if (!items::items().get(id).name) continue;
            if ((u32)next >= ICON_CAPACITY) break;
            t[id] = next++;
        }
        return t;
    }();
    return slots;
}

} // namespace

i32 itemIconSlot(u16 itemId) {
    const auto& t = iconSlots();
    return itemId < t.size() ? (i32)t[itemId] : -1;
}

bool itemIconUv(u16 itemId, float out[4]) {
    return iconSlotUv(itemIconSlot(itemId), out);
}

UiAtlasData buildUiAtlas() {
    UiAtlasData a = buildBaseAtlas();

    // Значки и подложки кнопок управления — справа от шрифта, в той
    // же полосе (ui/control_icons.h).
    for (u32 i = 0; i < CONTROL_ICON_COUNT; ++i) {
        const u32 x = CONTROL_ATLAS_X + i * CONTROL_ICON_PX;
        drawControlIcon((ControlIcon)i,
                        &a.pixels[((usize)CONTROL_ATLAS_Y * a.width + x) * 4],
                        a.width * 4);
    }
    for (u32 k = 0; k < 2; ++k) {
        const u32 x = CONTROL_ATLAS_X + k * PAD_DISC_PX;
        drawPadDisc(k == 1, &a.pixels[((usize)PAD_DISC_ATLAS_Y * a.width + x) * 4],
                    a.width * 4);
    }

    // Значки предметов: модель каждого предмета, отрисованная на
    // прозрачном фоне прямо в свою клетку атласа.
    for (u16 id = 1; id < items::ITEM_MAX_DEFS; ++id) {
        const i32 slot = itemIconSlot(id);
        if (slot < 0) continue;
        const u32 x = iconSlotX(slot);
        const u32 y = iconSlotY(slot);
        render::renderVoxelIcon(items::itemModel(id), ICON_SIZE,
                                &a.pixels[((usize)y * a.width + x) * 4], a.width * 4);
    }


    return a;
}

bool itemIcon(UiContext& ui, u16 itemId, float x, float y, float size, UiColor c) {
    float uv[4];
    if (!itemIconUv(itemId, uv)) return false;
    ui.atlasQuad(uv, x, y, size, size, c);
    return true;
}

} // namespace ui
