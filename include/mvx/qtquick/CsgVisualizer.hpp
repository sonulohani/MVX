// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <QObject>
#include <QPointer>
#include <QtQml/QQmlParserStatus>

#include <mvx/core/Handle.hpp>
#include <mvx/qtquick/Export.hpp>
#include <mvx/qtquick/Session.hpp>

namespace mvx::qtquick {

class SceneWindow;

/// Settings of the GPU CSG preview, declared inside a `SceneWindow`:
///
///     SceneWindow { session: s; CSGVisualizer { maxLayers: 8; fragmentsPerPixel: 24 } }
///
/// The operands are `MeshView`s with a `csgRole`. The settings travel to the render thread inside the scene
/// snapshot (they are stored as a component of an entity owned by this object), so changing them re-renders
/// without any other plumbing. If several visualizers share a session the last one written wins.
class MVX_QTQUICK_EXPORT CsgVisualizer : public QObject, public QQmlParserStatus {
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    /// ALL mode: nearest `maxLayers` surfaces per base. 1..32 (values outside are clamped), default 4.
    /// At most 12 result surfaces per pixel are kept.
    Q_PROPERTY(int maxLayers READ maxLayers WRITE setMaxLayers NOTIFY maxLayersChanged)
    /// Fragment records kept per pixel. 1..64 (clamped), default 16. Lowered automatically for large views
    /// (256 MiB storage cap); see `SceneWindow::sceneError` and the log for overflow reports.
    Q_PROPERTY(int fragmentsPerPixel READ fragmentsPerPixel WRITE setFragmentsPerPixel NOTIFY fragmentsPerPixelChanged)
public:
    explicit CsgVisualizer(QObject* parent = nullptr);
    ~CsgVisualizer() override;

    [[nodiscard]] int maxLayers() const noexcept { return m_maxLayers; }
    void setMaxLayers(int layers);
    [[nodiscard]] int fragmentsPerPixel() const noexcept { return m_fragments; }
    void setFragmentsPerPixel(int fragments);

    void classBegin() override {}
    void componentComplete() override;

signals:
    void maxLayersChanged();
    void fragmentsPerPixelChanged();

private:
    void bind(SceneWindow* window);
    void attach();
    void detach();
    void write();

    QPointer<SceneWindow> m_window;
    QPointer<Session> m_session;
    Entity m_entity;
    int m_maxLayers = 4;
    int m_fragments = 16;
};

} // namespace mvx::qtquick
