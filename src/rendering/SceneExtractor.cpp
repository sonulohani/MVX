// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/rendering/SceneExtractor.hpp>

namespace mvx {

struct ExtractionState::Impl {
    bool valid = false;
    std::uint32_t sceneId = 0;
    std::uint64_t lastVersion = 0;   ///< toVersion of the change set the previous snapshot reflects
    /// Built-in items exactly as the built-in pass produced them: whole-scene extractors may edit the snapshot
    /// afterwards (CSG removes its operands), so the published snapshot cannot serve as the reuse source.
    std::vector<MeshItem> builtMeshes;
    std::vector<CameraItem> builtCameras;
    std::vector<LightItem> builtLights;
    std::unordered_map<std::uint32_t, std::uint32_t> meshIndex, lightIndex, cameraIndex;   ///< entity id -> index in `previous`
    std::vector<std::shared_ptr<void>> customCaches;
    ExtractionStats stats;
};

ExtractionState::ExtractionState() : d(std::make_unique<Impl>()) {}
ExtractionState::~ExtractionState() = default;
ExtractionState::ExtractionState(ExtractionState&&) noexcept = default;
ExtractionState& ExtractionState::operator=(ExtractionState&&) noexcept = default;
void ExtractionState::reset() { d = std::make_unique<Impl>(); }
const ExtractionStats& ExtractionState::lastStats() const noexcept { return d->stats; }

namespace {

MeshItem makeMeshItem(const Scene& scene, Entity e, const MeshComponent& mc)
{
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
    return item;
}

LightItem makeLightItem(const Scene& scene, Entity e, const LightComponent& l)
{
    const Mat4 w = scene.getWorldTransform(e);
    LightItem item;
    item.entity = e;
    item.type = l.type;
    // A light shines along its local -Z; the direction *to* the light is +Z.
    item.directionToLight = toFloat(normalized(transformVector(w, {0, 0, 1})));
    item.position = toFloat(transformPoint(w, {0, 0, 0}));
    item.color = {l.color.x * l.intensity, l.color.y * l.intensity, l.color.z * l.intensity};
    return item;
}

/// Entities whose extracted data may differ from the previous snapshot: the ones in the change set plus the
/// subtrees below created/changed entities (their world transform and effective visibility depend on ancestors).
/// Returns false when everything must be treated as dirty (the root changed).
bool buildDirtySet(const Scene& scene, const SceneChangeSet& cs, std::unordered_set<std::uint32_t>& dirty)
{
    const auto mark = [&](Entity e, bool withSubtree) {
        dirty.insert(e.id);
        if (withSubtree && scene.isValid(e))
            scene.forEachDescendant(e, [&](Entity c) { dirty.insert(c.id); });
    };
    for (const Entity e : cs.created)
        mark(e, true);
    for (const Entity e : cs.changed)
        mark(e, true);
    for (const Entity e : cs.destroyed)
        mark(e, false);
    return !dirty.contains(scene.root().id);
}

} // namespace

std::shared_ptr<const SceneRenderData> SceneExtractor::extract(const Scene& scene) const
{
    return extractImpl(scene, nullptr, nullptr);
}

std::shared_ptr<const SceneRenderData> SceneExtractor::extract(const Scene& scene, ExtractionState& state,
                                                               const SceneChangeSet& changes) const
{
    return extractImpl(scene, &state, &changes);
}

std::shared_ptr<const SceneRenderData> SceneExtractor::extractImpl(const Scene& scene, ExtractionState* state,
                                                                   const SceneChangeSet* changes) const
{
    auto snap = std::make_shared<SceneRenderData>();
    snap->sceneId = scene.id();
    snap->sceneVersion = scene.version();

    ExtractionStats stats;
    std::unordered_set<std::uint32_t> dirty;
    bool reuse = false;   // true: clean entities may be copied from the previous built-in items
    ExtractionState::Impl* st = state ? state->d.get() : nullptr;
    if (st) {
        const bool chained = st->valid && st->sceneId == scene.id() &&
                             changes->fromVersion == st->lastVersion;
        if (chained && buildDirtySet(scene, *changes, dirty)) {
            reuse = true;
            stats.incremental = true;
            stats.dirtyEntities = dirty.size();
        } else {
            dirty.clear();
        }
        st->customCaches.resize(m_custom.size());
    }

    // ---- meshes
    std::unordered_map<std::uint32_t, std::uint32_t> meshIndex, lightIndex, cameraIndex;
    scene.each<MeshComponent>([&](Entity e, const MeshComponent& mc) {
        if (reuse && !dirty.contains(e.id)) {
            // Clean: it is in the previous snapshot iff it was extractable then, and nothing changed since.
            if (const auto it = st->meshIndex.find(e.id); it != st->meshIndex.end()) {
                meshIndex[e.id] = static_cast<std::uint32_t>(snap->meshes.size());
                snap->meshes.push_back(st->builtMeshes[it->second]);
                ++stats.reusedItems;
            }
            return;
        }
        if (!mc.mesh.isValid() || !scene.isEffectivelyVisible(e))
            return;
        meshIndex[e.id] = static_cast<std::uint32_t>(snap->meshes.size());
        snap->meshes.push_back(makeMeshItem(scene, e, mc));
        ++stats.extractedItems;
    });

    // ---- cameras (not filtered by visibility)
    scene.each<CameraComponent>([&](Entity e, const CameraComponent& c) {
        if (reuse && !dirty.contains(e.id)) {
            if (const auto it = st->cameraIndex.find(e.id); it != st->cameraIndex.end()) {
                cameraIndex[e.id] = static_cast<std::uint32_t>(snap->cameras.size());
                snap->cameras.push_back(st->builtCameras[it->second]);
                ++stats.reusedItems;
            }
            return;
        }
        cameraIndex[e.id] = static_cast<std::uint32_t>(snap->cameras.size());
        snap->cameras.push_back({e, scene.getWorldTransform(e), c});
        ++stats.extractedItems;
    });

    // ---- lights
    scene.each<LightComponent>([&](Entity e, const LightComponent& l) {
        if (reuse && !dirty.contains(e.id)) {
            if (const auto it = st->lightIndex.find(e.id); it != st->lightIndex.end()) {
                lightIndex[e.id] = static_cast<std::uint32_t>(snap->lights.size());
                snap->lights.push_back(st->builtLights[it->second]);
                ++stats.reusedItems;
            }
            return;
        }
        if (!scene.isEffectivelyVisible(e))
            return;
        lightIndex[e.id] = static_cast<std::uint32_t>(snap->lights.size());
        snap->lights.push_back(makeLightItem(scene, e, l));
        ++stats.extractedItems;
    });

    if (st) {   // remember the pristine built-in items (indices above refer to them)
        st->builtMeshes = snap->meshes;
        st->builtCameras = snap->cameras;
        st->builtLights = snap->lights;
    }

    // ---- application extractors
    for (std::size_t i = 0; i < m_custom.size(); ++i) {
        detail::IncrementalContext inc;
        if (st) {
            inc.dirty = reuse ? &dirty : nullptr;
            inc.cache = &st->customCaches[i];
            inc.reused = &stats.reusedItems;
            inc.extracted = &stats.extractedItems;
        }
        m_custom[i](scene, *snap, inc);
    }

    if (st) {
        st->valid = true;
        st->sceneId = scene.id();
        st->lastVersion = changes->toVersion;
        st->meshIndex = std::move(meshIndex);
        st->lightIndex = std::move(lightIndex);
        st->cameraIndex = std::move(cameraIndex);
        st->stats = stats;
    }
    return snap;
}

} // namespace mvx
