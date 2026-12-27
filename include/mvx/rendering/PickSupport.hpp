// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Helpers for code that implements IRenderer::pickHits(): the cropped projection, a small render target read back
// asynchronously and uniform buffers that stay valid when several picks are recorded into one frame.

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include <mvx/core/Geometry2D.hpp>
#include <mvx/core/Math.hpp>
#include <mvx/graphics/GpuResources.hpp>
#include <mvx/graphics/GraphicsContext.hpp>
#include <mvx/rendering/Export.hpp>
#include <mvx/rendering/RenderView.hpp>

namespace mvx {

/// view.viewProjection cropped so that the pixel `pixel` fills the whole viewport: draw with it into a 1x1
/// viewport and the fragment shader sees exactly the pixel's centre.
[[nodiscard]] MVX_RENDERING_EXPORT Mat4 pickViewProjection(const RenderView& view, Point pixel);

[[nodiscard]] inline bool pickPixelInside(const RenderView& view, Point pixel) noexcept
{
    return pixel.x() >= 0 && pixel.y() >= 0 && pixel.x() < view.width && pixel.y() < view.height;
}

/// A `columns` x 1 render target with a D32F depth buffer. Each column is an independent 1x1 pick: set the
/// viewport and scissor to {column, 0, 1, 1} to get one answer per object from a single pass.
class MVX_RENDERING_EXPORT PickTarget {
public:
    PickTarget();
    ~PickTarget();
    PickTarget(const PickTarget&) = delete;
    PickTarget& operator=(const PickTarget&) = delete;

    static constexpr std::uint32_t kMaxColumns = 4096;

    /// Makes the target at least `columns` wide with the given colour formats (the same on every call).
    [[nodiscard]] bool ensure(GraphicsContext& graphics, std::uint32_t columns,
                              const std::vector<rhi::Texture::Format>& formats);
    void release();
    [[nodiscard]] rhi::TextureRenderTarget* renderTarget() const noexcept;
    [[nodiscard]] rhi::RenderPassDescriptor* renderPassDescriptor() const noexcept;
    [[nodiscard]] std::uint32_t columns() const noexcept;
    [[nodiscard]] std::uint64_t bytes() const noexcept;

    /// The texels of the colour attachments after the frame completed.
    struct Texels {
        std::uint32_t columns = 0;
        std::vector<std::vector<std::uint8_t>> attachments; ///< tightly packed, one row of `columns` texels
        bool failed = false;                              ///< nothing was read (device lost)
        template<class T>
        [[nodiscard]] const T* row(std::size_t attachment) const noexcept
        {
            return reinterpret_cast<const T*>(attachments[attachment].data());
        }
    };
    /// Records the readback of every colour attachment (after endPass()); `done` runs once, when the frame
    /// completes.
    void readBack(rhi::CommandBuffer* commandBuffer, std::function<void(const Texels&)> done);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

/// Dynamic buffers handed out once per frame slot each, so that data written for one pick is not overwritten by
/// the next pick recorded into the same frame.
class MVX_RENDERING_EXPORT PickBufferPool {
public:
    explicit PickBufferPool(rhi::Buffer::UsageFlags usage = rhi::Buffer::UniformBuffer) : m_usage(usage) {}

    /// A Dynamic buffer of at least `bytes` bytes, not handed out before in the current frame; nullptr on failure.
    [[nodiscard]] rhi::Buffer* acquire(rhi::Device* device, std::uint32_t bytes);
    void release();
    [[nodiscard]] std::uint64_t bytes() const noexcept;

private:
    struct Entry {
        RhiPtr<rhi::Buffer> buffer;
        std::uint64_t frame = ~0ull;
    };
    rhi::Buffer::UsageFlags m_usage;
    std::vector<Entry> m_entries;
};

} // namespace mvx
