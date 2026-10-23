/**
 * @file entity_layer.h
 * @brief Galdhold в кадре движка: существа, предметы, снаряды, свечение.
 *
 * Слой сцены игры (render/scene_layer.h). Кадр — ландшафт, растения,
 * небо, вода, тени — рисует движок; всё, что Galdhold ставит в мир
 * сверх этого, рисует этот слой: мобы, жители вместе с игроком,
 * предметы на земле и печати вихря, снаряды и вспышки ударов, а ещё осадки
 * и осколки — они идут тем же потоком свечения, что и заклинания.
 */
#pragma once
#include "scene_layer.h"
#include "box_instance.h"
#include "mob_renderer.h"
#include "npc_renderer.h"
#include "item_renderer.h"
#include "projectile_renderer.h"
#include "block_outline.h"
#include "lights.h"
#include "../physics/raycast.h"
#include "../world/voxel_world.h"
#include "../sim/participants.h"
#include <vector>

namespace player { class Player; }

namespace render {

/// Кого обводят под прицелом (решение автора 13 октября 2026): житель —
/// свой, враг, прочие живые.
enum class OutlineKind : u8 { None, Friend, Enemy, Neutral };
/// Цвет обводки (R в старшем байте): свой — цветом акцента интерфейса
/// (ui::theme::Accent), враг — красным, прочий — светлым.
u32 outlineColor(OutlineKind k);

class EntityLayer final : public SceneLayer {
public:
    bool init(vk::Context& ctx, const platform::Assets* assets,
              VkDescriptorSetLayout layout) override;
    void destroy() override;
    void prepare(vk::Context& ctx, const SceneLayerFrame& frame) override;
    u32 renderOpaque(vk::Context& ctx, VkDescriptorSet ds,
                     const math::Frustum& frustum) override;
    u32 renderBlended(vk::Context& ctx, VkDescriptorSet ds) override;
    u32 renderTransparent(vk::Context& ctx, VkDescriptorSet ds) override;
    u32 renderShadow(VkCommandBuffer cmd, VkPipeline pipe, VkPipelineLayout layout,
                     VkDescriptorSet ds, u32 cascade) override;
    void scenePipelines(std::vector<vk::GraphicsPipeline*>& out) override;

    /// Рисовать ли игрока: в игре и в меню — да, в ролике и стенде его
    /// нет. Его модель идёт в поток двуногих вместе с жителями.
    void setShowPlayer(bool show) { showPlayer_ = show; }
    /// Чьими глазами смотрит камера, когда она в глазах
    /// (SceneLayerFrame::cameraInEyes): это тело рисуется от первого
    /// лица — без головы, вещь в кадре. Невалидна — ничьими (прибитая
    /// отладочная камера), и игроков тогда не видно.
    void setEyes(ecs::Entity body) { eyes_ = body; }
    /// Существо под прицелом игрока — обвести по силуэту цветом того,
    /// кто он (outlineColor); None — никого (решение автора 13 октября
    /// 2026).
    void setOutline(ecs::Entity e, OutlineKind kind) {
        const ecs::Entity who = kind != OutlineKind::None ? e : ecs::Entity{};
        npc_.setOutline(who, outlineColor(kind));
        mob_.setOutline(who, outlineColor(kind));
    }

    /// Осадки и частицы на этот кадр. Зовутся ДО prepareFrame.
    /// У частиц первые `material` — вещество (ProjectileRenderer::setParticles).
    void setPrecip(const BoxInstance* data, u32 count) { proj_.setPrecip(data, count); }
    void setParticles(const BoxInstance* data, u32 count, u32 material) {
        proj_.setParticles(data, count, material);
    }

    // ---- Для сводки кадров ----
    u32 mobInstances()      const { return mob_.instanceCount(); }
    u32 npcInstances()      const { return npc_.instanceCount(); }
    u32 itemInstances()     const { return item_.instanceCount(); }
    u32 projInstances()     const { return proj_.instanceCount(); }
    u32 precipInstances()   const { return proj_.precipCount(); }
    u32 particleInstances() const { return proj_.particleCount(); }

private:
    MobRenderer        mob_;
    NpcRenderer        npc_;
    ItemRenderer       item_;
    ProjectileRenderer proj_;
    bool               showPlayer_ = true;
    ecs::Entity        eyes_{};
};

/// Рамка под прицелом: у ствола — весь столб (VoxelWorld::fellRange,
/// то же правило, по которому он и валится), у поставленного факела —
/// его модель; набитое добычей — только на том блоке, который бьют.
/// `aimFrame` — рамка прицела над блоком, который не бьют (настройка
/// «Рамка цели», 3.3.5); набитое на блоке под ударом видно всегда.
OutlineTarget aimOutline(const world::VoxelWorld& world, const physics::RayHit& hit,
                         const player::Player* player, bool aimFrame = true);

/// Источники света, которые знает только игра: факел или фонарь в
/// руке и фонарь на поясе каждого участника с телом (Р3: у второго
/// игрока свой свет) и огонь — горящие пятна, горящие существа и струя
/// из ладони.
void gameLights(const ecs::Registry& reg, sim::Participants who, std::vector<PointLight>& out);

/// Свет, который несёт тело `body` со ступнями в `feet`: светильник в
/// активной ячейке сумки и надетый фонарь. Без сумки — ничего.
void carriedLights(const ecs::Registry& reg, ecs::Entity body, const glm::vec3& feet,
                   std::vector<PointLight>& out);

/// Огонь на поясе (items::ItemDef::lightBlock — фонарь смотрителя,
/// ROADMAP 3.2.11): тот же блок, что светит, но висит у бедра и прикрыт
/// стеклом — ниже и слабее несомого в руке. Руки при этом свободны.
/// Числа пояса — игровые, не движка (Р1).
PointLight wornLight(u16 block, const glm::vec3& feet);
constexpr f32 BELT_LIGHT_HEIGHT = 0.95f;
constexpr f32 BELT_LIGHT_DIM    = 0.75f;

} // namespace render
