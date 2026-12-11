// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <mvx/core/Result.hpp>
#include <mvx/csg/CsgComponent.hpp>
#include <mvx/csg/Export.hpp>
#include <mvx/geometry/MeshProvider.hpp>
#include <mvx/rendering/SceneRenderData.hpp>
#include <mvx/scene/Scene.hpp>

namespace mvx {

/// One resolved operand (world transform already includes the parent chain).
struct CsgOperandItem {
    Entity entity;
    MeshHandle mesh;
    CsgRole role = CsgRole::Base;
    std::uint32_t instanceId = 0;
    Mat4 worldDouble;
    Mat4f world;
    Vec4f color{0.8f, 0.8f, 0.8f, 1.0f};  ///< diffuse colour (material base colour)
    bool colorCutFaces = false;
    bool paintInside = false;
};

/// A base with its active tools (<= csg::kMaxToolsPerBase).
struct CsgBaseItem {
    CsgOperandItem base;
    std::vector<CsgOperandItem> tools;
    CsgSurfaceMode mode = CsgSurfaceMode::Front;
    float opacity = 1.0f;  ///< material.opacity * renderProperties.opacity, > 0
    float ambient = 0.2f, diffuse = 0.8f, specular = 0.2f, shininess = 32.0f;
    int priority = 0;
    std::uint32_t layerMask = 1u;
};

/// Extracted CSG state: `SceneRenderData::items<CsgSnapshot>()` holds at most one.
struct CsgSnapshot {
    int maxLayers = csg::kDefaultLayers;
    int fragmentsPerPixel = csg::kDefaultFragmentsPerPixel;
    std::vector<CsgBaseItem> bases;
};

/// Checks that a mesh can be an operand: valid indices, vertices welded by position (collapsed triangles are ignored), every edge shared by exactly
/// two triangles with opposite directions (closed, manifold, consistently wound) and positive signed volume
/// (outward). Self-intersections are not detected.
[[nodiscard]] MVX_CSG_EXPORT Result<void> validateCsgMesh(const TriangleMesh& mesh);

/// Caches validateCsgMesh results by mesh handle and revision (validation is O(n log n); scenes re-extract often).
class MVX_CSG_EXPORT CsgMeshValidator {
public:
    CsgMeshValidator();
    ~CsgMeshValidator();
    /// Empty string when the mesh is a valid operand, otherwise the reason.
    [[nodiscard]] std::string check(const IMeshProvider& provider, MeshHandle handle);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

/// Resolves the scene's CsgComponents: transforms (forward-referenced parents included), target binding, limits.
/// Invalid or over-limit operands are dropped and described in `diagnostics`; resolution continues.
/// Hidden bases (invisible or zero opacity) and invisible tools are silently inactive.
[[nodiscard]] MVX_CSG_EXPORT CsgSnapshot resolveCsgScene(const Scene& scene, const IMeshProvider& meshes,
                                                         CsgMeshValidator& validator,
                                                         std::vector<std::string>& diagnostics,
                                                         std::vector<Entity>* operandEntities = nullptr);

/// For EngineBuilder::addSceneExtractor(): stores a CsgSnapshot, appends diagnostics and removes the operands'
/// meshes from the ordinary mesh list (the CSG renderer draws them).
[[nodiscard]] MVX_CSG_EXPORT std::function<void(const Scene&, SceneRenderData&)>
csgSceneExtractor(std::shared_ptr<IMeshProvider> meshes);

} // namespace mvx
