// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Helpers for depth-bounded translucent contributors (volumes, CSG, third-party renderers): the shader tells which of
// the TranslucentRange bounds apply through a tiny uniform buffer, and the bindings of a draw depend on the textures of
// the range. See docs/unified_transparency.md.

#include <cstddef>
#include <cstdint>
#include <tuple>

#include <vector>

#include <mvx/graphics/GpuResources.hpp>
#include <mvx/graphics/GraphicsContext.hpp>
#include <mvx/rendering/ABufferTargets.hpp>
#include <mvx/rendering/Renderer.hpp>

namespace mvx {

/// Four 16-byte uniform buffers, one per combination of (near bound used, far bound used). Updated every frame
/// (dynamic buffers keep one copy per frame in flight).
class SlabFlags {
public:
    bool create(rhi::Device* rhi)
    {
        for (auto& b : m_buffers) {
            b = adopt(rhi->newBuffer(rhi::Buffer::Dynamic, rhi::Buffer::UniformBuffer, 16));
            if (!b->create())
                return false;
        }
        return true;
    }
    void update(rhi::ResourceUpdateBatch* up)
    {
        for (int i = 0; i < 4; ++i) {
            const float v[4] = {(i & 1) ? 1.0f : 0.0f, (i & 2) ? 1.0f : 0.0f, 0.0f, 0.0f};
            up->updateDynamicBuffer(m_buffers[static_cast<std::size_t>(i)].get(), 0, sizeof v, v);
        }
    }
    [[nodiscard]] rhi::Buffer* buffer(bool nearBound, bool farBound) const
    {
        return m_buffers[static_cast<std::size_t>((nearBound ? 1 : 0) | (farBound ? 2 : 0))].get();
    }
    void reset()
    {
        for (auto& b : m_buffers)
            b.reset();
    }

private:
    RhiPtr<rhi::Buffer> m_buffers[4];
};

/// Everything one shader-resource-bindings object of a volume draw references that can change per slab.
/// Cache key of the descriptor sets a slab draw needs. Textures are identified by their serial, not their
/// address: a recreated texture (a resized view, a re-created peel layer) may reuse an address, and a descriptor
/// set that still points at the destroyed image view would then be reused.
struct SlabBindingKey {
    const rhi::Texture* opaque;   ///< what the descriptor set is built from
    const rhi::Texture* nearDepth;
    const rhi::Texture* farDepth;
    const rhi::Buffer* flags;
    std::uint64_t serials[3];     ///< what identifies it: pointers alone can repeat after a recreate
    const ABufferTargets* aBuffer = nullptr;   ///< TransparencyMode::ABuffer: its lists are bound too
    std::uint64_t aBufferGeneration = 0;
    friend bool operator<(const SlabBindingKey& a, const SlabBindingKey& b)
    {
        return std::tie(a.serials[0], a.serials[1], a.serials[2], a.flags, a.aBufferGeneration) <
               std::tie(b.serials[0], b.serials[1], b.serials[2], b.flags, b.aBufferGeneration);
    }
};

inline SlabBindingKey slabKey(const TranslucentRange& range, const SlabFlags& flags)
{
    const auto serial = [](const rhi::Texture* t) { return t ? t->serial() : std::uint64_t{0}; };
    const rhi::Texture* opaque = range.opaqueDepth;
    const rhi::Texture* nearD = range.nearDepth ? range.nearDepth : opaque;
    const rhi::Texture* farD = range.farDepth ? range.farDepth : opaque;
    return {opaque,
            nearD,
            farD,
            flags.buffer(range.nearDepth != nullptr, range.farDepth != nullptr),
            {serial(opaque), serial(nearD), serial(farD)},
            range.aBuffer,
            range.aBuffer ? range.aBuffer->generation() : 0u};
}

/// Adds the A-buffer's storage buffers (bindings 12 and 13) to a slab draw's bindings when the key has one. The
/// pipelines of the MVX_ABUFFER shader variant must be created against bindings that include them.
inline void appendABufferBindings(std::vector<rhi::ShaderResourceBinding>& bindings, const SlabBindingKey& key)
{
    if (key.aBuffer)
        key.aBuffer->appendBindings(bindings);
}

} // namespace mvx
