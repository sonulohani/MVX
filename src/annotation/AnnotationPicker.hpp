// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// GPU picking of annotation items (private to AnnotationRenderer).

#include <unordered_map>

#include <mvx/annotation/Annotation.hpp>
#include <mvx/rendering/PickSupport.hpp>

namespace mvx {

class AnnotationPicker {
public:
    [[nodiscard]] bool record(const RendererPickRequest& request, RendererPickHitsCallback done);
    void release();
    [[nodiscard]] std::uint64_t bytes() const noexcept;

private:
    struct Geometry {
        RhiPtr<rhi::Buffer> capsules, vertices, indices;
        std::uint64_t lastUsed = 0;
        std::uint64_t bytes = 0;
    };
    Geometry* upload(rhi::Device* rhi, rhi::ResourceUpdateBatch* updates, const AnnotationGeometry& geometry);

    PickTarget m_target;
    PickBufferPool m_ubos;
    rhi::Shader m_capsuleVs, m_surfaceVs, m_fs;
    RhiPtr<rhi::GraphicsPipeline> m_capsules, m_surfaces;
    std::unordered_map<std::uint64_t, Geometry> m_geometry; ///< by AnnotationGeometry::id
    std::uint64_t m_picks = 0;
};

} // namespace mvx
