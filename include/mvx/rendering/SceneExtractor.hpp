// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <type_traits>
#include <vector>

#include <mvx/rendering/Export.hpp>
#include <mvx/rendering/SceneRenderData.hpp>
#include <mvx/scene/Scene.hpp>

namespace mvx {

/// Passed to custom extractors.
struct ExtractContext {
    const Scene& scene;
    Entity entity;
    Mat4 world;                       ///< double precision world transform
    [[nodiscard]] Mat4f worldFloat() const { return toFloat(world); }
};

/// Builds immutable SceneRenderData from a Scene. Runs on the thread that owns
/// the Scene (see docs/threading_model.md). Applications register extractors
/// for their own component types.
class MVX_RENDERING_EXPORT SceneExtractor {
public:
    /// fn(const ExtractContext&, const Component&) -> Item | std::optional<Item>.
    /// Only visible entities (hierarchically) are extracted.
    template<class Component, class Item, class Fn>
    void registerExtractor(Fn fn)
    {
        m_custom.push_back([fn = std::move(fn)](const Scene& scene, SceneRenderData& out) {
            scene.each<Component>([&](Entity e, const Component& c) {
                if (!scene.isEffectivelyVisible(e))
                    return;
                const ExtractContext ctx{scene, e, scene.getWorldTransform(e)};
                using R = std::invoke_result_t<const Fn&, const ExtractContext&, const Component&>;
                if constexpr (std::is_same_v<R, Item>) {
                    out.mutableItems<Item>().push_back(fn(ctx, c));
                } else {
                    static_assert(std::is_same_v<R, std::optional<Item>>,
                                  "extractor must return Item or std::optional<Item>");
                    if (auto item = fn(ctx, c))
                        out.mutableItems<Item>().push_back(std::move(*item));
                }
            });
        });
    }

    /// Whole-scene extractor for data that needs cross-entity resolution (ids, forward references, limits).
    /// fn(const Scene&, SceneRenderData&) runs once per extraction and may append to `diagnostics`.
    template<class Fn>
    void registerSceneExtractor(Fn fn)
    {
        m_custom.push_back([fn = std::move(fn)](const Scene& scene, SceneRenderData& out) { fn(scene, out); });
    }

    [[nodiscard]] std::size_t customExtractorCount() const noexcept { return m_custom.size(); }

    /// Extracts built-in and custom data. Does not modify the scene.
    [[nodiscard]] std::shared_ptr<const SceneRenderData> extract(const Scene& scene) const;

private:
    using CustomFn = std::function<void(const Scene&, SceneRenderData&)>;
    std::vector<CustomFn> m_custom;
};

} // namespace mvx
