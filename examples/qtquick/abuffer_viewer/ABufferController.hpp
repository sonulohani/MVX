// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <QObject>
#include <QPointer>
#include <QStringList>

#include <mvx/qtquick/Session.hpp>

/// The part of the A-buffer viewer QML cannot express: the session's engine configuration (transparency mode,
/// A-buffer pool size, MSAA sample count). The scene itself is declared in QML with MeshViews.
class ABufferController : public QObject {
    Q_OBJECT
    Q_PROPERTY(mvx::qtquick::Session* session READ session WRITE setSession NOTIFY sessionChanged)
    /// The values of mvx::TransparencyMode: 0 sorted, 1 weighted blended, 2 depth peeling, 3 A-buffer.
    Q_PROPERTY(int mode READ mode WRITE setMode NOTIFY settingsChanged)
    /// RenderConfig::aBufferNodesPerPixel: the pool holds this many fragments per pixel on average.
    Q_PROPERTY(int nodesPerPixel READ nodesPerPixel WRITE setNodesPerPixel NOTIFY settingsChanged)
    /// MSAA samples of the views; fixed at start-up (--msaa), before the first view is created.
    Q_PROPERTY(int sampleCount READ sampleCount CONSTANT)
    Q_PROPERTY(QStringList modeNames READ modeNames CONSTANT)
public:
    explicit ABufferController(QObject* parent = nullptr);

    /// Must be called before the QML is loaded: the session's engines are built with it.
    static void setStartupSampleCount(int samples);
    static void setStartupMode(int mode);

    [[nodiscard]] mvx::qtquick::Session* session() const { return m_session; }
    void setSession(mvx::qtquick::Session* session);
    [[nodiscard]] int mode() const { return m_mode; }
    void setMode(int mode);
    [[nodiscard]] int nodesPerPixel() const { return m_nodes; }
    void setNodesPerPixel(int nodes);
    [[nodiscard]] int sampleCount() const { return m_samples; }
    [[nodiscard]] QStringList modeNames() const;

signals:
    void sessionChanged();
    void settingsChanged();

private:
    void applyConfig();

    QPointer<mvx::qtquick::Session> m_session;
    int m_mode = 3, m_nodes = 16, m_samples = 1;
};
