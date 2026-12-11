// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <QPointer>
#include <QtQuick/QQuickRhiItem>

#include <mvx/qtquick/Export.hpp>
#include <mvx/qtquick/Session.hpp>

namespace mvx::qtquick {

/// A Qt Quick item that shows a `Session`'s scene through the camera of
/// `session.orbit`. It renders into the item's own texture using the scene
/// graph's QRhi (borrowed, Vulkan only) and a host-managed frame.
///
/// Mouse input: left drag orbits, right drag pans, wheel zooms (disable with
/// `interactive: false` to drive `session.orbit` yourself).
class MVX_QTQUICK_EXPORT SceneWindow : public QQuickRhiItem {
    Q_OBJECT
    Q_PROPERTY(mvx::qtquick::Session* session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(bool interactive READ isInteractive WRITE setInteractive NOTIFY interactiveChanged)
    /// Empty while healthy; otherwise why rendering is unavailable (for example a non-Vulkan backend).
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    /// Problems the scene update dropped data for (for example invalid CSG tools), one per line; empty when none.
    /// The same messages are logged. Rendering continues without the dropped operands.
    Q_PROPERTY(QString sceneError READ sceneError NOTIFY sceneErrorChanged)
    Q_PROPERTY(int framesRendered READ framesRendered NOTIFY framesRenderedChanged)
public:
    explicit SceneWindow(QQuickItem* parent = nullptr);
    ~SceneWindow() override;

    [[nodiscard]] Session* session() const noexcept { return m_session; }
    void setSession(Session* session);
    [[nodiscard]] bool isInteractive() const noexcept { return m_interactive; }
    void setInteractive(bool interactive);
    [[nodiscard]] QString error() const { return m_error; }
    [[nodiscard]] QString sceneError() const { return m_sceneError; }
    [[nodiscard]] int framesRendered() const noexcept { return m_frames; }

signals:
    void sessionChanged();
    void interactiveChanged();
    void errorChanged();
    void sceneErrorChanged();
    void framesRenderedChanged();

protected:
    QQuickRhiItemRenderer* createRenderer() override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    friend class SceneWindowRenderer;
    void reportRenderState(const QString& error, const QString& sceneError, int frames); // GUI thread (queued from the renderer)

    QPointer<Session> m_session;
    QMetaObject::Connection m_changedConnection;
    bool m_interactive = true;
    QString m_error, m_sceneError;
    int m_frames = 0;
    QPointF m_lastPos;
};

} // namespace mvx::qtquick
