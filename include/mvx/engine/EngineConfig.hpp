// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>

#include <mvx/core/Math.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/core/Units.hpp>
#include <mvx/engine/Export.hpp>
#include <mvx/graphics/GraphicsConfig.hpp>
#include <mvx/rendering/Types.hpp>

namespace mvx {

/// Rendering policy chosen by the application.
struct RenderConfig {
    /// MSAA sample count (1, 2, 4, 8 or 16) that hosts such as the Qt Quick item use
    /// when they create their render target. Applications that create an
    /// OffscreenTarget pass the count to it themselves. Device support is checked
    /// when the target is created.
    int sampleCount = 1;
    /// WeightedBlended also needs a single-sampled render target and a device with
    /// multiple render targets and RGBA16F/R16F; otherwise the engine logs a warning
    /// and draws sorted.
    TransparencyMode transparency = TransparencyMode::Sorted;
    /// Layers per pixel for TransparencyMode::DepthPeeling (1..8); deeper surfaces are not drawn.
    int depthPeelLayers = 4;
    Vec4f clearColor{0.08f, 0.09f, 0.11f, 1.0f};
};

struct ResourceConfig {
    /// Soft budget for MVX-created GPU resources (reported, not yet enforced).
    std::uint64_t gpuMemoryBudget = 1ull << 30;
    /// Frames an unused GPU mesh stays resident before eviction.
    std::uint64_t meshEvictionFrames = 600;
};

/// Initialization-time configuration. Immutable after Engine creation.
struct EngineConfig {
    GraphicsConfig graphics;
    RenderConfig rendering;
    ResourceConfig resources;

    [[nodiscard]] MVX_ENGINE_EXPORT Result<void> validate() const;
};

} // namespace mvx
