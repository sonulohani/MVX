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
    /// TransparencyMode::ABuffer: size of the fragment pool as the average number of translucent fragments per
    /// pixel it holds (1..64). Fragments beyond it are dropped and counted (Engine::aBufferStats()). The pool
    /// costs 16 bytes per node (8 per pixel: 128 bytes per pixel, about 265 MB at 1920x1080) and is capped at
    /// 512 MiB. The A-buffer works with MSAA up to 8 samples and needs fragment shader stores and atomics;
    /// otherwise the engine logs a warning and draws sorted.
    int aBufferNodesPerPixel = 8;
    Vec4f clearColor{0.08f, 0.09f, 0.11f, 1.0f};
};

struct ResourceConfig {
    /// Budget for MVX-created GPU resources. The mesh cache evicts least-recently-used meshes to stay within it
    /// (they upload again when needed); resources in use by the current frame, volumes and render targets are
    /// never evicted and may exceed it (see SharedGpuResources::setBudget).
    std::uint64_t gpuMemoryBudget = 1ull << 30;
    /// Frames an unused GPU mesh stays resident before eviction.
    std::uint64_t meshEvictionFrames = 600;
    /// Build the GPU vertex data of new meshes on a worker thread instead of inside the frame. A mesh appears a
    /// frame or more after it is first needed (the engine reports FrameStats::redrawRequested until then).
    bool asyncMeshPreparation = false;
    /// Upload at most this many bytes of new meshes per frame (0 = unlimited); at least one mesh per frame.
    std::uint64_t meshUploadBytesPerFrame = 0;
};

/// Initialization-time configuration. Immutable after Engine creation.
struct EngineConfig {
    GraphicsConfig graphics;
    RenderConfig rendering;
    ResourceConfig resources;

    [[nodiscard]] MVX_ENGINE_EXPORT Result<void> validate() const;
};

} // namespace mvx
