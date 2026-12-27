// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

namespace mvx {

/// Strongly typed handle: slot index + generation (stale detection) + owner
/// (identifies the store that issued it, for ownership validation).
/// A default-constructed handle is invalid.
template<class Tag>
struct Handle {
    static constexpr std::uint32_t kInvalid = 0xFFFFFFFFu;

    std::uint32_t index = kInvalid;
    std::uint32_t generation = 0;
    std::uint32_t owner = 0;

    [[nodiscard]] constexpr bool isValid() const noexcept { return index != kInvalid; }
    explicit constexpr operator bool() const noexcept { return isValid(); }

    friend constexpr bool operator==(const Handle&, const Handle&) = default;
};

struct MeshTag {};
struct VolumeTag {};
struct BrickedVolumeTag {};
struct MaterialTag {};
struct TextureTag {};
struct BufferTag {};
struct ShaderTag {};
struct PipelineTag {};
struct RenderTargetTag {};
struct LabelVolumeTag {};

using MeshHandle = Handle<MeshTag>;
using VolumeHandle = Handle<VolumeTag>;
using BrickedVolumeHandle = Handle<BrickedVolumeTag>;
using MaterialHandle = Handle<MaterialTag>;
using TextureHandle = Handle<TextureTag>;
using BufferHandle = Handle<BufferTag>;
using ShaderHandle = Handle<ShaderTag>;
using PipelineHandle = Handle<PipelineTag>;
using RenderTargetHandle = Handle<RenderTargetTag>;
using LabelVolumeHandle = Handle<LabelVolumeTag>;

} // namespace mvx

template<class Tag>
struct std::hash<mvx::Handle<Tag>> {
    std::size_t operator()(const mvx::Handle<Tag>& h) const noexcept
    {
        std::size_t v = h.index;
        v = v * 1099511628211ull ^ h.generation;
        v = v * 1099511628211ull ^ h.owner;
        return v;
    }
};
