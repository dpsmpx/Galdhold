/**
 * @file entity_layer.cpp
 * @brief Galdhold в кадре движка: существа, предметы, снаряды, свечение.
 */
#include "entity_layer.h"
#include "../core/log.h"
#include "../items/item_def.h"
#include "../items/inventory.h"
#include "../items/item_models.h"
#include "../player/player.h"
#include "../world/fire.h"
#include "../world/flora_types.h"
#include "../world/voxel_world.h"
#include "../ui/ui_theme.h"
#include <glm/glm.hpp>
#include <vector>

namespace render {

u32 outlineColor(OutlineKind k) {
    switch (k) {
        case OutlineKind::Friend:  return ui::theme::Accent;
        case OutlineKind::Enemy:   return ui::rgba(224, 74, 60, 255);
        case OutlineKind::Neutral: return ui::rgba(232, 236, 242, 255);
        case OutlineKind::None:    break;
    }
    return 0;
}

bool EntityLayer::init(vk::Context& ctx, const platform::Assets* assets,
                       VkDescriptorSetLayout layout) {
    // Необязательные: не собравшийся рендер просто не рисует, кадр идёт.
    if (!mob_.init(ctx, assets, layout))  LOGW("MobRenderer не инициализирован");
    if (!proj_.init(ctx, assets, layout)) LOGW("ProjectileRenderer не инициализирован");
    if (!npc_.init(ctx, assets, layout))  LOGW("NpcRenderer не инициализирован");
    if (!item_.init(ctx, assets, layout)) LOGW("ItemRenderer не инициализирован");
    return true;
}

void EntityLayer::destroy() {
    item_.destroy();
    npc_.destroy();
    proj_.destroy();
    mob_.destroy();
}

void EntityLayer::prepare(vk::Context& ctx, const SceneLayerFrame& f) {
    // Дальность существ — только рисование: за ней они живут как жили.
    mob_.setDrawRange(f.range);
    npc_.setDrawRange(f.range);
    item_.setDrawRange(f.range);
    // Свет моделям — не сквозь стены (ROADMAP 3.5.10).
    mob_.modelRenderer().setLighting(f.lighting);
    npc_.modelRenderer().setLighting(f.lighting);
    item_.modelRenderer().setLighting(f.lighting);
    proj_.modelRenderer().setLighting(f.lighting);

    mob_.rebuild(*f.registry, f.timeSec, f.alpha);
    mob_.upload(ctx);

    // Модель игрока идёт в тот же поток экземпляров, что и NPC: один
    // конвейер и один буфер на всех двуногих.
    //
    // Вид от первого лица — по камере, а не по режиму игрока: в главном
    // меню камера облетает игрока снаружи, в каком бы виде он ни играл.
    // Камера в глазах — тело с ними без головы, вещь в кадре
    // (EyeView, npc_renderer.h).
    npc_.setEyes({ f.cameraInEyes, f.cameraInEyes ? eyes_ : ecs::Entity{}, f.eyeYaw, f.eyePitch });
    npc_.rebuild(*f.registry, f.timeSec, showPlayer_, f.alpha);
    npc_.upload(ctx);

    proj_.rebuild(*f.registry, f.alpha);
    proj_.upload(ctx);

    item_.rebuild(*f.registry, f.timeSec, f.alpha);
    item_.upload(ctx);
}

u32 EntityLayer::renderOpaque(vk::Context& ctx, VkDescriptorSet ds,
                              const math::Frustum& frustum) {
    npc_.render(ctx, ds);
    mob_.render(ctx, ds, frustum);
    // Обводка цели — после моделей существ: их глубина прячет задние
    // грани оболочки, и остаётся контур.
    npc_.renderOutline(ctx, ds);
    mob_.renderOutline(ctx, ds);
    // Только модели: свечение — в полупрозрачном проходе, после неба и
    // воды (см. ProjectileRenderer::renderTransparent).
    proj_.renderOpaque(ctx, ds);
    item_.render(ctx, ds);
    // Существа — по вызову на модель части, а не один вызов на всех: у
    // каждой части свой меш.
    return npc_.drawCount() + mob_.drawCount() + proj_.modelDrawCount() + item_.drawCount();
}

u32 EntityLayer::renderBlended(vk::Context& ctx, VkDescriptorSet ds) {
    // Прозрачные модели — только у предметов на земле (лёд).
    item_.renderBlended(ctx, ds);
    return item_.blendedDrawCount();
}

u32 EntityLayer::renderTransparent(vk::Context& ctx, VkDescriptorSet ds) {
    // Свечение: осадки, осколки, вспышки и заклинания.
    proj_.renderTransparent(ctx, ds);
    return proj_.glowDrawCount();
}

u32 EntityLayer::renderShadow(VkCommandBuffer cmd, VkPipeline pipe, VkPipelineLayout layout,
                              VkDescriptorSet ds, u32 cascade) {
    // Существа и предметы — теми же экземплярами, что и в проходе сцены:
    // мобы, жители (с игроком) и вещи на земле. Снаряды малы и быстры —
    // тень им не нужна. Отбора по каскаду нет: сущностей в кадре
    // десятки, а не тысячи, как растений, и лишняя пара вызовов дешевле
    // отдельной сборки.
    mob_.modelRenderer().renderShadow(cmd, pipe, layout, ds, cascade);
    npc_.modelRenderer().renderShadow(cmd, pipe, layout, ds, cascade);
    item_.modelRenderer().renderShadow(cmd, pipe, layout, ds, cascade);
    return mob_.modelRenderer().shadowInstanceCount() + npc_.modelRenderer().shadowInstanceCount() +
           item_.modelRenderer().shadowInstanceCount();
}

void EntityLayer::scenePipelines(std::vector<vk::GraphicsPipeline*>& out) {
    out.push_back(&mob_.modelRenderer().pipeline());
    out.push_back(&npc_.modelRenderer().pipeline());
    out.push_back(&mob_.modelRenderer().outlinePipeline());
    out.push_back(&npc_.modelRenderer().outlinePipeline());
    out.push_back(&item_.modelRenderer().pipeline());
    out.push_back(&item_.modelRenderer().blendBackPipeline());
    out.push_back(&item_.modelRenderer().blendFrontPipeline());
    out.push_back(&proj_.glowPipeline());
    out.push_back(&proj_.modelRenderer().pipeline());
}

OutlineTarget aimOutline(const world::VoxelWorld& world, const physics::RayHit& hit,
                         const player::Player* player, bool aimFrame) {
    OutlineTarget o{};
    if (!hit.hit) return o;
    const glm::ivec3 b = hit.block;
    i32 y0 = b.y, y1 = b.y;
    world.fellRange(b.x, b.y, b.z, y0, y1);
    o.visible = true;
    o.min  = glm::vec3((f32)b.x, (f32)y0, (f32)b.z);
    o.size = glm::vec3(1.f, (f32)(y1 - y0 + 1), 1.f);
    // Поставленный факел обводится по своей модели: рамка во весь блок
    // вокруг тонкой палки читалась бы пустым кубом. Висящий на стене —
    // по модели со скобой, у той стены, на которой висит.
    // Вещь интерьера — по своей модели и повороту, который дают соседи.
    glm::vec3 lo, hi;
    i32 wall = world::TORCH_ON_FLOOR;
    if (hit.blockType == world::TORCH) {
        world::VoxelReader r(world);
        wall = world::torchWall([&](i32 x, i32 y, i32 z) { return r.isSolid(x, y, z); },
                                b.x, b.y, b.z);
    } else if (world::isPropBlock(hit.blockType)) {
        world::VoxelReader r(world);
        wall = (i32)world::propQuarter([&](i32 x, i32 y, i32 z) { return r.at(x, y, z); },
                                       hit.blockType, b.x, b.y, b.z);
    }
    if (items::placedModelBox(hit.blockType, wall, lo, hi)) {
        o.min  = glm::vec3((f32)b.x, (f32)b.y, (f32)b.z) + lo;
        o.size = hi - lo;
    }

    f32 progress = 0.f, pulse = 0.f, refused = 0.f;
    bool active = false;
    if (player) {
        const player::Mining& m = player->mining;
        // Набитое показываем только на том блоке, который и бьют.
        if (m.block == b && m.blockType == hit.blockType) {
            progress = m.progress;
            active   = m.active;
            // Стук гаснет за первую треть промежутка между стуками.
            if (active)
                pulse = glm::clamp((m.hitTimer - player::MINE_HIT_PERIOD * 0.66f) /
                                   (player::MINE_HIT_PERIOD * 0.34f), 0.f, 1.f);
        }
        refused = player->mineRefused;
    }
    // Рамка цели выключена: без удара по блоку рамки нет, набитое —
    // есть.
    if (!aimFrame && progress <= 0.f && !active && refused <= 0.f) return OutlineTarget{};
    outlineStyle(o, progress, active, refused, pulse);
    return o;
}

PointLight wornLight(u16 block, const glm::vec3& feet) {
    return LightField::carriedLight(block, feet, BELT_LIGHT_HEIGHT, BELT_LIGHT_DIM);
}

void carriedLights(const ecs::Registry& reg, ecs::Entity body, const glm::vec3& feet,
                   std::vector<PointLight>& out) {
    const items::Inventory* inv = reg.get<items::Inventory>(body);
    if (!inv) return;
    // В руке: светильник-блок в активной ячейке ряда быстрых предметов
    // (как Player::selectedBlock) — или вещь, что светит (фонарь
    // смотрителя, 3.2.11): положенный в ряд, он светит из руки, как факел.
    const items::ItemStack& s = inv->activeSlot();
    const items::ItemDef& d = items::items().get(s.itemId);
    u16 held = !s.empty() && d.category == items::ItemCategory::Block ? d.payload.blockId : 0;
    if (LightField::lightOfBlock(held, glm::ivec3(0)).power <= 0.f) held = s.empty() ? 0 : d.lightBlock;
    if (held) out.push_back(LightField::heldLight(held, feet));
    // Фонарь на поясе (ROADMAP 3.2.11): надетое, что светит, — у бедра;
    // сломанное не светит, как и не защищает.
    if (const u16 lb = inv->wornLightBlock()) out.push_back(wornLight(lb, feet));
}

void gameLights(const ecs::Registry& reg, sim::Participants who, std::vector<PointLight>& out) {
    out.clear();
    for (const sim::ParticipantView& p : who)
        if (p.entity.valid()) carriedLights(reg, p.entity, p.position, out);
    // Цвет пламени — тот же, что у огня в сетке чанка.
    constexpr world::BlockColor fc = world::FireField::LIGHT_COLOR;
    const glm::vec3 flame = glm::vec3((f32)((fc >> 24) & 0xFFu), (f32)((fc >> 16) & 0xFFu),
                                      (f32)((fc >> 8) & 0xFFu)) / 255.f;
    if (const auto* fire = reg.service<world::FireField>())
    for (const world::FireGlow& fg : fire->glows()) {
        if (fg.power <= 0.f) continue;
        PointLight l;
        l.pos    = fg.pos;
        l.color  = flame;
        l.radius = fg.radius;
        l.power  = fg.power;
        // Пятно на поверхности террейну светит из сетки (ROADMAP 3.5.10).
        l.inMesh = fg.fixed;
        out.push_back(l);
    }
}

} // namespace render
