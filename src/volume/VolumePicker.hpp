// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Picking of ray marched volumes, shared by VolumeRenderer and StreamingVolumeRenderer (private).

#include <memory>
#include <vector>

#include <mvx/imaging/ImageVolume.hpp>
#include <mvx/rendering/PickSupport.hpp>
#include <mvx/rendering/Renderer.hpp>
#include <mvx/volume/TransferFunction.hpp>
#include <mvx/volume/VolumeComponent.hpp>

namespace mvx {

/// One volume to pick in: what it looks like and where its data is.
struct VolumePickItem {
    Entity entity;
    Mat4 world;                       ///< patient space -> world
    VolumeRenderMode mode = VolumeRenderMode::Dvr;
    WindowLevel window;
    TransferFunction::Lut lut{};
    float opacityScale = 1.0f;
    double sampleDistanceMm = 0.0;
    SlicePlane slice;

    VolumeGeometry geometry;          ///< of the grid in `texture` (of level 0 when streamed)
    VoxelType type = VoxelType::Int16;
    double rescaleSlope = 1.0, rescaleIntercept = 0.0;
    rhi::Texture* texture = nullptr;  ///< the volume, or the brick atlas
    rhi::Texture* pageTable = nullptr; ///< streamed volumes
    float brickSize = 0, cellSize[3]{}, atlasSize[3]{}, slotDim = 0, pageCells[3]{}, border = 0;

    VolumeHandle handle;
    BrickedVolumeHandle bricked;
    /// The volume as the application provided it (not downsampled): voxel indices and stored values are read from
    /// it. Null for streamed volumes, whose values come from the brick cache.
    std::shared_ptr<const ImageVolume> source;
};

class VolumePicker {
public:
    /// Records the pick of `items`; false when there is nothing to do or a resource cannot be created.
    [[nodiscard]] bool record(const RendererPickRequest& request, const std::vector<VolumePickItem>& items,
                              bool streamed, RendererPickHitsCallback done);
    void release();
    [[nodiscard]] std::uint64_t bytes() const noexcept;

private:
    PickTarget m_target;
    PickBufferPool m_ubos;
    rhi::Shader m_vs, m_fs, m_fsStreamed;
    RhiPtr<rhi::Sampler> m_linear, m_nearest;
    RhiPtr<rhi::GraphicsPipeline> m_pipeline;
    std::vector<std::pair<std::size_t, RhiPtr<rhi::Texture>>> m_luts; ///< by content hash
};

} // namespace mvx
