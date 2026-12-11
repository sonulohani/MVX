// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/rendering/SceneExtractor.hpp>

namespace mvx {

std::shared_ptr<const SceneRenderData> SceneExtractor::extract(const Scene& scene) const
{
    auto snap = std::make_shared<SceneRenderData>();
    snap->sceneId = scene.id();
    snap->sceneVersion = scene.version();

    scene.each<MeshComponent>([&](Entity e, const MeshComponent& mc) {
        if (!mc.mesh.isValid() || !scene.isEffectivelyVisible(e))
            return;
        MeshItem item;
        item.entity = e;
        item.mesh = mc.mesh;
        item.worldDouble = scene.getWorldTransform(e);
        item.world = toFloat(item.worldDouble);

        float matOpacity = 1.0f;
        if (const auto* m = scene.tryGetComponent<MaterialComponent>(e)) {
            item.baseColor = m->baseColor;
            matOpacity = m->opacity;
            item.ambient = m->ambient;
            item.diffuse = m->diffuse;
            item.specular = m->specular;
            item.shininess = m->shininess;
            item.shading = m->shading;
            item.doubleSided = m->doubleSided;
            item.depthTest = m->depthTest;
            item.depthWrite = m->depthWrite;
        }
        float propOpacity = 1.0f;
        if (const auto* p = scene.tryGetComponent<RenderPropertiesComponent>(e)) {
            propOpacity = p->opacity;
            item.wireframe = p->wireframe;
            item.priority = p->renderPriority;
        }
        item.opacity = matOpacity * propOpacity; // precedence: see docs/entity_component_model.md
        if (const auto* l = scene.tryGetComponent<RenderLayerComponent>(e))
            item.layerMask = l->mask;
        if (const auto* o = scene.tryGetComponent<RendererOverrideComponent>(e))
            item.renderer = o->renderer;
        snap->meshes.push_back(std::move(item));
    });

    scene.each<CameraComponent>([&](Entity e, const CameraComponent& c) {
        snap->cameras.push_back({e, scene.getWorldTransform(e), c});
    });

    scene.each<LightComponent>([&](Entity e, const LightComponent& l) {
        if (!scene.isEffectivelyVisible(e))
            return;
        const Mat4 w = scene.getWorldTransform(e);
        LightItem item;
        item.entity = e;
        item.type = l.type;
        // A light shines along its local -Z; the direction *to* the light is +Z.
        item.directionToLight = toFloat(normalized(transformVector(w, {0, 0, 1})));
        item.position = toFloat(transformPoint(w, {0, 0, 0}));
        item.color = {l.color.x * l.intensity, l.color.y * l.intensity, l.color.z * l.intensity};
        snap->lights.push_back(item);
    });

    for (const auto& fn : m_custom)
        fn(scene, *snap);
    return snap;
}

} // namespace mvx
