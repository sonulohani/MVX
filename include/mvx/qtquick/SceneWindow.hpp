// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <memory>
#include <mutex>
#include <QPointer>
#include <QSet>
#include <QVariant>
#include <QVector3D>
#include <utility>
#include <vector>
#include <QtQuick/QQuickRhiItem>

#include <mvx/picking/PickingSystem.hpp>
#include <mvx/qtquick/Export.hpp>
#include <mvx/qtquick/Session.hpp>

namespace mvx::qtquick {

/// A Qt Quick item that shows a `Session`'s scene through the camera of
/// `session.orbit`. It renders into the item's own texture using the scene
/// graph's Vulkan device (adopted, Vulkan only) and a host-managed frame.
///
/// Mouse input: left drag orbits, right drag pans, wheel zooms (disable with
/// `interactive: false` to drive `session.orbit` yourself). A press and release without noticeable movement
/// also emits `clicked`, for example to pick points on a mesh.
///
/// Picking (docs/picking_system.md) runs on the GPU and is answered asynchronously on the GUI thread; several
/// picks are recorded per frame and nothing waits for the GPU. Positions are given in item coordinates and
/// converted to device pixels here, so high-DPI windows need no care.
class MVX_QTQUICK_EXPORT SceneWindow : public QQuickRhiItem {
    Q_OBJECT
    Q_PROPERTY(mvx::qtquick::Session* session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(bool interactive READ isInteractive WRITE setInteractive NOTIFY interactiveChanged)
    /// Empty while healthy; otherwise why rendering is unavailable (for example a non-Vulkan backend).
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    /// Problems the scene update dropped data for (for example invalid CSG tools), one per line; empty when none.
    /// The same messages are logged. Rendering continues without the dropped operands.
    Q_PROPERTY(QString sceneError READ sceneError NOTIFY sceneErrorChanged)
    /// Pick under the mouse while it moves (also while a button is held, for dragging) and report it as `hovered`.
    /// Only the newest position waits for a frame.
    Q_PROPERTY(bool hoverPicking READ hoverPicking WRITE setHoverPicking NOTIFY hoverPickingChanged)
    /// What hover picking and pickDetailed() look for by default: a combination of the Pick... values.
    Q_PROPERTY(int pickTargets READ pickTargets WRITE setPickTargets NOTIFY pickTargetsChanged)
    Q_PROPERTY(int framesRendered READ framesRendered NOTIFY framesRenderedChanged)
    /// GPU memory MVX tracks on the scene graph's device, summed over all SceneWindows (a mesh or volume shown
    /// in several views is counted once). Updated with the frame count.
    Q_PROPERTY(qulonglong gpuMemoryBytes READ gpuMemoryBytes NOTIFY gpuStatsChanged)
    /// Bytes of GPU mesh data of the session's meshes; one copy however many SceneWindows show them.
    Q_PROPERTY(qulonglong gpuMeshBytes READ gpuMeshBytes NOTIFY gpuStatsChanged)
    /// Mesh uploads the (shared) mesh cache performed so far.
    Q_PROPERTY(qulonglong gpuMeshUploads READ gpuMeshUploads NOTIFY gpuStatsChanged)
    /// Number of MVX views (SceneWindows with an engine) sharing this item's Vulkan device.
    Q_PROPERTY(int gpuDeviceViews READ gpuDeviceViews NOTIFY gpuStatsChanged)
    /// The mvx::TransparencyMode the last frame used (0 sorted, 1 weighted blended, 2 depth peeling, 3 A-buffer):
    /// the session's mode, or 0 when the view or the device cannot support it.
    Q_PROPERTY(int effectiveTransparency READ effectiveTransparency NOTIFY gpuStatsChanged)
    /// A-buffer statistics (Engine::aBufferStats(), a frame or more late; 0 when the A-buffer is not used): fragments
    /// appended in a frame, the pool's capacity, fragments that did not fit, pixels with more fragments than the
    /// resolve sorts, and the GPU memory of the lists.
    Q_PROPERTY(qulonglong aBufferFragments READ aBufferFragments NOTIFY gpuStatsChanged)
    Q_PROPERTY(qulonglong aBufferCapacity READ aBufferCapacity NOTIFY gpuStatsChanged)
    Q_PROPERTY(qulonglong aBufferDroppedFragments READ aBufferDroppedFragments NOTIFY gpuStatsChanged)
    Q_PROPERTY(qulonglong aBufferTruncatedPixels READ aBufferTruncatedPixels NOTIFY gpuStatsChanged)
    Q_PROPERTY(qulonglong aBufferBytes READ aBufferBytes NOTIFY gpuStatsChanged)
public:
    /// The bits of mvx::PickTargets.
    enum Target {
        PickMeshes = 1,
        PickCsg = 2,
        PickVolumes = 4,
        PickAnnotations = 8,
        PickCustom = 16,
        PickSegmentation = 32,
        PickEverything = 63
    };
    Q_ENUM(Target)

    explicit SceneWindow(QQuickItem* parent = nullptr);
    ~SceneWindow() override;

    [[nodiscard]] Session* session() const noexcept { return m_session; }
    void setSession(Session* session);
    [[nodiscard]] bool isInteractive() const noexcept { return m_interactive; }
    void setInteractive(bool interactive);
    [[nodiscard]] QString error() const { return m_error; }
    [[nodiscard]] QString sceneError() const { return m_sceneError; }
    [[nodiscard]] int framesRendered() const noexcept { return m_frames; }
    [[nodiscard]] qulonglong gpuMemoryBytes() const noexcept { return m_gpu.memoryBytes; }
    [[nodiscard]] qulonglong gpuMeshBytes() const noexcept { return m_gpu.meshBytes; }
    [[nodiscard]] qulonglong gpuMeshUploads() const noexcept { return m_gpu.meshUploads; }
    [[nodiscard]] int gpuDeviceViews() const noexcept { return m_gpu.deviceViews; }
    [[nodiscard]] int effectiveTransparency() const noexcept { return m_gpu.transparency; }
    [[nodiscard]] qulonglong aBufferFragments() const noexcept { return m_gpu.aBufferFragments; }
    [[nodiscard]] qulonglong aBufferCapacity() const noexcept { return m_gpu.aBufferCapacity; }
    [[nodiscard]] qulonglong aBufferDroppedFragments() const noexcept { return m_gpu.aBufferDropped; }
    [[nodiscard]] qulonglong aBufferTruncatedPixels() const noexcept { return m_gpu.aBufferTruncated; }
    [[nodiscard]] qulonglong aBufferBytes() const noexcept { return m_gpu.aBufferBytes; }

    /// GPU pick at item coordinates (top-left origin). Returns a request id; the answer arrives
    /// asynchronously, on a later frame, as `picked` with the same id. Nothing is ray cast on the CPU:
    /// the render thread rasterizes the scene through the clicked pixel and reads back the surface point.
    Q_INVOKABLE int pick(qreal x, qreal y);
    /// Like pick(), with up to `maxHits` results of everything in `targets` (0: the `pickTargets` property),
    /// reported as `pickFinished` (QML) and `pickCompleted` (C++).
    Q_INVOKABLE int pickDetailed(qreal x, qreal y, int maxHits = 1, int targets = 0);
    /// Drops a request: no signal is emitted for it. False when it is not outstanding.
    Q_INVOKABLE bool cancelPick(int requestId);
    /// Counters of this view's picking (submitted, completed, pending, gpuMilliseconds ...), as of the last frame.
    Q_INVOKABLE QVariantMap pickingStatistics() const { return m_pickStats; }

    [[nodiscard]] bool hoverPicking() const noexcept { return m_hoverPicking; }
    void setHoverPicking(bool on);
    [[nodiscard]] int pickTargets() const noexcept { return m_pickTargets; }
    void setPickTargets(int targets);

signals:
    void sessionChanged();
    void interactiveChanged();
    void errorChanged();
    void sceneErrorChanged();
    void framesRenderedChanged();
    void gpuStatsChanged();
    /// A click (press and release within a few pixels): item coordinates and the Qt::MouseButton.
    void clicked(qreal x, qreal y, int button);
    /// Result of pick(): `hit` is false when no mesh is under the pixel. `point` is the world-space
    /// surface position and `entityId` matches `MeshView.entityId`.
    void picked(int requestId, bool hit, const QVector3D& point, uint entityId);
    /// Emitted just before `picked` for a hit, with what a CSG pick adds: `surface` is an mvx::PickSurface value
    /// (0 mesh, 1 CSG base, 2 CSG cut face, 3 CSG paint interior), `toolId` the entity id of the CSG tool (compare with `MeshView.entityId`; a null id when no tool is involved) and
    /// `normal` the world-space outward normal of the result solid (valid when `hasNormal`; CSG hits only).
    /// For CSG hits `entityId` of `picked` is the base entity.
    void pickedSurface(int requestId, int surface, uint toolId, const QVector3D& normal, bool hasNormal);
    /// Result of pickDetailed(): the hits, nearest first, each a map with `entityId`, `surface` (mvx::PickSurface),
    /// `position`, `distance`, `normal`/`hasNormal` and, by kind, `primitiveId`, `vertexId`, `barycentric`,
    /// `localPosition`; `patientPosition`, `voxel`, `voxelIndex`, `storedValue`, `value`; `toolId`,
    /// `surfaceClass`; `part`, `element`, `screenDistance`; for segmentation hits `labelId`, `labelName`,
    /// `labelColor`, `labelOpacity`, `patientPosition`, `voxel`, `voxelIndex`, `previousLabelId`, `revision` and, where
    /// the segmented image is known, `value` (HU) and `sourceVoxelIndex`. A volume hit carries `labelId` and
    /// `labelName` when the view asks for annotated volume hits (see SegmentationView).
    void pickFinished(int requestId, const QVariantList& hits);
    /// The same for C++, with the complete typed result.
    void pickCompleted(int requestId, const mvx::PickResult& result);
    /// What is under the mouse (hoverPicking), in the format of pickFinished.
    void hovered(int requestId, const QVariantList& hits);
    void hoverPickingChanged();
    void pickTargetsChanged();

protected:
    /// Hooks for views that show something other than the session's camera and every layer. Both are called while
    /// the GUI thread is blocked. `camera` and `layerMask` are preset with those defaults.
    virtual void configureView(Entity& camera, std::uint32_t& layerMask) const;
    /// Adjusts the options of this view's picks (for example PickQuery::segmentation).
    virtual void configurePick(PickQuery& query) const;

    QQuickRhiItemRenderer* createRenderer() override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void hoverMoveEvent(QHoverEvent* event) override;

private:
    friend class SceneWindowRenderer;
    struct GpuStats {
        qulonglong memoryBytes = 0, meshBytes = 0, meshUploads = 0;
        int deviceViews = 0;
        int transparency = 0;
        qulonglong aBufferFragments = 0, aBufferCapacity = 0, aBufferDropped = 0, aBufferTruncated = 0, aBufferBytes = 0;
        friend bool operator==(const GpuStats&, const GpuStats&) = default;
    };
    void reportRenderState(const QString& error, const QString& sceneError, int frames, const GpuStats& gpu); // GUI thread (queued from the renderer)
    GpuStats m_gpu;
    struct PickRequest {
        enum class Kind { Legacy, Detailed, Hover };
        int id;
        QPointF pos; ///< item coordinates
        Kind kind = Kind::Legacy;
        int targets = PickEverything;
        int maxHits = 1;
    };
    /// Where the render thread sends answers: cleared when the item dies.
    struct PickRelay {
        std::mutex mutex;
        SceneWindow* target = nullptr;
    };
    void queuePick(const PickRequest& request);
    void hoverAt(const QPointF& pos);
    void deliverPick(int id, PickRequest::Kind kind, const mvx::PickResult& result); // GUI thread
    std::shared_ptr<PickRelay> m_relay;
    QSet<int> m_outstanding;
    QVariantMap m_pickStats;
    bool m_hoverPicking = false;
    int m_pickTargets = PickEverything;
    std::vector<PickRequest> takePickRequests() { return std::exchange(m_pickRequests, {}); } // render thread, in synchronize()
    std::vector<PickRequest> m_pickRequests;
    int m_nextPickId = 1;

    QPointer<Session> m_session;
    QMetaObject::Connection m_changedConnection;
    bool m_interactive = true;
    QString m_error, m_sceneError;
    int m_frames = 0;
    QPointF m_lastPos, m_pressPos;
    bool m_dragged = false;
};

} // namespace mvx::qtquick

Q_DECLARE_METATYPE(mvx::PickResult)
