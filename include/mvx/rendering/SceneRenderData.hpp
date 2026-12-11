// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <typeindex>
#include <unordered_map>
#include <vector>

#include <mvx/core/Ids.hpp>
#include <mvx/core/Math.hpp>
#include <mvx/scene/Components.hpp>
#include <mvx/scene/Entity.hpp>

namespace mvx {

/// Render-side description of one mesh instance (all GPU-friendly floats).
struct MeshItem {
    Entity entity;                 ///< stable identity shared with the application scene (picking, updates)
    MeshHandle mesh;
    Mat4 worldDouble;              ///< kept in double for camera-relative work
    Mat4f world;
    Vec4f baseColor{0.8f, 0.8f, 0.8f, 1.0f};
    float opacity = 1.0f;          ///< material.opacity * renderProperties.opacity
    float ambient = 0.2f, diffuse = 0.8f, specular = 0.2f, shininess = 32.0f;
    ShadingModel shading = ShadingModel::Lit;
    bool wireframe = false;
    bool doubleSided = false;
    bool depthTest = true;
    bool depthWrite = true;
    int priority = 0;
    std::uint32_t layerMask = 1u;
    RendererId renderer;           ///< invalid = default renderer
};

struct CameraItem {
    Entity entity;
    Mat4 world;
    CameraComponent camera;
};

struct LightItem {
    Entity entity;
    LightComponent::Type type = LightComponent::Type::Directional;
    Vec3f directionToLight{0, 0, 1};  ///< world space, normalized (directional lights)
    Vec3f position;                   ///< world space (point lights)
    Vec3f color{1, 1, 1};             ///< already multiplied by intensity
};

/// Immutable (after extraction) copy of everything the renderers need.
/// Shared between threads as std::shared_ptr<const SceneRenderData>.
class SceneRenderData {
public:
    std::uint32_t sceneId = 0;
    std::uint64_t sceneVersion = 0;

    std::vector<MeshItem> meshes;
    std::vector<CameraItem> cameras;
    std::vector<LightItem> lights;

    /// Problems found while extracting (invalid CSG operands, ...). Extraction continues past them: the
    /// offending data is dropped and a message is recorded here. Hosts report them (Qt Quick: sceneError).
    std::vector<std::string> diagnostics;

    /// Application-defined extracted data of type Item (empty if none).
    template<class Item>
    [[nodiscard]] const std::vector<Item>& items() const
    {
        static const std::vector<Item> kEmpty;
        const auto it = m_custom.find(std::type_index(typeid(Item)));
        return it == m_custom.end() ? kEmpty : static_cast<const Storage<Item>&>(*it->second).items;
    }

    /// For extractors, while the snapshot is still being built.
    template<class Item>
    [[nodiscard]] std::vector<Item>& mutableItems()
    {
        auto& slot = m_custom[std::type_index(typeid(Item))];
        if (!slot)
            slot = std::make_unique<Storage<Item>>();
        return static_cast<Storage<Item>&>(*slot).items;
    }

    [[nodiscard]] const CameraItem* findCamera(Entity e) const noexcept
    {
        for (const auto& c : cameras)
            if (c.entity == e)
                return &c;
        return nullptr;
    }

private:
    struct StorageBase {
        virtual ~StorageBase() = default;
    };
    template<class Item>
    struct Storage final : StorageBase {
        std::vector<Item> items;
    };
    std::unordered_map<std::type_index, std::unique_ptr<StorageBase>> m_custom;
};

} // namespace mvx
