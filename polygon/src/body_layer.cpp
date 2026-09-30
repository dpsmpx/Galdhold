/**
 * @file body_layer.cpp
 * @brief Полигон: тела участников в кадре движка — слой сцены.
 */
#include "body_layer.h"
#include "core/log.h"

namespace polygon {

bool BodyLayer::init(vk::Context& ctx, const platform::Assets* assets,
                     VkDescriptorSetLayout layout) {
    if (!renderer_.init(ctx, assets, layout)) {
        LOGE("полигон: конвейер моделей не встал");
        return false;
    }
    // Меши частей — один раз: скелет участника от мира не зависит.
    models_ = render::CreatureModels{};
    rigCount_ = 0;
    if (sim_)
        for (const Body& b : sim_->bodies()) {
            if (rigCount_ >= Sim::PARTICIPANTS) break;
            rigs_[rigCount_] = b.rig;
            models_.addRig(rigs_[rigCount_]);
            ++rigCount_;
        }
    if (!models_.meshes().empty() && !renderer_.setModels(ctx, models_.meshes())) {
        LOGE("полигон: меши тел не выгрузились");
        return false;
    }
    ready_ = true;
    return true;
}

void BodyLayer::destroy() {
    if (ready_) renderer_.destroy();
    ready_ = false;
}

void BodyLayer::prepare(vk::Context& ctx, const render::SceneLayerFrame& frame) {
    renderer_.begin();
    if (!sim_ || !ready_) { renderer_.upload(ctx); return; }
    const auto& bodies = sim_->bodies();
    for (usize i = 0; i < bodies.size() && i < rigCount_; ++i) {
        const Body& b = bodies[i];
        entity::Pose pose;
        anim::poseFor(b.rig, pose, b.anim);
        const glm::vec3 at = sim_->smoothed((u32)i, frame.alpha);
        if (frame.range.culls(at)) continue;
        render::placeCreature(models_, rigs_[i], pose, at, b.yaw, 0.f, renderer_.pending());
    }
    renderer_.upload(ctx);
}

u32 BodyLayer::renderOpaque(vk::Context& ctx, VkDescriptorSet ds, const math::Frustum&) {
    if (!ready_) return 0;
    renderer_.render(ctx, ds);
    return renderer_.drawCount();
}

u32 BodyLayer::renderShadow(VkCommandBuffer cmd, VkPipeline pipe, VkPipelineLayout layout,
                            VkDescriptorSet ds, u32 cascade) {
    if (!ready_) return 0;
    renderer_.renderShadow(cmd, pipe, layout, ds, cascade);
    return renderer_.instanceCount();
}

void BodyLayer::scenePipelines(std::vector<vk::GraphicsPipeline*>& out) {
    if (ready_) out.push_back(&renderer_.pipeline());
}

} // namespace polygon
