// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Device-wide cache of label textures (private). One entry per (provider, handle, revision), shared by every view
// on the device and freed (deferred through the device's retire lists) when the last view lets go.

#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

#include <mvx/core/Profiler.hpp>
#include <mvx/graphics/GpuResources.hpp>
#include <mvx/graphics/GraphicsContext.hpp>
#include <mvx/segmentation/LabelVolumeLibrary.hpp>

namespace mvx {

/// The GPU copy of one revision of a label map's voxels. Immutable after creation.
struct SharedGpuLabels {
    SharedGpuLabels() = default;
    SharedGpuLabels(const SharedGpuLabels&) = delete;
    SharedGpuLabels& operator=(const SharedGpuLabels&) = delete;
    ~SharedGpuLabels()
    {
        if (hub)
            hub->trackAllocation(-bytes);
    }

    std::shared_ptr<SharedGpuResources> hub;          // first member: destroyed last, keeps the device alive
    std::shared_ptr<ILabelVolumeProvider> provider;   // pins the provider identity the key refers to
    RhiPtr<rhi::Texture> labels;                      ///< R8UI / R16UI / R32UI
    RhiPtr<rhi::Texture> blocks;                      ///< R8UI: LabelVolume::occupancy()
    std::uint64_t revision = 0;
    std::int64_t bytes = 0;
    rhi::Device::RecordingStamp uploadStamp;
};

class SegmentationTextureCache {
public:
    struct Key {
        const void* provider = nullptr;
        LabelVolumeHandle handle;
        friend bool operator==(const Key&, const Key&) = default;
    };
    struct KeyHash {
        std::size_t operator()(const Key& k) const noexcept
        {
            return std::hash<const void*>{}(k.provider) * 1000003u ^ std::hash<LabelVolumeHandle>{}(k.handle);
        }
    };

    struct Acquired {
        std::shared_ptr<SharedGpuLabels> labels;
        bool uploaded = false;
    };

    [[nodiscard]] Acquired acquire(GraphicsContext& gfx, const std::shared_ptr<ILabelVolumeProvider>& provider,
                                   LabelVolumeHandle handle, const LabelSnapshot& snapshot, rhi::ResourceUpdateBatch* up)
    {
        const Key key{provider.get(), handle};
        std::lock_guard lock(m_mutex);
        if (auto it = m_entries.find(key); it != m_entries.end()) {
            if (auto alive = it->second.lock(); alive && alive->revision == snapshot.revision)
                return {std::move(alive), false};
        }
        auto created = upload(gfx, provider, snapshot, up);
        if (!created)
            return {};
        m_entries[key] = created;
        for (auto it = m_entries.begin(); it != m_entries.end();)
            it = it->second.expired() ? m_entries.erase(it) : std::next(it);
        return {std::move(created), true};
    }

private:
    static RhiPtr<rhi::Texture> texture3D(GraphicsContext& gfx, rhi::Texture::Format format,
                                          const std::array<int, 3>& dims, const std::uint8_t* data,
                                          std::size_t bytesPerTexel, rhi::ResourceUpdateBatch* up)
    {
        auto tex = adopt(gfx.rhi()->newTexture(format, dims[0], dims[1], dims[2], 1, rhi::Texture::ThreeDimensional));
        if (!tex->create())
            return {};
        const std::size_t slice = static_cast<std::size_t>(dims[0]) * static_cast<std::size_t>(dims[1]) * bytesPerTexel;
        std::vector<rhi::TextureUploadEntry> entries;
        entries.reserve(static_cast<std::size_t>(dims[2]));
        for (int z = 0; z < dims[2]; ++z) {
            const std::uint8_t* src = data + static_cast<std::size_t>(z) * slice;
            entries.emplace_back(z, 0, rhi::TextureSubresourceUploadDescription(std::vector<std::uint8_t>(src, src + slice)));
        }
        rhi::TextureUploadDescription desc;
        desc.setEntries(std::move(entries));
        up->uploadTexture(tex.get(), std::move(desc));
        return tex;
    }

    static std::shared_ptr<SharedGpuLabels> upload(GraphicsContext& gfx,
                                                   const std::shared_ptr<ILabelVolumeProvider>& provider,
                                                   const LabelSnapshot& snapshot, rhi::ResourceUpdateBatch* up)
    {
        MVX_PROFILE_ZONE("segmentation.gpuUpload");
        const LabelVolume& v = *snapshot.volume;
        const rhi::Texture::Format format = v.type() == LabelType::UInt8    ? rhi::Texture::R8UI
                                            : v.type() == LabelType::UInt16 ? rhi::Texture::R16UI
                                                                            : rhi::Texture::R32UI;
        auto g = std::make_shared<SharedGpuLabels>();
        g->labels = texture3D(gfx, format, v.geometry().dims,
                              reinterpret_cast<const std::uint8_t*>(v.bytes().data()), bytesPerLabel(v.type()), up);
        g->blocks = texture3D(gfx, rhi::Texture::R8UI, v.occupancyDims(), v.occupancy().data(), 1, up);
        if (!g->labels || !g->blocks) {
            gfx.log().error("SegmentationRenderer: 3D texture creation failed");
            return nullptr;
        }
        g->hub = gfx.sharedResources();
        g->provider = provider;
        g->revision = snapshot.revision;
        g->bytes = v.byteSize() + static_cast<std::int64_t>(v.occupancy().size());
        g->uploadStamp = gfx.rhi()->recordingStamp();
        gfx.trackAllocation(g->bytes);
        return g;
    }

    std::mutex m_mutex;
    std::unordered_map<Key, std::weak_ptr<SharedGpuLabels>, KeyHash> m_entries;
};

} // namespace mvx
