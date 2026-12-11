// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <string>
#include <type_traits>

#include <mvx/core/Handle.hpp>
#include <mvx/core/Ids.hpp>
#include <mvx/core/Math.hpp>
#include <mvx/scene/Entity.hpp>

// Built-in components. They are plain data. Applications add their own
// component types with Scene::addComponent<T>() without touching MVX.

namespace mvx {

struct NameComponent {
    std::string name;
};

/// Intrusive hierarchy links. Reserved: only Scene's hierarchy API writes it.
struct HierarchyComponent {
    Entity parent;
    Entity firstChild;
    Entity lastChild;
    Entity prevSibling;
    Entity nextSibling;
};

/// Local TRS plus cached world matrix. Reserved: use Scene::setLocalTransform.
struct TransformComponent {
    Transform local;
    Mat4 world;                  ///< valid only when !worldDirty
    std::uint64_t version = 0;   ///< incremented on every local change
    bool worldDirty = true;
};

struct VisibilityComponent {
    bool visible = true;
};

struct MeshComponent {
    MeshHandle mesh;
};

/// Simple Blinn-Phong style material data.
/// How a mesh is shaded.
enum class ShadingModel : std::uint8_t {
    Lit,      ///< Blinn-Phong with the view's directional light (default)
    Flat,     ///< one lit colour per triangle (face normal from screen-space derivatives)
    Unlit,    ///< base colour only, no lighting (labels, overlays, segmentation masks)
    Normals,  ///< world-space normal as colour (debugging)
};

struct MaterialComponent {
    ShadingModel shading = ShadingModel::Lit;
    Vec4f baseColor{0.8f, 0.8f, 0.8f, 1.0f};
    float opacity = 1.0f;
    float ambient = 0.2f;
    float diffuse = 0.8f;
    float specular = 0.2f;
    float shininess = 32.0f;
    bool doubleSided = false;
    bool depthTest = true;
    bool depthWrite = true;
};

/// Per-entity render controls. Effective opacity = material.opacity * opacity.
struct RenderPropertiesComponent {
    float opacity = 1.0f;
    bool wireframe = false;
    int renderPriority = 0;
};

/// Bit mask of render layers the entity belongs to (default: layer 0).
struct RenderLayerComponent {
    std::uint32_t mask = 1u;
};

/// Redirects the entity's mesh to a specific renderer instead of the default.
struct RendererOverrideComponent {
    RendererId renderer;
};

struct CameraComponent {
    enum class Projection { Perspective, Orthographic };
    Projection projection = Projection::Perspective;
    double fovY = radians(45.0);      ///< radians, vertical
    double orthoHeight = 100.0;       ///< world units covered vertically (orthographic)
    double nearPlane = 1.0;
    double farPlane = 5000.0;
};

struct LightComponent {
    enum class Type { Directional, Point };
    Type type = Type::Directional;
    Vec3f color{1, 1, 1};
    float intensity = 1.0f;
};

namespace detail {
/// Components only the Scene itself may add, remove or patch.
template<class T>
inline constexpr bool isReservedComponent = std::is_same_v<T, HierarchyComponent> ||
                                            std::is_same_v<T, TransformComponent>;
} // namespace detail

} // namespace mvx
