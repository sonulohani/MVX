// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <memory>

#include <mvx/core/Result.hpp>
#include <mvx/imaging/VolumeLibrary.hpp>
#include <mvx/rendering/Renderer.hpp>
#include <mvx/segmentation/Export.hpp>
#include <mvx/segmentation/LabelVolumeLibrary.hpp>
#include <mvx/segmentation/SegmentationComponent.hpp>

namespace mvx {

/// Draws and picks SegmentationItems: label overlays on MPR slices and label regions in 3D.
///
/// Label maps live in unsigned integer 3D textures (R8UI, R16UI or R32UI, the width of the data) read with
/// texelFetch only, so ids are never interpolated or rounded. Rendering and picking walk the voxels with the same
/// traversal. Segmentations are translucent contributors drawn over the volumes of the same depth; meshes in front
/// occlude them.
///
///   builder.addExtractor<SegmentationComponent, SegmentationItem>(segmentationExtractor())
///          .addRenderer(std::make_unique<SegmentationRenderer>(labelLibrary, volumeLibrary));
class MVX_SEGMENTATION_EXPORT SegmentationRenderer final : public IRenderer {
public:
    static constexpr RendererId kId = RendererId::fromName("mvx.segmentation");

    /// `images` resolves SegmentationComponent::sourceVolume (for intensities and the patient frame); optional.
    explicit SegmentationRenderer(std::shared_ptr<ILabelVolumeProvider> labels,
                                  std::shared_ptr<IVolumeProvider> images = {});
    ~SegmentationRenderer() override;

    [[nodiscard]] RendererTraits traits() const override { return {kId, "SegmentationRenderer", 11}; }
    void initialize(GraphicsContext& graphics) override;
    void prepare(const RenderScene& scene, FramePrepareContext& context) override;
    void render(RenderContext& context, const RenderQueue& queue) override;
    void releaseResources(GraphicsContext& graphics) override;
    [[nodiscard]] bool pickHits(const RendererPickRequest& request, RendererPickHitsCallback done) override;
    [[nodiscard]] PickTargets pickTargets() const override { return PickTargets::Segmentation; }
    [[nodiscard]] std::function<void(std::vector<PickHit>&)> pickPostProcessor(const RendererPickRequest& request) override;
    [[nodiscard]] std::uint64_t pickMemoryBytes() const override;

    /// Label textures uploaded so far (tests verify there is no per-frame re-upload).
    [[nodiscard]] std::uint64_t textureUploads() const noexcept;
    /// Label maps this view currently keeps on the GPU.
    [[nodiscard]] std::size_t residentLabelVolumes() const noexcept;

    /// Whether `volume` can be shown and picked on this device. Label maps are never downsampled (that would
    /// invent or lose labels), so one larger than the device's 3D texture limit is unsupported: it is not drawn,
    /// and a pick that asks for it fails.
    [[nodiscard]] static Result<void> supports(const GraphicsContext& graphics, const LabelVolume& volume);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

/// True when the label map or its table changed since `detail` was picked, or the map is gone.
[[nodiscard]] MVX_SEGMENTATION_EXPORT bool isStale(const SegmentationPickDetail& detail,
                                                   const ILabelVolumeProvider& labels);

} // namespace mvx
