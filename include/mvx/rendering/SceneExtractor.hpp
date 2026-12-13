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
#include <unordered_map>
#include <unordered_set>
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
/// Whether a per-component extractor may reuse the item it produced earlier for an entity that did not change.
enum class ExtractMode {
    /// Default. The extractor's result must depend only on the entity itself: its own components, its world
    /// transform and its effective visibility (ancestor changes dirty the whole subtree). Items are reused
    /// for entities the scene's change set does not mention.
    Incremental,
    /// The extractor reads other state (other entities, external libraries, time): run it for every entity on
    /// every extraction.
    EveryExtraction,
};

/// Statistics of the last extraction.
struct ExtractionStats {
    bool incremental = false;          ///< false: everything was extracted from scratch
    std::size_t reusedItems = 0;       ///< mesh, light, camera and custom items copied from the previous snapshot
    std::size_t extractedItems = 0;    ///< items (re)computed this time
    std::size_t dirtyEntities = 0;     ///< size of the dirty set (0 for a full extraction)
};

/// What a SceneExtractor remembers between extractions to avoid redoing clean entities. One state per
/// consumer (an Engine owns one); it must only be used with one scene and one extractor.
class MVX_RENDERING_EXPORT ExtractionState {
public:
    ExtractionState();
    ~ExtractionState();
    ExtractionState(ExtractionState&&) noexcept;
    ExtractionState& operator=(ExtractionState&&) noexcept;
    /// Forgets everything: the next extraction is a full one.
    void reset();
    [[nodiscard]] const ExtractionStats& lastStats() const noexcept;

private:
    friend class SceneExtractor;
    struct Impl;
    std::unique_ptr<Impl> d;
};

namespace detail {
/// Passed to custom extractors during an incremental extraction.
struct IncrementalContext {
    const std::unordered_set<std::uint32_t>* dirty = nullptr;   ///< null: nothing may be reused
    std::shared_ptr<void>* cache = nullptr;                      ///< the extractor's private cache slot
    std::size_t* reused = nullptr;
    std::size_t* extracted = nullptr;
};
} // namespace detail

class MVX_RENDERING_EXPORT SceneExtractor {
public:
    /// fn(const ExtractContext&, const Component&) -> Item | std::optional<Item>.
    /// Only visible entities (hierarchically) are extracted. With ExtractMode::Incremental (the default) and a
    /// copyable Item, the item of an entity the scene did not change is reused instead of calling fn again;
    /// see ExtractMode for what fn may depend on.
    template<class Component, class Item, class Fn>
    void registerExtractor(Fn fn, ExtractMode mode = ExtractMode::Incremental)
    {
        m_custom.push_back([fn = std::move(fn), mode](const Scene& scene, SceneRenderData& out,
                                                      const detail::IncrementalContext& inc) {
            using R = std::invoke_result_t<const Fn&, const ExtractContext&, const Component&>;
            static_assert(std::is_same_v<R, Item> || std::is_same_v<R, std::optional<Item>>,
                          "extractor must return Item or std::optional<Item>");
            auto compute = [&](Entity e, const Component& c) -> std::optional<Item> {
                if (!scene.isEffectivelyVisible(e))
                    return std::nullopt;
                const ExtractContext ctx{scene, e, scene.getWorldTransform(e)};
                if constexpr (std::is_same_v<R, Item>)
                    return std::optional<Item>(fn(ctx, c));
                else
                    return fn(ctx, c);
            };
            constexpr bool cacheable = std::is_copy_constructible_v<Item>;
            if constexpr (cacheable) {
                if (mode == ExtractMode::Incremental && inc.cache) {
                    using Cache = std::unordered_map<std::uint32_t, std::optional<Item>>;
                    const Cache* prev = inc.dirty && *inc.cache ? static_cast<const Cache*>(inc.cache->get()) : nullptr;
                    auto next = std::make_shared<Cache>();
                    auto& vec = out.mutableItems<Item>();
                    scene.each<Component>([&](Entity e, const Component& c) {
                        std::optional<Item> item;
                        bool reuse = false;
                        if (prev && !inc.dirty->contains(e.id)) {
                            if (const auto it = prev->find(e.id); it != prev->end()) {
                                item = it->second;
                                reuse = true;
                            }
                        }
                        if (!reuse)
                            item = compute(e, c);
                        if (inc.reused && reuse)
                            ++*inc.reused;
                        else if (inc.extracted)
                            ++*inc.extracted;
                        next->emplace(e.id, item);
                        if (item)
                            vec.push_back(*item);
                    });
                    *inc.cache = std::move(next);
                    return;
                }
            }
            if (inc.cache)
                inc.cache->reset();
            scene.each<Component>([&](Entity e, const Component& c) {
                if (auto item = compute(e, c))
                    out.mutableItems<Item>().push_back(std::move(*item));
                if (inc.extracted)
                    ++*inc.extracted;
            });
        });
    }

    /// Whole-scene extractor for data that needs cross-entity resolution (ids, forward references, limits).
    /// fn(const Scene&, SceneRenderData&) runs once per extraction and may append to `diagnostics`.
    template<class Fn>
    void registerSceneExtractor(Fn fn)
    {
        m_custom.push_back([fn = std::move(fn)](const Scene& scene, SceneRenderData& out, const detail::IncrementalContext&) {
            fn(scene, out);
        });
    }

    [[nodiscard]] std::size_t customExtractorCount() const noexcept { return m_custom.size(); }

    /// Extracts built-in and custom data from scratch. Does not modify the scene.
    [[nodiscard]] std::shared_ptr<const SceneRenderData> extract(const Scene& scene) const;

    /// Incremental extraction: only entities the change set lists (created, changed, destroyed) and the
    /// descendants of created/changed entities are re-extracted; every other item is copied from the previous
    /// snapshot in `state`. The result is identical to extract(scene).
    ///
    /// `changes` must be the change set returned by Scene::commit() for the window since the previous call
    /// with this `state`. When the chain does not line up (first call, another scene, someone else called
    /// commit() in between, the root changed) the extraction silently falls back to a full one. Whole-scene
    /// extractors (registerSceneExtractor) run on every extraction.
    [[nodiscard]] std::shared_ptr<const SceneRenderData> extract(const Scene& scene, ExtractionState& state,
                                                                 const SceneChangeSet& changes) const;

private:
    using CustomFn = std::function<void(const Scene&, SceneRenderData&, const detail::IncrementalContext&)>;
    [[nodiscard]] std::shared_ptr<const SceneRenderData> extractImpl(const Scene& scene, ExtractionState* state,
                                                                     const SceneChangeSet* changes) const;
    std::vector<CustomFn> m_custom;
};

} // namespace mvx
