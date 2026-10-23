/**
 * @file npc_renderer.h
 * @brief Рендер: жители и игрок воксельными моделями, предмет в руке, метки.
 */
#pragma once
#include "../core/types.h"
#include "../vk/vk_context.h"
#include "../ecs/registry.h"
#include "creature_models.h"
#include "voxel_model_renderer.h"
#include "../entity/locomotion.h"
#include "../entity/part_models.h"
#include "../platform/assets.h"
#include <glm/glm.hpp>
#include <vector>

namespace render {

/// Вид от первого лица: чьими глазами смотрит камера и куда.
///
/// Тело с этими глазами рисуется без головы (на её месте камера), лицом
/// туда, куда смотрит камера, и чуть позади неё — внизу видны грудь и
/// ноги; рука с вещью держит её перед собой, и вещь видна внизу кадра
/// (решение автора 23 октября 2026). Прочие участники — как обычно
/// (Р3): безголовым рисуется только тело с этими глазами.
struct EyeView {
    bool        inEyes = false;   ///< камера в глазах
    /// Чьи глаза. Невалидна при камере в глазах — ничьи (прибитая
    /// отладочная камера): игроков тогда не видно, как и прежде.
    ecs::Entity body{};
    f32         yaw = 0.f;        ///< куда смотрит камера, радианы
    f32         pitch = 0.f;      ///< наклон взгляда, вверх — больше нуля
};

/// Кисть с вещью от правого плеча — в осях взгляда: вправо, вверх,
/// вперёд, блоков. От плеча, а не от глаз: рука короче, чем от плеча
/// до глаз. Подобрано перебором так, что вещь поднимается из нижнего
/// правого угла кадра и не доходит до прицела при наклоне от −83° до
/// +81° и соотношении сторон экрана от 4:3 до 2,2:1
/// (testFirstPersonBody).
constexpr f32 FP_REACH_RIGHT = 0.05f, FP_REACH_UP = -0.10f, FP_REACH_FORWARD = 0.50f;
/// На сколько тело отступает назад от глаз, глядя под ноги, блоков:
/// глаза оказываются перед грудью, и внизу видны грудь и ноги, а не
/// верх плеч. Глядя прямо, тело — под глазами.
constexpr f32 FP_BODY_BACK_DOWN = 0.30f;
/// На сколько тело выходит вперёд, глядя вверх, блоков: плечо ниже
/// глаз, и выше рука не поднимется — вещь осталась бы под кадром. Тела
/// при этом не видно: оно ниже кадра.
constexpr f32 FP_BODY_AHEAD_UP = 0.20f;
/// Факел от первого лица — стоймя, пламенем вверх: наклон вперёд и к
/// середине кадра, радианы. Вдоль предплечья, как от третьего лица, он
/// клонился бы пламенем к камере.
constexpr f32 FP_UPRIGHT_LEAN = 0.45f, FP_UPRIGHT_IN = 0.15f;
/// Какую долю наклона взгляда вверх факел повторяет.
constexpr f32 FP_UPRIGHT_FOLLOW = 0.5f;

/// Куда вынесена кисть от плеча при наклоне взгляда `pitch` — в осях
/// модели (anim::AnimState::holdAt).
///
/// Удар, защита и жест сбора от первого лица ведут саму эту точку: у
/// каждой дуги — точка замаха (`attack` = −1) и точка удара (+1) в осях
/// взгляда, у защиты — кисть перед лицом, у жеста — к прицелу, куда
/// смотрят на куст. Повороты суставов третьего лица (anim::attackPose),
/// положенные на поднятую руку, уводили кисть за камеру.
glm::vec3 firstPersonReach(f32 pitch, anim::AttackShape shape = anim::AttackShape::None,
                           f32 attack = 0.f, f32 guard = 0.f, f32 gather = 0.f);
/// На сколько тело позади глаз при наклоне взгляда `pitch`.
f32 firstPersonBack(f32 pitch);

/// Двуногие — жители и игрок — воксельными моделями того же вокселя,
/// что у предметов и мобов.
///
/// В руке рисуется модель самого предмета: меч стражника — тот же
/// «Iron Sword», что лежит на земле, воксель в воксель. Метки над
/// старостой и торговцем — воксельные «!» и монета, а не плоские
/// цветные коробки.
class NpcRenderer {
public:
    bool init(vk::Context& ctx, const platform::Assets* mgr, VkDescriptorSetLayout descLayout);
    void destroy();

    /// Меши: все облики жителей, игрок, метки, оружие. Без видеокарты.
    void buildModels();

    /// timeSec — монотонное время кадра: на нём идёт дыхание в покое.
    /// Фаза шага берётся из ecs::Gait, она идёт путём.
    /// showPlayer — рисовать ли игроков (в ролике и стенде их нет);
    /// тело, чьими глазами смотрит камера, — по setEyes.
    /// alpha — доля между тактами симуляции (ecs/interpolation.h).
    void rebuild(ecs::Registry& reg, f32 timeSec, bool showPlayer, f32 alpha = 1.f);
    /// Камера в глазах — чьих и куда смотрит; до rebuild.
    void setEyes(const EyeView& v) { eyes_ = v; }
    void upload(vk::Context& ctx);
    /// set передаётся явно и привязывается своим layout'ом.
    void render(vk::Context& ctx, VkDescriptorSet set);

    u32 instanceCount() const { return models_.instanceCount(); }
    u32 drawCount() const { return models_.drawCount(); }

    /// Что будет нарисовано этим кадром — до upload.
    const ModelInstances& frame() const { return models_.pending(); }
    /// Что этим кадром бросает тень, не будучи видно, — голова тела, чьими
    /// глазами смотрит камера.
    const ModelInstances& shadowOnly() const { return models_.modelShadowOnly(); }
    const CreatureModels& models() const { return set_; }
    /// Меш модели предмета в руке; NONE — у предмета её нет.
    u32 heldMesh(u16 itemId) const {
        return itemId < heldMesh_.size() ? heldMesh_[itemId] : CreatureModels::NONE;
    }
    u32 markerMesh(entity::Marker m) const { return markerMesh_[(u32)m]; }

    /// Модели — для пересборки конвейера под проход сцены (MSAA).
    /// Дальность рисования (config::EntityDistance), до rebuild.
    void setDrawRange(const DrawRange& r) { range_ = r; }
    /// Житель под прицелом игрока — обвести цветом `rgba`
    /// (VoxelModelRenderer::markOutline); e невалидна — никого.
    void setOutline(ecs::Entity e, u32 rgba) { outlined_ = e; outlineColor_ = rgba; }
    void renderOutline(vk::Context& ctx, VkDescriptorSet set) { models_.renderOutline(ctx, set); }
    VoxelModelRenderer& modelRenderer() { return models_; }
private:
    ecs::Entity outlined_{};
    u32         outlineColor_ = 0;
    /// Игрок — такой же двуногий; своего конвейера ему не нужно.
    void appendPlayer(ecs::Registry& reg, f32 timeSec, f32 alpha);
    /// Что в руке: надетое оружие, а с пустой рукой — выбранное на
    /// поясе, если это держат в руке. 0 — ничего.
    u16 heldItem(const ecs::Registry& reg, ecs::Entity e) const;
    /// Оружие в руке — у всякого, у кого оно есть.
    /// `firstPerson` — тело, чьими глазами смотрит камера: стоящую вещь
    /// (факел) оно держит стоймя (FP_UPRIGHT_LEAN).
    void appendHeld(ecs::Registry& reg, ecs::Entity e, const entity::Rig& rig,
                    const entity::Pose& pose, const glm::vec3& root, f32 yaw, f32 flash,
                    bool firstPerson = false);

    DrawRange          range_{};
    EyeView            eyes_{};
    VoxelModelRenderer models_;
    CreatureModels     set_;
    std::vector<u32>   heldMesh_;
    u32                markerMesh_[(u32)entity::Marker::Count]{};
    bool               built_ = false;
};

} // namespace render
