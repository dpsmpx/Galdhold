/**
 * @file projectile_renderer.cpp
 * @brief Рендер: меширование чанков, отсечение, инстансинг, камера.
 */
#include "projectile_renderer.h"
#include "../combat/projectile.h"
#include "../combat/weapon.h"
#include "../items/item_def.h"
#include "../items/item_models.h"
#include "../ecs/components.h"
#include "../ecs/interpolation.h"
#include "../core/orientation.h"
#include "../core/log.h"
#include <cstring>
#include <cmath>
#include <algorithm>
#include <vector>

namespace render {

// Осколки — в инстансы того же куба; формат — BOX_ATTRS в
// box_instance.h, геометрия — cube_mesh.cpp. Капли — precip_instances.cpp.

void particleInstances(const world::Particles& p, const glm::vec3& eye,
                       std::vector<BoxInstance>& out, const ParticleBudget& budget)
{
    out.clear();
    if (budget.debrisDensity <= 0.f) return;
    out.reserve(p.liveCount());

    const f32 hideSq = PARTICLE_NEAR_HIDE * PARTICLE_NEAR_HIDE;
    const f32 rangeSq = budget.debrisRange * budget.debrisRange;
    // Прореживание по номеру в пуле: осколок либо есть всю свою жизнь,
    // либо нет вовсе — горсть становится реже, а не мигает.
    const u32 keep = (u32)(std::min(budget.debrisDensity, 1.f) * 65536.f);

    const auto& items = p.items();
    for (usize i = 0; i < items.size(); ++i) {
        const world::Particle& q = items[i];
        if (!q.alive) continue;
        if (keep < 65536u) {
            u32 h = (u32)i * 2654435761u;
            h ^= h >> 16;
            if ((h & 0xFFFFu) >= keep) continue;
        }

        const glm::vec3 d = q.pos - eye;
        const f32 distSq = d.x * d.x + d.y * d.y + d.z * d.z;
        if (distSq <= hideSq) continue;
        if (rangeSq > 0.f && distSq > rangeSq) continue;

        // Гаснет ПОД КОНЕЦ, а не с первого кадра: осколок, тающий
        // всю свою жизнь, виден только как муть. Полную прозрачность
        // он набирает за последнюю треть срока.
        const f32 left = q.lifeTime > 0.f ? q.life / q.lifeTime : 0.f;
        f32 k = std::min(1.f, std::max(0.f, left * 3.f));

        // И отдельно — у самого глаза.
        const f32 dist = std::sqrt(distSq);
        if (dist < PARTICLE_NEAR_FULL) {
            k *= (dist - PARTICLE_NEAR_HIDE) /
                 (PARTICLE_NEAR_FULL - PARTICLE_NEAR_HIDE);
        }
        const u8 a = (u8)(255.f * k * (f32)(q.color & 0xFFu) / 255.f);

        // Гасим ровно на столько, на сколько шейдер осветлит: осколок
        // камня обязан быть цвета камня, а не цвета камня в полтора
        // раза ярче.
        auto dim = [](u32 c, u32 shift) {
            const f32 v = (f32)((c >> shift) & 0xFFu) / PROJECTILE_FRAG_GAIN;
            return (u32)std::min(255.f, std::max(0.f, v)) << shift;
        };
        const u32 rgba = dim(q.color, 24) | dim(q.color, 16) | dim(q.color, 8)
                       | (u32)a;

        BoxInstance inst{};
        inst.pos  = q.pos;
        inst.size = glm::vec3(q.size);
        inst.colorGpu = packInstanceColor(rgba);
        inst.sky  = q.sky;
        // Кувыркается: куб, стоящий гранями по осям мира, читается
        // как забытый в воздухе блок, а не как обломок.
        inst.rot = orient::dirQuat({ std::cos(q.spin),
                                     std::sin(q.spin * 1.7f),
                                     std::sin(q.spin) });
        out.push_back(inst);
    }
}

u32 projectileMesh(const combat::Projectile& p) {
    if (p.isSpell || p.needle) return PROJ_MESH_NONE;
    if (p.itemId) return PROJ_MESH_ITEMS + p.itemId;
    const combat::WeaponDef& w = combat::weapons().get(p.weaponId);
    if (w.thrown) {
        const u16 item = items::items().itemForWeapon(p.weaponId);
        if (item) return PROJ_MESH_ITEMS + item;
    }
    return p.weaponId == combat::WEAPON_HEAVY_CROSSBOW ? PROJ_MESH_BOLT : PROJ_MESH_ARROW;
}

void projectilePose(const combat::Projectile& p, const glm::vec3& at, u32 mesh,
                    f32 modelHeight, glm::vec3& pos, glm::vec4& rot)
{
    // Стрела и болт собраны вдоль +Z — туда и смотрит dirQuat.
    rot = orient::dirQuat(p.velocity);
    if (mesh >= PROJ_MESH_ITEMS) {
        // Предмет лежит клинком вдоль +X: четверть оборота к +Z, и он
        // вертится — нож через голову, дротик вокруг своей оси,
        // остриём вперёд.
        rot = orient::qmul(rot, orient::axisQuat(glm::vec3(0.f, 1.f, 0.f), -1.5707963f));
        const f32 spin = p.lifeRemaining * 18.f;
        const bool knife = combat::weapons().get(p.weaponId).thrown;
        rot = orient::qmul(rot, orient::axisQuat(knife ? glm::vec3(0.f, 0.f, 1.f)
                                                       : glm::vec3(1.f, 0.f, 0.f), spin));
    }
    pos = at - orient::qrot(rot, glm::vec3(0.f, modelHeight * 0.5f, 0.f));
}

bool ProjectileRenderer::init(vk::Context& ctx, const platform::Assets* mgr, VkDescriptorSetLayout descLayout) {
    dev_ = ctx.device();
    instances_.init(dev_, ctx.physicalDevice());
    shaders_.init(dev_, mgr);

    u64 vbBytes = sizeof(UNIT_CUBE_V);
    if (!vbo_.create(dev_, ctx.physicalDevice(), vbBytes, vk::BufferUsage::Vertex, false)) return false;
    {
        auto* s = new vk::Buffer();
        s->create(dev_, ctx.physicalDevice(), vbBytes, vk::BufferUsage::Staging, true);
        s->write(UNIT_CUBE_V, vbBytes);
        ctx.submitOneShot([&](VkCommandBuffer cmd){
            VkBufferCopy c{0,0,vbBytes};
            vkCmdCopyBuffer(cmd, s->handle(), vbo_.handle(), 1, &c);
        });
        s->destroy(); delete s;
    }

    u64 ibBytes = sizeof(UNIT_CUBE_I);
    if (!ibo_.create(dev_, ctx.physicalDevice(), ibBytes, vk::BufferUsage::Index, false)) return false;
    {
        auto* s = new vk::Buffer();
        s->create(dev_, ctx.physicalDevice(), ibBytes, vk::BufferUsage::Staging, true);
        s->write(UNIT_CUBE_I, ibBytes);
        ctx.submitOneShot([&](VkCommandBuffer cmd){
            VkBufferCopy c{0,0,ibBytes};
            vkCmdCopyBuffer(cmd, s->handle(), ibo_.handle(), 1, &c);
        });
        s->destroy(); delete s;
    }

    const vk::PipelineDesc d = glowPipelineDesc(ctx.renderPass(), descLayout,
                                                ctx.depthFormat());
    if (!pipeline_.create(dev_, shaders_, d)) return false;

    cpu_.reserve(256);

    // Стрела, болт и модели всех предметов — одним буфером.
    if (!models_.init(ctx, mgr, descLayout)) return false;
    std::vector<VoxelMesh> meshes(PROJ_MESH_ITEMS + items::ITEM_COUNT);
    meshes[PROJ_MESH_ARROW] = meshVoxelModel(items::arrowModel(false));
    meshes[PROJ_MESH_BOLT]  = meshVoxelModel(items::arrowModel(true));
    for (u16 id = 1; id < items::ITEM_COUNT; ++id)
        if (items::items().get(id).name)
            meshes[PROJ_MESH_ITEMS + id] = meshVoxelModel(items::itemModel(id));
    meshHeight_.assign(meshes.size(), 0.f);
    for (usize i = 0; i < meshes.size(); ++i)
        meshHeight_[i] = meshes[i].boundsMax.y - meshes[i].boundsMin.y;
    if (!models_.setModels(ctx, meshes)) return false;

    LOGI("ProjectileRenderer готов");
    return true;
}

void ProjectileRenderer::setPrecip(const BoxInstance* data, u32 count) {
    precip_.assign(data, data + count);
    precipCount_ = count;
}

void ProjectileRenderer::setParticles(const BoxInstance* data, u32 count, u32 material) {
    particles_.assign(data, data + count);
    particleCount_ = count;
    materialCount_ = std::min(material, count);
}

void ProjectileRenderer::rebuild(ecs::Registry& reg, f32 alpha) {
    cpu_.clear();
    models_.begin();

    // --- Снаряды ---
    {
        auto& pool = reg.pool<combat::Projectile>();
        for (usize i = 0; i < pool.size(); ++i) {
            ecs::Entity e = pool.entityAt((u32)i);
            auto* p  = pool.get(e);
            auto* tf = reg.get<ecs::Transform>(e);
            if (!p || !tf) continue;
            const glm::vec3 at = ecs::drawPosition(reg, e, *tf, alpha);

            // Стрела, болт, летящий предмет — моделью.
            const u32 mesh = projectileMesh(*p);
            if (mesh != PROJ_MESH_NONE) {
                const f32 h = mesh < meshHeight_.size() ? meshHeight_[mesh] : 0.f;
                glm::vec3 pos;
                glm::vec4 rot;
                projectilePose(*p, at, mesh, h, pos, rot);
                models_.add(mesh, pos, rot, 1.f, 0xFFFFFFFFu);
                continue;
            }

            BoxInstance inst{};
            inst.pos   = at;
            inst.colorGpu = packInstanceColor(p->colorRGBA);

            // Светится только заклинание. Сгусток направления не
            // знает; игла летит вдоль скорости — ледяной штрих.
            if (p->needle) {
                inst.size = glm::vec3(p->scale, p->scale, p->scale * 11.f);
                inst.rot  = orient::dirQuat(p->velocity);
            } else {
                inst.size = glm::vec3(p->scale * 2.f);
                inst.rot  = orient::yawQuat(0.f);
            }
            cpu_.push_back(inst);
        }
    }

    // --- HitFx ---
    {
        auto& pool = reg.pool<combat::HitFx>();
        for (usize i = 0; i < pool.size(); ++i) {
            ecs::Entity e = pool.entityAt((u32)i);
            auto* fx = pool.get(e);
            auto* tf = reg.get<ecs::Transform>(e);
            if (!fx || !tf) continue;

            f32 t = 1.f - fx->lifeRemaining / std::max(0.001f, fx->lifeTime);
            f32 s = fx->startScale + (fx->endScale - fx->startScale) * t;

            // Затухание альфы
            u8 a = (u8)(255.f * (1.f - t));

            u32 c = fx->colorRGBA;
            u8 r = (c >> 24) & 0xFF;
            u8 g = (c >> 16) & 0xFF;
            u8 b = (c >>  8) & 0xFF;
            u32 faded = ((u32)r << 24) | ((u32)g << 16) | ((u32)b << 8) | a;

            BoxInstance inst{};
            inst.pos   = tf->position;
            inst.size  = glm::vec3(s);
            inst.colorGpu = packInstanceColor(faded);
            inst.rot = orient::yawQuat(0.f);
            cpu_.push_back(inst);
        }
    }

    // --- Искры над лежащим ---
    //
    // Светятся сами — к снарядам и вспышкам, одним вызовом с ними.
    cpu_.insert(cpu_.end(), particles_.begin() + materialCount_, particles_.end());

    // --- Осколки ---
    //
    // После светящегося, но ДО осадков: щепка сквозь дождь — это то,
    // что нужно, дождь сквозь щепку — нет. Своим вызовом: их освещает
    // мир (GLOW_MATERIAL).
    cpu_.insert(cpu_.end(), particles_.begin(), particles_.begin() + materialCount_);

    // --- Осадки ---
    //
    // Последними: они полупрозрачные и без записи глубины, а значит
    // порядок между ними и снарядами виден. Снаряд сквозь дождь —
    // это то, что нужно; дождь сквозь снаряд — нет.
    if (!precip_.empty())
        cpu_.insert(cpu_.end(), precip_.begin(), precip_.end());

    instanceCount_ = (u32)cpu_.size();
}

void ProjectileRenderer::upload(vk::Context& ctx) {
    models_.upload(ctx);
    instanceCount_ = (u32)cpu_.size();
    if (instanceCount_ == 0) return;
    // Пишем прямо в память, видимую процессору: ни временного буфера,
    // ни отдельной отправки в очередь, ни ожидания GPU.
    if (!instances_.write(cpu_.data(),
                          (u64)instanceCount_ * sizeof(BoxInstance)))
        instanceCount_ = 0;
}

void ProjectileRenderer::renderOpaque(vk::Context& ctx, VkDescriptorSet set) {
    models_.render(ctx, set);
}

void ProjectileRenderer::renderTransparent(vk::Context& ctx, VkDescriptorSet set) {
    if (instanceCount_ == 0 || !instances_.handle() || !pipeline_.valid()) return;
    VkCommandBuffer cmd = ctx.currentCmd();

    ctx.setFullViewport(cmd);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.handle());
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            pipeline_.layout(), 0, 1, &set, 0, nullptr);
    VkBuffer vbs[2] = { vbo_.handle(), instances_.handle() };
    VkDeviceSize offs[2] = { 0, 0 };
    vkCmdBindVertexBuffers(cmd, 0, 2, vbs, offs);
    vkCmdBindIndexBuffer(cmd, ibo_.handle(), 0, VK_INDEX_TYPE_UINT32);
    // Буфер лежит тремя кусками (rebuild): то, что светится само,
    // вещество — светом мира, капли и снежинки — светом неба.
    const GlowRanges r = glowRanges();
    auto draw = [&](u32 first, u32 count, f32 kind) {
        if (count == 0) return;
        GlowPush pc;
        pc.kind = kind;
        vkCmdPushConstants(cmd, pipeline_.layout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(pc), &pc);
        vkCmdDrawIndexed(cmd, 36, count, 0, 0, first);
    };
    draw(0, r.self, GLOW_SELF);
    draw(r.self, r.material, GLOW_MATERIAL);
    draw(r.self + r.material, r.precip, GLOW_PRECIP);
}

ProjectileRenderer::GlowRanges ProjectileRenderer::glowRanges() const {
    GlowRanges r;
    r.precip   = std::min(precipCount_, instanceCount_);
    r.material = std::min(materialCount_, instanceCount_ - r.precip);
    r.self     = instanceCount_ - r.precip - r.material;
    return r;
}

void ProjectileRenderer::destroy() {
    models_.destroy();
    vbo_.destroy();
    ibo_.destroy();
    instances_.destroy();
    pipeline_.destroy();
    shaders_.destroyAll();
    dev_ = VK_NULL_HANDLE;
}

} // namespace render
