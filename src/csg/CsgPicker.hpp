// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <memory>

#include <mvx/csg/CsgModel.hpp>
#include <mvx/rendering/Renderer.hpp>

namespace mvx {

/// GPU picking of CSG results (docs/gpu_csg.md, "Picking"). Owned by CsgRenderer; not public API.
///
/// Records two 1x1 passes: the operands are rasterized (no depth test) into a one-pixel fragment list through the
/// view projection cropped to the picked pixel, then the csg_resolve surface logic runs for that pixel and writes
/// the nearest visible result surface (kind, base, tool, normal, view depth) to a storage buffer that is read back.
/// The world point is reconstructed on the CPU from the view depth. Comparison with ordinary meshes is the
/// engine's job (nearest wins).
class CsgPicker {
public:
    CsgPicker();
    ~CsgPicker();
    CsgPicker(const CsgPicker&) = delete;
    CsgPicker& operator=(const CsgPicker&) = delete;

    /// True when a pick was recorded (`done` runs once when its readback completes); false when there is nothing to
    /// pick (no bases visible in the view) or the picker could not be set up.
    [[nodiscard]] bool pick(const RendererPickRequest& request, const CsgSnapshot& snapshot, RendererPickCallback done);
    void release();
    [[nodiscard]] std::uint64_t bytes() const noexcept; ///< GPU memory of the pick resources

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace mvx
