/**
 * @file projectile_renderer.h
 * @brief Рендер: меширование чанков, отсечение, инстансинг, камера.
 */
#pragma once
#include "../core/types.h"
#include "../vk/vk_buffer.h"
#include "instance_ring.h"
#include "../vk/vk_pipeline.h"
#include "../vk/vk_shader.h"
#include "../vk/vk_context.h"
#include "../ecs/registry.h"
#include "mob_renderer.h"
#include "voxel_model_renderer.h"
#include "../combat/projectile.h"
#include "precip_instances.h"
#include "../world/particles.h"
#include "../platform/assets.h"
#include <glm/glm.hpp>
#include <vector>

namespace render {


/// Во сколько раз `shaders/projectile.frag` осветляет цвет инстанса.
///
/// Конвейер снарядов писался под светящееся: заклинание, искру. Капли
/// и снежинки освещает небо, осколки — свет мира (GlowPush,
/// projectile.frag), и осколок обязан быть цвета того блока, от
/// которого откололся. Поэтому цвет частицы делится здесь ровно на
/// то, на что шейдер потом умножит: тот же блок под тем же светом.
///
/// Число обязано совпадать с шейдером дословно, и за этим следит
/// проверка: она читает `projectile.frag` и ищет в нём этот
/// множитель.
constexpr f32 PROJECTILE_FRAG_GAIN = 1.4f;

/// Ближе этого расстояния от глаза осколок не рисуется вовсе.
///
/// Ближняя плоскость стоит на 0.1 блока, а ребро осколка — около
/// того же. Частица, прошедшая рядом с глазом, закрывает собой
/// пол-экрана цветным пятном — и это не редкость: пыль при
/// приземлении рождается у ступней, часть её летит вверх, а от
/// первого лица голова и есть камера.
constexpr f32 PARTICLE_NEAR_HIDE = 0.35f;

/// Дальше этого — рисуется в полную силу; между ними растворяется.
///
/// Через затухание, а не отсечением по порогу: осколок, пропадающий
/// разом, читается как мигание, и на границе он мигал бы каждый
/// кадр.
constexpr f32 PARTICLE_NEAR_FULL = 0.90f;

/// Превратить осколки в инстансы куба.
///
/// Отдельно от рендера по той же причине, что и капли: проверять
/// надо именно это — мёртвых в списке нет, размер и цвет взяты из
/// частицы, куб кувыркается, а не висит гранями по осям мира, и у
/// самого глаза его не видно.
///
/// `eye` — где стоит камера этого кадра.
void particleInstances(const world::Particles& p, const glm::vec3& eye,
                       std::vector<BoxInstance>& out,
                       const ParticleBudget& budget = ParticleBudget{});

/// Номера мешей летящего: стрела, болт, дальше — модели предметов по
/// номеру предмета.
constexpr u32 PROJ_MESH_ARROW = 0;
constexpr u32 PROJ_MESH_BOLT  = 1;
constexpr u32 PROJ_MESH_ITEMS = 2;
constexpr u32 PROJ_MESH_NONE  = 0xFFFFFFFFu;

/// Чем рисовать снаряд: моделью (стрела, болт, летящий предмет) или
/// свечением (PROJ_MESH_NONE — заклинание, игла).
///
/// Стрела летела светящейся коробкой — тем же конвейером, что огненный
/// шар, — и читалась заклинанием. Метательный нож и дротик в полёте
/// переставали быть ножом и дротиком. Теперь всё, что летит из
/// оружия и само есть вещь, — воксельная модель того же вокселя, что
/// лежит на земле; светятся только заклинания.
u32 projectileMesh(const combat::Projectile& p);

/// Как стоит модель летящего: вдоль скорости, предмет ещё и вертится.
/// `modelHeight` — высота модели (меш стоит на Y = 0): поворот идёт
/// вокруг её середины, а середина — в точке снаряда.
void projectilePose(const combat::Projectile& p, const glm::vec3& at, u32 mesh,
                    f32 modelHeight, glm::vec3& pos, glm::vec4& rot);

class ProjectileRenderer {
public:
    bool init(vk::Context& ctx, const platform::Assets* mgr, VkDescriptorSetLayout descLayout);
    void destroy();

    /// alpha — доля между тактами симуляции (ecs/interpolation.h).
    void rebuild(ecs::Registry& reg, f32 alpha = 1.f);

    /// Осадки: те же кубы, тот же формат инстанса, то же смешивание.
    ///
    /// Рисуются этим же конвейером намеренно. Свой конвейер ради них
    /// означал бы вторую копию того же куба, того же буфера вершин и
    /// тех же двух шейдеров — ради разницы в том, откуда берётся
    /// список инстансов.
    ///
    /// Зовётся ДО rebuild(): тот собирает кадр целиком.
    void setPrecip(const BoxInstance* data, u32 count);

    /// Осколки: тот же поток кубов, что и осадки.
    ///
    /// Второй поставщик, а не второй рендер. Ради этого направление
    /// и выбиралось: частицам не понадобилось ни конвейера, ни
    /// прохода, ни правки меширования.
    ///
    /// Первые `material` — вещество (осколки, пыль, брызги,
    /// particleInstances): их освещает мир. Остальное — искры над
    /// лежащим (pickupGlints): они светятся сами.
    ///
    /// Зовётся ДО rebuild().
    void setParticles(const BoxInstance* data, u32 count, u32 material);

    u32 precipCount() const { return precipCount_; }
    u32 particleCount() const { return particleCount_; }
    /// Из них — вещество, освещённое миром (setParticles).
    u32 materialCount() const { return materialCount_; }
    void upload(vk::Context& ctx);
    /// set передаётся явно и привязывается своим layout'ом. Раньше
    /// дескрипторы брались те, что оставил после себя рендер чанков:
    /// Vulkan гарантирует их сохранность только при совместимых
    /// layout'ах, а совместимость ломается от любого расхождения —
    /// например от push-константы, которой у чанков теперь есть.
    ///
    /// Кадр рисует рендер в ДВА приёма, и порядок между ними — не
    /// вкус. Модели (стрела, болт, брошенный предмет) непрозрачные и
    /// идут вместе с существами. Свечение — снаряды-заклинания,
    /// вспышки ударов, осколки и осадки — полупрозрачное и без записи
    /// глубины, и потому обязано идти ПОСЛЕ неба и воды: нарисованное
    /// раньше, оно закрашивалось небом, которое идёт с проверкой
    /// глубины, а свечения в глубине нет, — дождь и снег пропадали
    /// на фоне неба и оставались только на фоне земли. Под водной
    /// гладью капли тонули по той же причине.
    void renderOpaque(vk::Context& ctx, VkDescriptorSet set);
    void renderTransparent(vk::Context& ctx, VkDescriptorSet set);

    u32 instanceCount() const { return instanceCount_ + models_.instanceCount(); }
    u32 drawCount() const { return glowDrawCount() + modelDrawCount(); }
    u32 modelDrawCount() const { return models_.drawCount(); }
    /// Вызовов конвейера свечения: то, что светится само, вещество и
    /// осадки — порознь (GlowPush, renderTransparent).
    u32 glowDrawCount() const {
        const GlowRanges r = glowRanges();
        return (r.self > 0 ? 1u : 0u) + (r.material > 0 ? 1u : 0u) +
               (r.precip > 0 ? 1u : 0u);
    }
    /// Летящие модели этого кадра — до upload.
    const ModelInstances& modelFrame() const { return models_.pending(); }
    /// Инстансы свечения этого кадра — до upload, подряд: светящееся,
    /// вещество, осадки (rebuild).
    const std::vector<BoxInstance>& glowFrame() const { return cpu_; }

    /// Конвейеры — для пересборки под проход сцены (MSAA).
    vk::GraphicsPipeline& glowPipeline() { return pipeline_; }
    VoxelModelRenderer& modelRenderer() { return models_; }
private:
    /// Сколько инстансов кадра рисует каждый вид вызова: в буфере они
    /// лежат подряд — светящееся, вещество, осадки (rebuild).
    struct GlowRanges { u32 self = 0, material = 0, precip = 0; };
    GlowRanges glowRanges() const;

    /// Стрелы, болты и летящие предметы.
    VoxelModelRenderer   models_;
    std::vector<f32>     meshHeight_;

    VkDevice             dev_ = VK_NULL_HANDLE;
    vk::ShaderCache      shaders_;
    vk::GraphicsPipeline pipeline_;
    vk::Buffer           vbo_;
    vk::Buffer           ibo_;
    InstanceRing         instances_;

    std::vector<BoxInstance> cpu_;
    std::vector<BoxInstance> precip_;
    std::vector<BoxInstance> particles_;
    u32 instanceCount_ = 0;
    u32 precipCount_ = 0;
    u32 particleCount_ = 0;
    u32 materialCount_ = 0;
};

} // namespace render
