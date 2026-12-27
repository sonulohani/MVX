// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/qtquick/SceneWindow.hpp>

#include <mvx/annotation/Annotation.hpp>

#include <QMouseEvent>
#include <QWheelEvent>
#include <QtQuick/QQuickWindow>
#include <QtGui/QVulkanInstance>
#include <rhi/qrhi.h>
#include <rhi/qrhi_platform.h>

#include <cmath>
#include <cstdint>

#include <mvx/graphics/OffscreenTarget.hpp>
#include <mvx/graphics/rhi/Native.hpp>
#include <mvx/qtquick/OrbitCameraController.hpp>
#include <mvx/csg/CsgRenderer.hpp>
#include <QColor>

#include <mvx/picking/PickingSystem.hpp>
#include <mvx/rendering/MeshRenderer.hpp>

namespace mvx::qtquick {

namespace {

QVector3D vec(const Vec3& v) { return {float(v.x), float(v.y), float(v.z)}; }

QVariantMap toMap(const PickHit& h)
{
    QVariantMap m{{"entityId", h.entity.id}, {"surface", int(h.surface)}, {"position", vec(h.position)},
                  {"distance", h.distance},  {"hasNormal", h.hasNormal},  {"normal", vec(h.normal)},
                  {"toolId", h.tool.id},     {"screenDistance", h.screenDistance}};
    if (const auto* d = h.as<MeshPickDetail>()) {
        m.insert("primitiveId", d->primitive);
        m.insert("vertexId", d->vertex);
        m.insert("barycentric", vec(d->barycentric));
        m.insert("localPosition", vec(d->localPosition));
    } else if (const auto* d = h.as<VolumePickDetail>()) {
        m.insert("patientPosition", vec(d->patientPosition));
        m.insert("voxel", vec(d->voxel));
        m.insert("voxelIndex", QVariantList{d->index[0], d->index[1], d->index[2]});
        m.insert("storedValue", d->storedValue);
        m.insert("value", d->value);
        if (d->label) {
            m.insert("labelId", d->label->labelId);
            m.insert("labelName", QString::fromStdString(d->label->name));
        }
    } else if (const auto* d = h.as<SegmentationPickDetail>()) {
        m.insert("labelId", d->labelId);
        m.insert("previousLabelId", d->previousLabelId);
        m.insert("labelName", QString::fromStdString(d->name));
        m.insert("labelColor", QColor::fromRgbF(d->color.x, d->color.y, d->color.z));
        m.insert("labelOpacity", d->opacity);
        m.insert("patientPosition", vec(d->patientPosition));
        m.insert("voxel", vec(d->voxel));
        m.insert("voxelIndex", QVariantList{d->voxelIndex[0], d->voxelIndex[1], d->voxelIndex[2]});
        m.insert("revision", qulonglong(d->revision));
        if (d->sourceImageValue)
            m.insert("value", *d->sourceImageValue);
        if (d->sourceVoxelIndex)
            m.insert("sourceVoxelIndex",
                     QVariantList{(*d->sourceVoxelIndex)[0], (*d->sourceVoxelIndex)[1], (*d->sourceVoxelIndex)[2]});
    } else if (const auto* d = h.as<CsgPickDetail>()) {
        m.insert("surfaceClass", int(d->surfaceClass));
    } else if (const auto* d = h.as<AnnotationPickDetail>()) {
        m.insert("part", int(d->part));
        m.insert("element", d->element);
    } else if (const auto* d = h.as<CustomPickDetail>()) {
        m.insert("element", qulonglong(d->element));
    }
    return m;
}

} // namespace

// Lives on the render thread. Its engine and GPU objects are created and
// destroyed there; the item (GUI thread) is only read inside synchronize().
class SceneWindowRenderer final : public QQuickRhiItemRenderer {
public:
    SceneWindowRenderer(QPointer<SceneWindow> owner, std::shared_ptr<SceneWindow::PickRelay> relay)
        : m_relay(std::move(relay)), m_owner(std::move(owner))
    {
    }

    ~SceneWindowRenderer() override
    {
        // Targets wrap a Qt-owned texture: drop them before the engine's context.
        m_target.reset();
        m_wrapped.reset();
        m_picking.reset(); // before the engine it records with
        m_engine.reset();
    }

protected:
    void initialize(QRhiCommandBuffer*) override
    {
        // Called on first use and whenever Qt recreates the item's texture.
        m_target.reset();
        m_wrapped.reset();
        if (!m_session)
            return; // retried from render() once a session exists
        ensureEngine();
        ensureTarget();
    }

    void synchronize(QQuickRhiItem* item) override
    {
        auto* view = static_cast<SceneWindow*>(item);
        m_session = view->session();
        if (!m_session) {
            m_snapshot.reset();
            return;
        }
        m_camera = m_session->camera();
        m_layerMask = 0xFFFFFFFFu;
        view->configureView(m_camera, m_layerMask);
        m_query = PickQuery{};
        view->configurePick(m_query);
        if (!m_engine)
            ensureEngine();
        if (m_engine) {
            // The session's translucency settings can change while the view lives (Engine::setTransparency).
            const RenderConfig& wanted = m_session->engineConfig().rendering;
            m_engine->setTransparency(wanted.transparency, wanted.depthPeelLayers, wanted.aBufferNodesPerPixel);
            m_snapshot = m_engine->extract(m_session->scene()); // GUI thread is blocked here
        }
        QString sceneError;
        if (m_snapshot) {
            for (const std::string& d : m_snapshot->diagnostics)
                sceneError += (sceneError.isEmpty() ? "" : "\n") + QString::fromStdString(d);
        }
        if (sceneError != m_sceneError) {
            m_sceneError = sceneError;
            if (!sceneError.isEmpty())
                qWarning().noquote() << "MVX:" << sceneError;
            m_dirty = true;
        }
        for (const auto& r : view->takePickRequests()) {
            // only the newest hover position is worth a pick
            if (r.kind == PickRequest::Kind::Hover)
                std::erase_if(m_pickRequests, [](const PickRequest& p) { return p.kind == PickRequest::Kind::Hover; });
            m_pickRequests.push_back(r);
        }
        if (m_picking) {
            const PickingStats s = m_picking->stats(); // the GUI thread is blocked here
            view->m_pickStats = QVariantMap{{"submitted", qulonglong(s.submitted)}, {"completed", qulonglong(s.completed)},
                                            {"cancelled", qulonglong(s.cancelled)}, {"superseded", qulonglong(s.superseded)},
                                            {"failed", qulonglong(s.failed)},       {"pending", qulonglong(s.pending)},
                                            {"inFlight", qulonglong(s.inFlight)},
                                            {"gpuMilliseconds", s.lastGpuMilliseconds},
                                            {"latencyMilliseconds", s.lastLatencyMilliseconds},
                                            {"memoryBytes", qulonglong(s.memoryBytes)}};
        }
        m_pixelRatio = view->window() ? view->window()->effectiveDevicePixelRatio() : 1.0;
        if (view->window() && view->window()->vulkanInstance())
            m_vkInstance = view->window()->vulkanInstance()->vkInstance();
        publish();
    }

    void render(QRhiCommandBuffer* qcb) override
    {
        if (!m_engine || !m_snapshot)
            return;
        if (!m_target || colorImage() != m_wrappedImage) {
            m_target.reset();
            m_wrapped.reset();
            ensureTarget();
        }
        if (!m_target)
            return;

        // Everything MVX records goes between beginExternal/endExternal: QRhi records nothing in
        // between and assumes nothing about the bound state afterwards.
        qcb->beginExternal();
        const auto* cbHandles = static_cast<const QRhiVulkanCommandBufferNativeHandles*>(qcb->nativeHandles());
        GraphicsContext& ctx = m_engine->graphics();
        auto hosted = ctx.beginHostedFrame(cbHandles ? static_cast<void*>(cbHandles->commandBuffer) : nullptr);
        if (!hosted) {
            qcb->endExternal();
            reportError(QString::fromStdString(hosted.error().message));
            return;
        }
        rhi::CommandBuffer* cb = hosted.value();

        // QRhi tracks the image's layout; tell MVX where it really is before recording.
        m_wrapped->setNativeLayout(colorTexture()->nativeTexture().layout);

        RenderTargetInfo info = RenderTargetInfo::fromOffscreen(*m_target);
        RenderOptions options;
        options.layerMask = m_layerMask;
        auto result = m_engine->renderHosted(m_snapshot, m_camera, info, cb, options);
        if (result) {
            ++m_frames;
            if (result.value().redrawRequested) // streaming work in flight: keep frames coming until it settles
                QMetaObject::invokeMethod(m_owner.data(), [owner = m_owner] { if (owner) owner->update(); },
                                          Qt::QueuedConnection);
        } else {
            reportError(QString::fromStdString(result.error().message));
        }
        recordPicks(cb, info);
        // Qt Quick samples the texture next: leave it in the layout QRhi will see, with the colour
        // writes made visible to fragment shaders.
        rhi::transitionForSampling(*cb, *m_wrapped);
        (void)ctx.endHostedFrame();
        qcb->endExternal();
        colorTexture()->setNativeLayout(m_wrapped->nativeTexture().layout);
        // Qt Quick composites the item's texture next. Tell the item (queued, so it
        // is safe from the render thread) how we are doing.
        publish();
    }

private:
    // GPU picks requested by the item are recorded into this frame; the answers arrive with later frames.
    void recordPicks(rhi::CommandBuffer* cb, const RenderTargetInfo& info)
    {
        if (!m_picking)
            return;
        for (const PickRequest& req : std::exchange(m_pickRequests, {})) {
            mvx::PickRequest pick;
            pick.snapshot = m_snapshot;
            pick.camera = m_camera;
            pick.options.viewport = info.size;
            pick.options.pixel = Point(static_cast<int>(std::floor(req.pos.x() * m_pixelRatio)),
                                       static_cast<int>(std::floor(req.pos.y() * m_pixelRatio)));
            // pick() keeps its meaning: surfaces only
            pick.options.query = PickQuery::forTargets(
                req.kind == PickRequest::Kind::Legacy ? mvx::PickTargets::Geometry
                                                      : static_cast<mvx::PickTargets>(req.targets));
            pick.options.query.maxHits = static_cast<std::uint32_t>(std::max(req.maxHits, 1));
            pick.options.query.segmentation = m_query.segmentation;
            pick.options.layerMask = m_layerMask;
            pick.coalesceKey = req.kind == PickRequest::Kind::Hover ? 1 : 0;
            auto answer = [relay = m_relay, id = req.id, kind = req.kind](const PickResult& result) {
                if (result.status != PickStatus::Completed && result.status != PickStatus::Failed)
                    return;
                std::lock_guard lock(relay->mutex); // the item cannot die while the call is posted
                if (SceneWindow* target = relay->target)
                    QMetaObject::invokeMethod(
                        target, [target, id, kind, result] { target->deliverPick(id, kind, result); },
                        Qt::QueuedConnection);
            };
            if (auto queued = m_picking->request(std::move(pick), answer); !queued) {
                qWarning().noquote() << "MVX: pick failed:" << QString::fromStdString(queued.error().message);
                PickResult failed;
                failed.status = PickStatus::Failed;
                failed.error = queued.error().message;
                answer(failed);
            }
        }
        m_picking->record(cb);
        if (m_picking->busy()) // keep frames coming until every pick is answered
            QMetaObject::invokeMethod(m_owner.data(), [owner = m_owner] { if (owner) owner->update(); },
                                      Qt::QueuedConnection);
    }

    void ensureEngine()
    {
        if (m_engine || !m_session || !m_engineError.isEmpty() || !rhi())
            return;
        if (rhi()->backend() != QRhi::Vulkan) {
            failEngine(QStringLiteral("MVX needs the Vulkan backend of Qt Quick (set QSG_RHI_BACKEND=vulkan)"));
            return;
        }
        const auto* vk = static_cast<const QRhiVulkanNativeHandles*>(rhi()->nativeHandles());
        if (!vk || !vk->dev) {
            failEngine(QStringLiteral("could not query the Vulkan handles of the scene graph"));
            return;
        }
        VkInstance instance = vk->inst ? vk->inst->vkInstance() : m_vkInstance;
        if (!instance) {
            failEngine(QStringLiteral("the window has no QVulkanInstance"));
            return;
        }
        rhi::NativeDeviceHandles handles;
        handles.instance = instance;
        handles.physicalDevice = vk->physDev;
        handles.device = vk->dev;
        handles.queueFamilyIndex = vk->gfxQueueFamilyIdx;
        handles.queue = vk->gfxQueue;
        EngineBuilder builder;
        builder.setConfig(m_session->engineConfig());
        builder.setMeshProvider(m_session->meshLibrary());
        builder.useExternalContext(handles);
        builder.addRenderer<MeshRenderer>(); // built in; the setup callback must not add it again
        // GPU CSG (CSGVisualizer / MeshView.csgRole): costs nothing while the scene has no CSG operands.
        builder.addSceneExtractor(csgSceneExtractor(m_session->meshLibrary()));
        builder.addRenderer<CsgRenderer>();
        builder.setRenderGraph(makeCsgRenderGraph());
        addAnnotations(builder);   // the visualization primitives (PointView, LineView ... TransformGizmo)
        if (const auto setup = m_session->engineSetup())
            setup(builder);
        for (const auto& extension : m_session->engineExtensions())
            extension(builder);
        auto engine = builder.build();
        if (!engine) {
            failEngine(QString::fromStdString(engine.error().message));
            return;
        }
        m_engine = std::move(engine).value();
        m_picking = std::make_unique<PickingSystem>(*m_engine);
    }

    void failEngine(const QString& message)
    {
        m_engineError = message;
        reportError(message);
    }

    void reportError(const QString& message)
    {
        if (m_error.isEmpty()) {
            m_error = message;
            m_dirty = true;
        }
    }

    [[nodiscard]] std::uint64_t colorImage() const
    {
        return colorTexture() ? colorTexture()->nativeTexture().object : 0;
    }

    // Wraps Qt's colour texture (a VkImage QRhi owns) so MVX can render into it.
    void ensureTarget()
    {
        if (!m_engine || m_target || !colorTexture())
            return;
        rhi::Texture::Format format;
        switch (colorTexture()->format()) {
        case QRhiTexture::RGBA8: format = rhi::Texture::RGBA8; break;
        case QRhiTexture::BGRA8: format = rhi::Texture::BGRA8; break;
        default:
            reportError(QStringLiteral("unsupported Qt Quick texture format"));
            return;
        }
        const QSize px = colorTexture()->pixelSize();
        const QRhiTexture::NativeTexture native = colorTexture()->nativeTexture();
        std::unique_ptr<rhi::Texture> tex(m_engine->graphics().rhi()->newTexture(
            format, Size(px.width(), px.height()), 1, rhi::Texture::RenderTarget));
        if (!tex || !tex->createFrom({static_cast<std::uint64_t>(native.object), native.layout})) {
            reportError(QStringLiteral("could not wrap the Qt Quick texture"));
            return;
        }
        auto target = OffscreenTarget::wrap(m_engine->graphics(), tex.get(), m_engine->config().rendering.sampleCount);
        if (!target) {
            reportError(QString::fromStdString(target.error().message));
            return;
        }
        m_wrapped = std::move(tex);
        m_wrappedImage = native.object;
        m_target = std::move(target).value();
    }

    void publish()
    {
        if (!m_dirty && m_frames == m_publishedFrames)
            return;
        m_dirty = false;
        m_publishedFrames = m_frames;
        SceneWindow::GpuStats gpu;
        if (m_engine) {
            gpu.memoryBytes = m_engine->graphics().trackedGpuBytes();
            gpu.meshBytes = m_engine->gpuMeshes().residentBytes();
            gpu.meshUploads = m_engine->gpuMeshes().uploadCount();
            gpu.deviceViews = m_engine->graphics().sharedResources()->viewCount();
            gpu.transparency = static_cast<int>(m_engine->effectiveTransparency());
            const ABufferStats ab = m_engine->aBufferStats();
            gpu.aBufferFragments = ab.fragments;
            gpu.aBufferCapacity = ab.capacity;
            gpu.aBufferDropped = ab.droppedFragments;
            gpu.aBufferTruncated = ab.truncatedPixels;
            gpu.aBufferBytes = ab.bytes;
        }
        QMetaObject::invokeMethod(
            m_owner.data(), [owner = m_owner, error = m_error, sceneError = m_sceneError, frames = m_frames, gpu] {
                if (owner)
                    owner->reportRenderState(error, sceneError, frames, gpu);
            },
            Qt::QueuedConnection);
    }

    using PickRequest = SceneWindow::PickRequest;
    std::vector<PickRequest> m_pickRequests;
    qreal m_pixelRatio = 1.0;
    std::shared_ptr<SceneWindow::PickRelay> m_relay;
    QPointer<SceneWindow> m_owner;
    QPointer<Session> m_session;
    Entity m_camera;
    std::uint32_t m_layerMask = 0xFFFFFFFFu;
    PickQuery m_query;
    std::unique_ptr<Engine> m_engine;
    std::unique_ptr<PickingSystem> m_picking; // destroyed before the engine
    std::unique_ptr<rhi::Texture> m_wrapped; // declared before m_target: destroyed after it
    std::uint64_t m_wrappedImage = 0;
    VkInstance m_vkInstance = VK_NULL_HANDLE;
    std::unique_ptr<OffscreenTarget> m_target;
    std::shared_ptr<const SceneRenderData> m_snapshot;
    QString m_error, m_engineError, m_sceneError;
    bool m_dirty = false;
    int m_frames = 0, m_publishedFrames = 0;
};

SceneWindow::SceneWindow(QQuickItem* parent) : QQuickRhiItem(parent)
{
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
    qRegisterMetaType<mvx::PickResult>();
    m_relay = std::make_shared<PickRelay>();
    m_relay->target = this;
}

SceneWindow::~SceneWindow()
{
    std::lock_guard lock(m_relay->mutex);
    m_relay->target = nullptr;
}

void SceneWindow::configureView(Entity&, std::uint32_t&) const {}

void SceneWindow::configurePick(PickQuery&) const {}

QQuickRhiItemRenderer* SceneWindow::createRenderer()
{
    return new SceneWindowRenderer(QPointer<SceneWindow>(this), m_relay);
}

void SceneWindow::setSession(Session* session)
{
    if (session == m_session.data())
        return;
    QObject::disconnect(m_changedConnection);
    m_session = session;
    if (session)
        m_changedConnection = connect(session, &Session::changed, this, [this] { update(); });
    update();
    emit sessionChanged();
}

int SceneWindow::pick(qreal x, qreal y)
{
    const int id = m_nextPickId++;
    queuePick({id, QPointF(x, y), PickRequest::Kind::Legacy, PickCsg | PickMeshes | PickCustom, 1});
    return id;
}

int SceneWindow::pickDetailed(qreal x, qreal y, int maxHits, int targets)
{
    const int id = m_nextPickId++;
    queuePick({id, QPointF(x, y), PickRequest::Kind::Detailed, targets != 0 ? targets : m_pickTargets, maxHits});
    return id;
}

void SceneWindow::queuePick(const PickRequest& request)
{
    m_outstanding.insert(request.id);
    m_pickRequests.push_back(request);
    update();
}

bool SceneWindow::cancelPick(int requestId)
{
    if (!m_outstanding.remove(requestId))
        return false;
    std::erase_if(m_pickRequests, [requestId](const PickRequest& r) { return r.id == requestId; });
    return true;
}

void SceneWindow::setHoverPicking(bool on)
{
    if (on == m_hoverPicking)
        return;
    m_hoverPicking = on;
    setAcceptHoverEvents(on);
    emit hoverPickingChanged();
}

void SceneWindow::setPickTargets(int targets)
{
    if (targets == m_pickTargets)
        return;
    m_pickTargets = targets;
    emit pickTargetsChanged();
}

void SceneWindow::hoverAt(const QPointF& pos)
{
    for (const PickRequest& r : m_pickRequests)
        if (r.kind == PickRequest::Kind::Hover)
            m_outstanding.remove(r.id);
    std::erase_if(m_pickRequests, [](const PickRequest& r) { return r.kind == PickRequest::Kind::Hover; });
    queuePick({m_nextPickId++, pos, PickRequest::Kind::Hover, m_pickTargets, 1});
}

void SceneWindow::hoverMoveEvent(QHoverEvent* event)
{
    if (m_hoverPicking && m_session)
        hoverAt(event->position());
    event->ignore(); // items below may want it too
}

void SceneWindow::deliverPick(int id, PickRequest::Kind kind, const mvx::PickResult& result)
{
    if (!m_outstanding.remove(id))
        return; // cancelled
    if (kind == PickRequest::Kind::Legacy) {
        const PickHit* hit = result.nearest();
        if (hit)
            emit pickedSurface(id, int(hit->surface), hit->tool.id, vec(hit->normal), hit->hasNormal);
        emit picked(id, hit != nullptr, hit ? vec(hit->position) : QVector3D(), hit ? hit->entity.id : 0u);
        return;
    }
    QVariantList hits;
    for (const PickHit& h : result.hits)
        hits.append(toMap(h));
    if (kind == PickRequest::Kind::Hover) {
        emit hovered(id, hits);
        return;
    }
    emit pickFinished(id, hits);
    emit pickCompleted(id, result);
}

void SceneWindow::setInteractive(bool interactive)
{
    if (interactive == m_interactive)
        return;
    m_interactive = interactive;
    emit interactiveChanged();
}

void SceneWindow::reportRenderState(const QString& error, const QString& sceneError, int frames, const GpuStats& gpu)
{
    if (!(gpu == m_gpu)) {
        m_gpu = gpu;
        emit gpuStatsChanged();
    }
    if (sceneError != m_sceneError) {
        m_sceneError = sceneError;
        emit sceneErrorChanged();
    }
    if (error != m_error) {
        m_error = error;
        emit errorChanged();
    }
    if (frames != m_frames) {
        m_frames = frames;
        emit framesRenderedChanged();
    }
}

void SceneWindow::mousePressEvent(QMouseEvent* event)
{
    if (!m_interactive || !m_session) {
        event->ignore();
        return;
    }
    m_lastPos = m_pressPos = event->position();
    m_dragged = false;
    event->accept();
}

void SceneWindow::mouseMoveEvent(QMouseEvent* event)
{
    if (!m_interactive || !m_session) {
        event->ignore();
        return;
    }
    if (m_hoverPicking)
        hoverAt(event->position()); // dragging
    const QPointF delta = event->position() - m_lastPos;
    m_lastPos = event->position();
    if ((event->position() - m_pressPos).manhattanLength() > 4)
        m_dragged = true;
    if (event->buttons() & Qt::LeftButton)
        m_session->orbit()->orbitBy(delta.x(), delta.y());
    else if (event->buttons() & Qt::RightButton)
        m_session->orbit()->panBy(delta.x(), delta.y(), std::max(height(), 1.0));
    event->accept();
}

void SceneWindow::mouseReleaseEvent(QMouseEvent* event)
{
    if (m_interactive && m_session && !m_dragged)
        emit clicked(event->position().x(), event->position().y(), static_cast<int>(event->button()));
    event->accept();
}

void SceneWindow::wheelEvent(QWheelEvent* event)
{
    if (!m_interactive || !m_session) {
        event->ignore();
        return;
    }
    const double steps = event->angleDelta().y() / 120.0;
    m_session->orbit()->zoomBy(std::pow(0.9, steps));
    event->accept();
}

} // namespace mvx::qtquick
