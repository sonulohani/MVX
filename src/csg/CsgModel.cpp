// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/csg/CsgModel.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace mvx {

namespace {

struct PosKey {
    std::uint32_t x, y, z;
    friend bool operator==(const PosKey&, const PosKey&) = default;
};
struct PosKeyHash {
    std::size_t operator()(const PosKey& k) const noexcept
    {
        std::size_t h = k.x;
        h = h * 0x9E3779B97F4A7C15ull ^ k.y;
        h = h * 0x9E3779B97F4A7C15ull ^ k.z;
        return h;
    }
};
std::uint32_t bitsOf(float f)
{
    if (f == 0.0f)
        f = 0.0f; // -0 -> +0
    std::uint32_t u;
    std::memcpy(&u, &f, sizeof u);
    return u;
}

} // namespace

Result<void> validateCsgMesh(const TriangleMesh& mesh)
{
    if (auto r = mesh.validate(); !r)
        return r;
    if (mesh.indices.size() < 12)
        return makeError(ErrorCode::InvalidArgument, "CSG operand has fewer than 4 triangles");

    std::unordered_map<PosKey, std::uint32_t, PosKeyHash> weld;
    std::vector<std::uint32_t> remap(mesh.positions.size());
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        const Vec3f& p = mesh.positions[i];
        remap[i] = weld.try_emplace(PosKey{bitsOf(p.x), bitsOf(p.y), bitsOf(p.z)}, static_cast<std::uint32_t>(weld.size()))
                       .first->second;
    }

    std::vector<std::uint64_t> edges;
    edges.reserve(mesh.indices.size());
    double volume6 = 0;
    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        const std::uint32_t a = remap[mesh.indices[t]], b = remap[mesh.indices[t + 1]], c = remap[mesh.indices[t + 2]];
        if (a == b || b == c || a == c)
            continue; // collapsed triangle (UV-sphere poles, welded duplicates): contributes no surface
        for (auto [u, v] : {std::pair{a, b}, std::pair{b, c}, std::pair{c, a}})
            edges.push_back((static_cast<std::uint64_t>(u) << 32) | v);
        const Vec3f& p0 = mesh.positions[mesh.indices[t]];
        const Vec3f& p1 = mesh.positions[mesh.indices[t + 1]];
        const Vec3f& p2 = mesh.positions[mesh.indices[t + 2]];
        volume6 += static_cast<double>(p0.x) * (static_cast<double>(p1.y) * p2.z - static_cast<double>(p1.z) * p2.y) -
                   static_cast<double>(p0.y) * (static_cast<double>(p1.x) * p2.z - static_cast<double>(p1.z) * p2.x) +
                   static_cast<double>(p0.z) * (static_cast<double>(p1.x) * p2.y - static_cast<double>(p1.y) * p2.x);
    }
    std::sort(edges.begin(), edges.end());
    for (std::size_t i = 1; i < edges.size(); ++i)
        if (edges[i] == edges[i - 1])
            return makeError(ErrorCode::InvalidArgument,
                             "CSG operand is not manifold or has inconsistent winding (an edge is used twice in the same direction)");
    for (std::uint64_t e : edges) {
        const std::uint64_t reverse = (e << 32) | (e >> 32);
        if (!std::binary_search(edges.begin(), edges.end(), reverse))
            return makeError(ErrorCode::InvalidArgument, "CSG operand is not closed (an edge has no opposite edge)");
    }
    if (!(volume6 > 0))
        return makeError(ErrorCode::InvalidArgument, "CSG operand normals point inward (negative or zero volume)");
    return {};
}

struct CsgMeshValidator::Impl {
    std::mutex mutex;
    struct Entry {
        std::uint64_t revision = 0;
        std::string error;
    };
    std::unordered_map<MeshHandle, Entry> cache;
};

CsgMeshValidator::CsgMeshValidator() : d(std::make_unique<Impl>()) {}
CsgMeshValidator::~CsgMeshValidator() = default;

std::string CsgMeshValidator::check(const IMeshProvider& provider, MeshHandle handle)
{
    if (!handle.isValid())
        return "operand has no mesh";
    const std::uint64_t revision = provider.revision(handle);
    if (revision == 0)
        return "operand mesh is unknown to the mesh provider";
    {
        std::scoped_lock lock(d->mutex);
        if (auto it = d->cache.find(handle); it != d->cache.end() && it->second.revision == revision)
            return it->second.error;
    }
    const auto mesh = provider.mesh(handle);
    std::string error;
    if (!mesh)
        error = "operand mesh is unknown to the mesh provider";
    else if (auto r = validateCsgMesh(*mesh); !r)
        error = r.error().message;
    std::scoped_lock lock(d->mutex);
    d->cache[handle] = {revision, error};
    return error;
}

namespace {

struct Candidate {
    Entity entity;
    CsgComponent csg;
    bool dropped = false;
};

std::string label(const Scene& scene, const Candidate& c)
{
    std::string n(scene.name(c.entity));
    if (n.empty())
        n = "entity " + std::to_string(c.entity.id);
    const char* role = c.csg.role == CsgRole::Base ? "base" : c.csg.role == CsgRole::Subtract ? "subtract tool" : "paint tool";
    return std::string(role) + " '" + n + "'";
}

} // namespace

CsgSnapshot resolveCsgScene(const Scene& scene, const IMeshProvider& meshes, CsgMeshValidator& validator,
                            std::vector<std::string>& diagnostics, std::vector<Entity>* operandEntities)
{
    CsgSnapshot out;
    std::vector<Candidate> all;
    scene.each<CsgComponent>([&](Entity e, const CsgComponent& c) { all.push_back({e, c, false}); });
    std::sort(all.begin(), all.end(), [](const Candidate& a, const Candidate& b) { return a.entity.id < b.entity.id; });
    if (operandEntities)
        for (const Candidate& c : all)
            operandEntities->push_back(c.entity);

    scene.each<CsgSettingsComponent>([&](Entity, const CsgSettingsComponent& s) {
        out.maxLayers = std::clamp(s.maxLayers, csg::kMinLayers, csg::kMaxLayers);
        out.fragmentsPerPixel = std::clamp(s.fragmentsPerPixel, csg::kMinFragmentsPerPixel, csg::kMaxFragmentsPerPixel);
    });

    auto drop = [&](Candidate& c, const std::string& why) {
        c.dropped = true;
        diagnostics.push_back("CSG: " + label(scene, c) + " dropped: " + why);
    };

    // Unique instance ids (first by entity order wins).
    std::unordered_map<std::uint32_t, Candidate*> byId;
    for (Candidate& c : all) {
        if (c.csg.role == CsgRole::Base && c.csg.instanceId == 0) {
            drop(c, "a base needs a non-zero instance id");
            continue;
        }
        if (c.csg.instanceId == 0)
            continue;
        if (!byId.try_emplace(c.csg.instanceId, &c).second)
            drop(c, "instance id " + std::to_string(c.csg.instanceId) + " is already used");
    }

    // Parent chains resolve to world transforms (forward references allowed, cycles rejected).
    enum class State : std::uint8_t { Unvisited, Visiting, Done, Failed };
    std::unordered_map<const Candidate*, State> state;
    std::unordered_map<const Candidate*, Mat4> worlds;
    std::unordered_map<const Candidate*, std::string> failure;
    auto resolveWorld = [&](auto&& self, const Candidate& c) -> bool {
        State& s = state[&c];
        if (s == State::Done)
            return true;
        if (s == State::Failed)
            return false;
        if (s == State::Visiting) {
            failure[&c] = "parent chain forms a cycle";
            s = State::Failed;
            return false;
        }
        s = State::Visiting;
        Mat4 world = scene.getWorldTransform(c.entity);
        if (c.csg.parentId != 0) {
            const auto it = byId.find(c.csg.parentId);
            if (it == byId.end() || it->second->dropped) {
                failure[&c] = "parent id " + std::to_string(c.csg.parentId) + " does not name an operand";
                state[&c] = State::Failed;
                return false;
            }
            if (it->second == &c) {
                failure[&c] = "operand is its own parent";
                state[&c] = State::Failed;
                return false;
            }
            if (!self(self, *it->second)) {
                if (!failure.count(&c))
                    failure[&c] = failure[it->second];
                state[&c] = State::Failed;
                return false;
            }
            world = worlds[it->second] * world;
        }
        worlds[&c] = world;
        state[&c] = State::Done;
        return true;
    };

    auto makeOperand = [&](const Candidate& c) {
        CsgOperandItem item;
        item.entity = c.entity;
        item.role = c.csg.role;
        item.instanceId = c.csg.instanceId;
        item.mesh = scene.tryGetComponent<MeshComponent>(c.entity)->mesh;
        item.worldDouble = worlds[&c];
        item.world = toFloat(item.worldDouble);
        item.colorCutFaces = c.csg.colorCutFaces;
        item.paintInside = c.csg.paintInside;
        if (const auto* m = scene.tryGetComponent<MaterialComponent>(c.entity))
            item.color = {m->baseColor.x, m->baseColor.y, m->baseColor.z, 1.0f};
        return item;
    };
    auto opacityOf = [&](const Candidate& c) {
        float o = 1.0f;
        if (const auto* m = scene.tryGetComponent<MaterialComponent>(c.entity))
            o = m->opacity;
        if (const auto* p = scene.tryGetComponent<RenderPropertiesComponent>(c.entity))
            o *= p->opacity;
        return o;
    };

    // Common checks for every operand that is still alive.
    for (Candidate& c : all) {
        if (c.dropped || !scene.isEffectivelyVisible(c.entity))
            continue; // invisible operands are inactive: neither validated nor reported
        if (!scene.hasComponent<MeshComponent>(c.entity)) {
            drop(c, "entity has no MeshComponent");
            continue;
        }
        if (!resolveWorld(resolveWorld, c)) {
            drop(c, failure[&c]);
            continue;
        }
        if (const std::string why = validator.check(meshes, scene.tryGetComponent<MeshComponent>(c.entity)->mesh); !why.empty())
            drop(c, why);
    }

    // Bases (limits), then their tools.
    std::unordered_map<std::uint32_t, std::size_t> baseIndex;
    int operands = 0;
    for (Candidate& c : all) {
        if (c.dropped || c.csg.role != CsgRole::Base || !scene.isEffectivelyVisible(c.entity))
            continue;
        const float opacity = opacityOf(c);
        if (!(opacity > 0.0f))
            continue; // hidden
        if (static_cast<int>(out.bases.size()) >= csg::kMaxBasesPerView) {
            drop(c, "more than " + std::to_string(csg::kMaxBasesPerView) + " bases");
            continue;
        }
        if (operands + 1 > csg::kMaxOperandsPerView) {
            drop(c, "more than " + std::to_string(csg::kMaxOperandsPerView) + " operands");
            continue;
        }
        ++operands;
        CsgBaseItem base;
        base.base = makeOperand(c);
        base.mode = c.csg.surfaceMode;
        base.opacity = std::min(opacity, 1.0f);
        if (const auto* m = scene.tryGetComponent<MaterialComponent>(c.entity)) {
            base.ambient = m->ambient;
            base.diffuse = m->diffuse;
            base.specular = m->specular;
            base.shininess = m->shininess;
        }
        if (const auto* p = scene.tryGetComponent<RenderPropertiesComponent>(c.entity))
            base.priority = p->renderPriority;
        if (const auto* l = scene.tryGetComponent<RenderLayerComponent>(c.entity))
            base.layerMask = l->mask;
        baseIndex[c.csg.instanceId] = out.bases.size();
        out.bases.push_back(std::move(base));
    }

    for (Candidate& c : all) {
        if (c.dropped || c.csg.role == CsgRole::Base || !scene.isEffectivelyVisible(c.entity))
            continue;
        if (c.csg.targetId == 0) {
            drop(c, "no target base id");
            continue;
        }
        const auto target = byId.find(c.csg.targetId);
        if (target == byId.end() || target->second->dropped || target->second->csg.role != CsgRole::Base) {
            drop(c, "target id " + std::to_string(c.csg.targetId) + " is not a valid base");
            continue;
        }
        const auto bi = baseIndex.find(c.csg.targetId);
        if (bi == baseIndex.end())
            continue; // base hidden or over a limit (already reported)
        CsgBaseItem& base = out.bases[bi->second];
        if (static_cast<int>(base.tools.size()) >= csg::kMaxToolsPerBase) {
            drop(c, "more than " + std::to_string(csg::kMaxToolsPerBase) + " tools for base " + std::to_string(c.csg.targetId));
            continue;
        }
        if (operands + 1 > csg::kMaxOperandsPerView) {
            drop(c, "more than " + std::to_string(csg::kMaxOperandsPerView) + " operands");
            continue;
        }
        ++operands;
        base.tools.push_back(makeOperand(c));
    }
    return out;
}

std::function<void(const Scene&, SceneRenderData&)> csgSceneExtractor(std::shared_ptr<IMeshProvider> meshes)
{
    auto validator = std::make_shared<CsgMeshValidator>();
    return [meshes = std::move(meshes), validator](const Scene& scene, SceneRenderData& out) {
        std::vector<Entity> operands;
        CsgSnapshot snap = resolveCsgScene(scene, *meshes, *validator, out.diagnostics, &operands);
        if (operands.empty() && snap.bases.empty() && out.items<CsgSnapshot>().empty()) {
            bool hasSettings = false;
            scene.each<CsgSettingsComponent>([&](Entity, const CsgSettingsComponent&) { hasSettings = true; });
            if (!hasSettings)
                return;
        }
        if (!operands.empty()) {
            const std::unordered_set<Entity> set(operands.begin(), operands.end());
            std::erase_if(out.meshes, [&](const MeshItem& m) { return set.count(m.entity) != 0; });
        }
        out.mutableItems<CsgSnapshot>().push_back(std::move(snap));
    };
}

} // namespace mvx
