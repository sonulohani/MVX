// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/qtquick/SceneWindow.hpp>

#include <QMouseEvent>
#include <QWheelEvent>
#include <QtQuick/QQuickWindow>
#include <rhi/qrhi.h>

#include <cmath>

#include <mvx/graphics/OffscreenTarget.hpp>
#include <mvx/qtquick/OrbitCameraController.hpp>
#include <mvx/csg/CsgRenderer.hpp>
#include <mvx/rendering/MeshRenderer.hpp>

namespace mvx::qtquick {

// Lives on the render thread. Its engine and GPU objects are created and
// destroyed there; the item (GUI thread) is only read inside synchronize().
class SceneWindowRenderer final : public QQuickRhiItemRenderer {
public:
    explicit SceneWindowRenderer(QPointer<SceneWindow> owner) : m_owner(std::move(owner)) {}

    ~SceneWindowRenderer() override
    {
        // Targets wrap a Qt-owned texture: drop them before the engine's context.
        m_target.reset();
        m_engine.reset();
    }

protected:
    void initialize(QRhiCommandBuffer*) override
    {
        // Called on first use and whenever Qt recreates the item's texture.
        m_target.reset();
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
        if (!m_engine)
            ensureEngine();
        if (m_engine)
            m_snapshot = m_engine->extract(m_session->scene()); // GUI thread is blocked here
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
        for (const auto& r : view->takePickRequests())
            m_pickRequests.push_back({r.id, r.pos});
        m_pixelRatio = view->window() ? view->window()->effectiveDevicePixelRatio() : 1.0;
        publish();
    }

    void render(QRhiCommandBuffer* cb) override
    {
        if (!m_engine || !m_snapshot)
            return;
        if (!m_target)
            ensureTarget();
        if (!m_target)
            return;
        RenderTargetInfo info = RenderTargetInfo::fromOffscreen(*m_target);
        auto result = m_engine->renderHosted(m_snapshot, m_camera, info, cb);
        if (result) {
            ++m_frames;
            if (result.value().redrawRequested) // streaming work in flight: keep frames coming until it settles
                QMetaObject::invokeMethod(m_owner.data(), [owner = m_owner] { if (owner) owner->update(); },
                                          Qt::QueuedConnection);
        } else if (m_error.isEmpty()) {
            m_error = QString::fromStdString(result.error().message);
            m_dirty = true;
        }
        recordPicks(cb, info);
        // Qt Quick composites the item's texture next. Tell the item (queued, so it
        // is safe from the render thread) how we are doing.
        publish();
    }

private:
    // GPU picks requested by the item: one is recorded per frame (the picker's 1x1 target and uniform
    // buffers are shared, so two picks in one frame would overwrite each other), the rest wait for the
    // next frame. A recorded pick is answered when its readback lands, which needs one more frame.
    void recordPicks(QRhiCommandBuffer* cb, const RenderTargetInfo& info)
    {
        if (!m_pickRequests.empty()) {
            const PickRequest req = m_pickRequests.front();
            m_pickRequests.erase(m_pickRequests.begin());
            PickOptions opt;
            opt.viewport = QSize(info.size.width(), info.size.height());
            opt.pixel = QPoint(static_cast<int>(std::floor(req.pos.x() * m_pixelRatio)),
                               static_cast<int>(std::floor(req.pos.y() * m_pixelRatio)));
            auto answer = [inFlight = m_pickInFlight, owner = m_owner, id = req.id](std::optional<PickHit> hit) {
                *inFlight = std::max(0, *inFlight - 1); // shared: this callback can outlive the renderer
                QMetaObject::invokeMethod(
                    owner.data(),
                    [owner, id, hit] {
                        if (owner) {
                            const QVector3D p = hit ? QVector3D(float(hit->position.x), float(hit->position.y),
                                                                float(hit->position.z))
                                                    : QVector3D();
                            emit owner->picked(id, hit.has_value(), p, hit ? hit->entity.id : 0u);
                        }
                    },
                    Qt::QueuedConnection);
            };
            ++*m_pickInFlight;
            auto r = m_engine->pickHosted(m_snapshot, m_camera, opt, cb, answer);
            if (!r) {
                qWarning().noquote() << "MVX: pick failed:" << QString::fromStdString(r.error().message);
                answer(std::nullopt);
            }
        }
        if (!m_pickRequests.empty() || *m_pickInFlight > 0) // keep frames coming until every pick is answered
            QMetaObject::invokeMethod(m_owner.data(), [owner = m_owner] { if (owner) owner->update(); },
                                      Qt::QueuedConnection);
    }

    void ensureEngine()
    {
        if (m_engine || !m_session || !m_engineError.isEmpty())
            return;
        EngineBuilder builder;
        builder.setConfig(m_session->engineConfig());
        builder.setMeshProvider(m_session->meshLibrary());
        builder.useExternalContext(rhi());
        builder.addRenderer<MeshRenderer>(); // built in; the setup callback must not add it again
        // GPU CSG (CSGVisualizer / MeshView.csgRole): costs nothing while the scene has no CSG operands.
        builder.addSceneExtractor(csgSceneExtractor(m_session->meshLibrary()));
        builder.addRenderer<CsgRenderer>();
        builder.setRenderGraph(makeCsgRenderGraph());
        if (const auto setup = m_session->engineSetup())
            setup(builder);
        auto engine = builder.build();
        if (!engine) {
            m_engineError = QString::fromStdString(engine.error().message);
            m_error = m_engineError;
            m_dirty = true;
            return;
        }
        m_engine = std::move(engine).value();
    }

    void ensureTarget()
    {
        if (!m_engine || m_target)
            return;
        auto target = OffscreenTarget::wrap(m_engine->graphics(), colorTexture(), m_engine->config().rendering.sampleCount);
        if (!target) {
            m_error = QString::fromStdString(target.error().message);
            m_dirty = true;
            return;
        }
        m_target = std::move(target).value();
    }

    void publish()
    {
        if (!m_dirty && m_frames == m_publishedFrames)
            return;
        m_dirty = false;
        m_publishedFrames = m_frames;
        QMetaObject::invokeMethod(
            m_owner.data(), [owner = m_owner, error = m_error, sceneError = m_sceneError, frames = m_frames] {
                if (owner)
                    owner->reportRenderState(error, sceneError, frames);
            },
            Qt::QueuedConnection);
    }

    using PickRequest = SceneWindow::PickRequest;
    std::vector<PickRequest> m_pickRequests;
    qreal m_pixelRatio = 1.0;
    std::shared_ptr<int> m_pickInFlight = std::make_shared<int>(0);
    QPointer<SceneWindow> m_owner;
    QPointer<Session> m_session;
    Entity m_camera;
    std::unique_ptr<Engine> m_engine;
    std::unique_ptr<OffscreenTarget> m_target;
    std::shared_ptr<const SceneRenderData> m_snapshot;
    QString m_error, m_engineError, m_sceneError;
    bool m_dirty = false;
    int m_frames = 0, m_publishedFrames = 0;
};

SceneWindow::SceneWindow(QQuickItem* parent) : QQuickRhiItem(parent)
{
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
}

SceneWindow::~SceneWindow() = default;

QQuickRhiItemRenderer* SceneWindow::createRenderer()
{
    return new SceneWindowRenderer(QPointer<SceneWindow>(this));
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
    m_pickRequests.push_back({id, QPointF(x, y)});
    update();
    return id;
}

void SceneWindow::setInteractive(bool interactive)
{
    if (interactive == m_interactive)
        return;
    m_interactive = interactive;
    emit interactiveChanged();
}

void SceneWindow::reportRenderState(const QString& error, const QString& sceneError, int frames)
{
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
