// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <memory>

#include <mvx/imaging/VolumeLibrary.hpp>
#include <mvx/rendering/Renderer.hpp>
#include <mvx/volume/Export.hpp>
#include <mvx/volume/VolumeItem.hpp>

namespace mvx {

/// Ray-marching renderer for VolumeItems: DVR, MIP and single-plane slices (MPR).
///
/// Draws the volume's bounding box and marches the view ray through a 3D texture in
/// the fragment shader. Items are ranged translucent contributors (FramePrepareContext::submitTranslucent):
/// the ray stops at the opaque scene depth and interleaves with translucent meshes according to the
/// engine's TransparencyMode (docs/unified_transparency.md).
///
/// Usage:
///   builder.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor())
///          .addRenderer(std::make_unique<VolumeRenderer>(library));
///
/// Large volumes are downsampled to fit the device and configured limits (see setMaxTextureDimension);
/// to keep full resolution of volumes that do not fit, use StreamingVolumeRenderer (bricked streaming).
///
/// The camera may be inside the volume. Under TransparencyMode::Sorted a volume is one object, so a translucent
/// mesh inside it is drawn wholly over or under it. Single-sampled and multisampled colour targets both work.
class MVX_VOLUME_EXPORT VolumeRenderer final : public IRenderer {
public:
    static constexpr RendererId kId = RendererId::fromName("mvx.volume");

    explicit VolumeRenderer(std::shared_ptr<IVolumeProvider> provider);
    ~VolumeRenderer() override;

    [[nodiscard]] RendererTraits traits() const override { return {kId, "VolumeRenderer", 10}; }
    void initialize(GraphicsContext& graphics) override;
    void prepare(const RenderScene& scene, FramePrepareContext& context) override;
    void render(RenderContext& context, const RenderQueue& queue) override;
    void releaseResources(GraphicsContext& graphics) override;
    /// GPU picking of the volumes this renderer draws (PickTargets::Volumes, docs/picking_system.md).
    [[nodiscard]] bool pickHits(const RendererPickRequest& request, RendererPickHitsCallback done) override;
    [[nodiscard]] PickTargets pickTargets() const override { return PickTargets::Volumes; }
    [[nodiscard]] std::uint64_t pickMemoryBytes() const override;

    /// Number of volume textures uploaded so far (tests verify there is no per-frame re-upload).
    [[nodiscard]] std::uint64_t textureUploads() const noexcept;
    /// Volumes currently resident on the GPU.
    [[nodiscard]] std::size_t residentVolumes() const noexcept;

    /// Largest 3D texture edge in voxels (0 = the device limit). Larger volumes are box-averaged down by the
    /// smallest integer factor that fits and a warning is logged; geometry and rendering stay correct, only the
    /// resolution drops. Applies to volumes uploaded after the call (bump the library revision to re-upload).
    void setMaxTextureDimension(int voxels);
    /// Largest GPU memory for one volume in bytes (0 = unlimited); same downsampling rule.
    void setMaxTextureBytes(std::int64_t bytes);
    /// Downsample factor of a resident volume (1 = full resolution), 0 when it is not resident.
    [[nodiscard]] int downsampleFactor(VolumeHandle handle) const;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace mvx
