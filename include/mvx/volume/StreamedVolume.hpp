// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>

#include <mvx/imaging/BrickedVolume.hpp>
#include <mvx/rendering/SceneExtractor.hpp>
#include <mvx/volume/BrickStreamer.hpp>
#include <mvx/volume/Export.hpp>
#include <mvx/volume/VolumeComponent.hpp>

namespace mvx {

/// Application component: draw a volume that is streamed brick by brick instead of being uploaded whole.
/// Same look controls as VolumeComponent. The entity's world transform maps patient space (mm) to world
/// space. Needs `streamedVolumeExtractor()` and a `StreamingVolumeRenderer`.
struct StreamedVolumeComponent {
    BrickedVolumeHandle volume;
    VolumeRenderMode mode = VolumeRenderMode::Dvr;
    WindowLevel window = WindowLevel::softTissue();
    TransferFunction transferFunction = TransferFunction::grayscale();
    float opacityScale = 1.0f;
    double sampleDistanceMm = 0.0;   ///< ray step; 0 = half the smallest voxel spacing
    bool shaded = false;
    SlicePlane slice;                ///< used by VolumeRenderMode::Slice
};

/// Render-side description of one streamed volume.
struct StreamedVolumeItem {
    Entity entity;
    BrickedVolumeHandle volume;
    Mat4 world;
    VolumeRenderMode mode = VolumeRenderMode::Dvr;
    WindowLevel window;
    TransferFunction::Lut lut{};
    float opacityScale = 1.0f;
    double sampleDistanceMm = 0.0;
    bool shaded = false;
    SlicePlane slice;
    int priority = 0;
    std::uint32_t layerMask = 1u;
};

[[nodiscard]] MVX_VOLUME_EXPORT std::function<std::optional<StreamedVolumeItem>(const ExtractContext&, const StreamedVolumeComponent&)>
streamedVolumeExtractor();

/// Knobs of the streaming renderer. They may change at any time from any thread; a change of `cacheBytes` or
/// `loaderThreads` rebuilds the brick cache (everything resident is dropped and streams in again).
struct StreamingSettings {
    /// GPU memory for resident bricks, per streamed volume. This is the number that bounds VRAM use: the
    /// volume may be many times larger. Clamped to what the device's 3D texture limit allows.
    std::int64_t cacheBytes = 256ll * 1024 * 1024;
    int uploadsPerFrame = 8;  ///< bricks copied to the GPU per frame at most
    int loaderThreads = 2;
    double lodBias = 1.0;     ///< 1 = about one voxel per pixel; larger is coarser and cheaper
};

struct StreamingStats {
    bool active = false;              ///< a streamed volume was drawn
    std::array<int, 3> dims{};        ///< full-resolution voxels
    int brickSize = 0;
    int levels = 0;
    std::int64_t fullBytes = 0;       ///< what the whole volume would take on the GPU
    std::int64_t cacheBytes = 0;      ///< what the brick cache actually takes
    StreamerStats streamer;
};

/// Shared between the application and the renderer: settings flow in, statistics flow out. Thread-safe, so a
/// GUI thread can read the numbers while the render thread updates them.
class MVX_VOLUME_EXPORT StreamingControl {
public:
    [[nodiscard]] StreamingSettings settings() const
    {
        std::lock_guard lock(m_mutex);
        return m_settings;
    }
    void setSettings(const StreamingSettings& s)
    {
        std::lock_guard lock(m_mutex);
        m_settings = s;
    }
    /// Statistics of the volume drawn last.
    [[nodiscard]] StreamingStats stats() const
    {
        std::lock_guard lock(m_mutex);
        return m_stats;
    }
    void publish(const StreamingStats& s)
    {
        std::lock_guard lock(m_mutex);
        m_stats = s;
    }

private:
    mutable std::mutex m_mutex;
    StreamingSettings m_settings;
    StreamingStats m_stats;
};

} // namespace mvx
