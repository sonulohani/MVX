// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <memory>

#include <mvx/imaging/BrickedVolume.hpp>
#include <mvx/rendering/Renderer.hpp>
#include <mvx/volume/Export.hpp>
#include <mvx/volume/StreamedVolume.hpp>

namespace mvx {

/// Ray-marching renderer for volumes that do not have to fit the GPU: DVR, MIP and MPR slices of a
/// StreamedVolumeItem, drawn from a fixed-size cache of bricks.
///
/// Each frame it asks a BrickStreamer which bricks the camera needs (fine near the camera, coarse far away,
/// nothing for what is off screen or invisible under the transfer function), uploads the ones that arrived
/// from the loader threads (at most `uploadsPerFrame`) and marches the ray through a page table into the
/// brick atlas. Missing bricks show a coarser stand-in, so the image appears at once and sharpens as bricks
/// stream in; while that is going on the renderer asks the host for further frames
/// (FrameStats::redrawRequested; Qt Quick's SceneWindow honours it).
///
/// Usage:
///   builder.addExtractor<StreamedVolumeComponent, StreamedVolumeItem>(streamedVolumeExtractor())
///          .addRenderer(std::make_unique<StreamingVolumeRenderer>(library, control));
///
/// Limitations (as VolumeRenderer): opaque geometry inside the volume does not occlude samples behind it;
/// with the camera inside the box the depth test is off. Where bricks of different resolution meet, the
/// transition is a visible step, not blended. Every engine (view) has its own cache.
class MVX_VOLUME_EXPORT StreamingVolumeRenderer final : public IRenderer {
public:
    static constexpr RendererId kId = RendererId::fromName("mvx.volume.streaming");

    /// `control` carries the settings in and the statistics out; a private one is made when omitted.
    explicit StreamingVolumeRenderer(std::shared_ptr<IBrickedVolumeProvider> provider,
                                     std::shared_ptr<StreamingControl> control = nullptr);
    ~StreamingVolumeRenderer() override;

    [[nodiscard]] RendererTraits traits() const override { return {kId, "StreamingVolumeRenderer", 11}; }
    void initialize(GraphicsContext& graphics) override;
    void prepare(const RenderScene& scene, FramePrepareContext& context) override;
    void render(RenderContext& context, const RenderQueue& queue) override;
    void releaseResources(GraphicsContext& graphics) override;
    /// GPU picking of the volumes this renderer draws (PickTargets::Volumes, docs/picking_system.md).
    [[nodiscard]] bool pickHits(const RendererPickRequest& request, RendererPickHitsCallback done) override;
    [[nodiscard]] PickTargets pickTargets() const override { return PickTargets::Volumes; }
    [[nodiscard]] std::uint64_t pickMemoryBytes() const override;

    [[nodiscard]] std::shared_ptr<StreamingControl> control() const;
    /// Streamed volumes with a cache on the GPU.
    [[nodiscard]] std::size_t residentVolumes() const noexcept;
    /// Statistics of a volume (zeroed when it has no cache).
    [[nodiscard]] StreamingStats stats(BrickedVolumeHandle handle) const;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace mvx
