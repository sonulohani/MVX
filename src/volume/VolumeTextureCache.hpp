// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Device-wide cache of volume 3D textures (private to the volume module). One entry per
// (provider, volume, downsample limits, revision); every VolumeRenderer of every view on the device
// that needs it holds a shared_ptr, so a 512^3 volume shown in three views is uploaded once and
// freed (deferred through the device's retire lists) when the last view lets go.

#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

#include <mvx/core/Profiler.hpp>
#include <mvx/graphics/GraphicsContext.hpp>
#include <mvx/graphics/GpuResources.hpp>
#include <mvx/imaging/VolumeLibrary.hpp>

namespace mvx {

/// The GPU copy of one volume revision. Immutable after creation.
struct SharedGpuVolume {
    SharedGpuVolume() = default;
    SharedGpuVolume(const SharedGpuVolume&) = delete;
    SharedGpuVolume& operator=(const SharedGpuVolume&) = delete;
    ~SharedGpuVolume()
    {
        if (hub)
            hub->trackAllocation(-bytes);
        // `texture` is destroyed after this body (deleteLater, safe with frames in flight); `hub` last.
    }

    std::shared_ptr<SharedGpuResources> hub;   // first member: destroyed last, keeps the device alive
    std::shared_ptr<IVolumeProvider> provider; // pins the provider identity the key refers to
    RhiPtr<rhi::Texture> texture;
    std::shared_ptr<const ImageVolume> effective; ///< what is on the GPU (the source, or a downsampled copy)
    int factor = 1;
    std::uint64_t revision = 0;
    std::int64_t bytes = 0;
    rhi::Device::RecordingStamp uploadStamp;
};

class VolumeTextureCache {
public:
    struct Key {
        const void* provider = nullptr;
        VolumeHandle handle;
        int maxDimension = 0;
        std::int64_t maxBytes = 0;
        friend bool operator==(const Key&, const Key&) = default;
    };
    struct KeyHash {
        std::size_t operator()(const Key& k) const noexcept
        {
            std::size_t h = std::hash<const void*>{}(k.provider);
            h = h * 1000003u ^ std::hash<VolumeHandle>{}(k.handle);
            h = h * 1000003u ^ std::hash<int>{}(k.maxDimension);
            h = h * 1000003u ^ std::hash<std::int64_t>{}(k.maxBytes);
            return h;
        }
    };

    struct Acquired {
        std::shared_ptr<SharedGpuVolume> volume;
        bool uploaded = false;   ///< this call created the texture and queued its upload
    };

    /// The resident texture for `revision` of `handle`, uploading (through `up`) when no view has yet.
    [[nodiscard]] Acquired acquire(GraphicsContext& gfx, const std::shared_ptr<IVolumeProvider>& provider, VolumeHandle handle,
                                   const std::shared_ptr<const ImageVolume>& source, std::uint64_t revision, int maxDimension,
                                   std::int64_t maxBytes, rhi::ResourceUpdateBatch* up)
    {
        const Key key{provider.get(), handle, maxDimension, maxBytes};
        std::lock_guard lock(m_mutex);
        if (auto it = m_entries.find(key); it != m_entries.end()) {
            if (auto alive = it->second.lock(); alive && alive->revision == revision)
                return {std::move(alive), false};
        }
        auto created = upload(gfx, provider, source, revision, maxDimension, maxBytes, up);
        if (!created)
            return {};
        m_entries[key] = created;
        for (auto it = m_entries.begin(); it != m_entries.end();)   // forget entries nobody holds any more
            it = it->second.expired() ? m_entries.erase(it) : std::next(it);
        return {std::move(created), true};
    }

    [[nodiscard]] std::size_t liveEntries() const
    {
        std::lock_guard lock(m_mutex);
        std::size_t n = 0;
        for (const auto& [k, w] : m_entries)
            n += w.expired() ? 0 : 1;
        return n;
    }

private:
    static rhi::Texture::Format textureFormat(VoxelType t)
    {
        switch (t) {
        case VoxelType::UInt8: return rhi::Texture::R8;
        case VoxelType::Int16:
        case VoxelType::UInt16: return rhi::Texture::R16;
        case VoxelType::Float32: return rhi::Texture::R32F;
        }
        return rhi::Texture::R8;
    }

    /// Smallest downsample factor whose result fits the configured and device limits.
    static int factorFor(const GraphicsContext& gfx, const VolumeGeometry& g, std::size_t bpv, int maxDimension,
                         std::int64_t maxBytes)
    {
        int limit = gfx.capabilities().maxTextureSize > 0 ? gfx.capabilities().maxTextureSize : 2048;
        if (maxDimension > 0)
            limit = std::min(limit, maxDimension);
        int f = 1;
        auto fits = [&](int factor) {
            std::int64_t voxels = 1;
            for (int a = 0; a < 3; ++a) {
                const int n = (g.dims[static_cast<std::size_t>(a)] + factor - 1) / factor;
                if (n > limit)
                    return false;
                voxels *= n;
            }
            return maxBytes <= 0 || voxels * static_cast<std::int64_t>(bpv) <= maxBytes;
        };
        while (!fits(f) && f < 64)
            ++f;
        return f;
    }

    std::shared_ptr<SharedGpuVolume> upload(GraphicsContext& gfx, const std::shared_ptr<IVolumeProvider>& provider,
                                            const std::shared_ptr<const ImageVolume>& source, std::uint64_t revision,
                                            int maxDimension, std::int64_t maxBytes, rhi::ResourceUpdateBatch* up)
    {
        MVX_PROFILE_ZONE("volume.gpuUpload");
        rhi::Device* rhi = gfx.rhi();
        const rhi::Texture::Format fmt = textureFormat(source->type());
        if (!rhi->isTextureFormatSupported(fmt)) {
            gfx.log().error("VolumeRenderer: the device cannot sample this voxel format");
            return nullptr;
        }

        // Pick a downsample factor from the limits, and retry with a coarser one if the device still refuses.
        int factor = factorFor(gfx, source->geometry(), bytesPerVoxel(source->type()), maxDimension, maxBytes);
        std::shared_ptr<const ImageVolume> vol;
        RhiPtr<rhi::Texture> tex;
        for (;; ++factor) {
            if (factor == 1) {
                vol = source;
            } else {
                auto ds = source->downsampled(factor);
                if (!ds) {
                    gfx.log().error("VolumeRenderer: downsampling failed: " + ds.error().message);
                    return nullptr;
                }
                vol = ds.value();
            }
            const auto& g = vol->geometry();
            tex = adopt(rhi->newTexture(fmt, g.dims[0], g.dims[1], g.dims[2], 1, rhi::Texture::ThreeDimensional));
            if (tex->create())
                break;
            if (factor >= 64) {
                gfx.log().error("VolumeRenderer: 3D texture creation failed");
                return nullptr;
            }
        }
        if (factor > 1) {
            const auto& sg = source->geometry();
            gfx.log().warning("VolumeRenderer: volume " + std::to_string(sg.dims[0]) + "x" + std::to_string(sg.dims[1]) +
                              "x" + std::to_string(sg.dims[2]) + " exceeds the texture limits; rendering a " +
                              std::to_string(factor) + "x downsampled copy");
        }

        // One upload entry per depth slice; Int16 is biased to unsigned so R16 normalises it.
        const auto& g = vol->geometry();
        const std::size_t sliceVoxels = static_cast<std::size_t>(g.dims[0]) * static_cast<std::size_t>(g.dims[1]);
        const std::size_t bpv = bytesPerVoxel(vol->type());
        const auto bytes = vol->bytes();
        rhi::TextureUploadDescription desc;
        std::vector<rhi::TextureUploadEntry> entries;
        entries.reserve(static_cast<std::size_t>(g.dims[2]));
        for (int z = 0; z < g.dims[2]; ++z) {
            const std::byte* src = bytes.data() + static_cast<std::size_t>(z) * sliceVoxels * bpv;
            std::vector<std::uint8_t> slice(reinterpret_cast<const std::uint8_t*>(src),
                                            reinterpret_cast<const std::uint8_t*>(src) + sliceVoxels * bpv);
            if (vol->type() == VoxelType::Int16) {
                auto* p = reinterpret_cast<std::uint16_t*>(slice.data());
                for (std::size_t i = 0; i < sliceVoxels; ++i)
                    p[i] = static_cast<std::uint16_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(p[i])) + 32768);
            }
            entries.emplace_back(z, 0, rhi::TextureSubresourceUploadDescription(std::move(slice)));
        }
        desc.setEntries(entries.cbegin(), entries.cend());
        up->uploadTexture(tex.get(), desc);

        auto gv = std::make_shared<SharedGpuVolume>();
        gv->hub = gfx.sharedResources();
        gv->provider = provider;
        gv->texture = std::move(tex);
        gv->effective = vol;
        gv->factor = factor;
        gv->revision = revision;
        gv->bytes = vol->byteSize();
        gv->uploadStamp = rhi->recordingStamp();
        gfx.trackAllocation(gv->bytes);
        return gv;
    }

    mutable std::mutex m_mutex;
    std::unordered_map<Key, std::weak_ptr<SharedGpuVolume>, KeyHash> m_entries;
};

} // namespace mvx
