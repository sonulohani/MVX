// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <memory>

#include <QObject>
#include <QPointer>
#include <QStringList>

#include <mvx/imaging/VolumeLibrary.hpp>
#include <mvx/qtquick/Session.hpp>
#include <mvx/scene/Entity.hpp>

/// Application glue of the transparency viewer: the parts of the scene QML cannot declare (a synthetic CT volume
/// and a line box around it) and the translucency settings of the session's engine. The translucent meshes and
/// the CSG solid are declared in QML as MeshViews.
class SceneController : public QObject {
    Q_OBJECT
    Q_PROPERTY(mvx::qtquick::Session* session READ session WRITE setSession NOTIFY sessionChanged)
    /// 0 sorted, 1 weighted blended, 2 depth peeling, 3 A-buffer (the values of mvx::TransparencyMode).
    Q_PROPERTY(int mode READ mode WRITE setMode NOTIFY settingsChanged)
    Q_PROPERTY(int peelLayers READ peelLayers WRITE setPeelLayers NOTIFY settingsChanged)
    /// A-buffer pool size: average fragments per pixel (RenderConfig::aBufferNodesPerPixel).
    Q_PROPERTY(int aBufferNodes READ aBufferNodes WRITE setABufferNodes NOTIFY settingsChanged)
    Q_PROPERTY(bool volumeVisible READ volumeVisible WRITE setVolumeVisible NOTIFY settingsChanged)
    Q_PROPERTY(double volumeOpacity READ volumeOpacity WRITE setVolumeOpacity NOTIFY settingsChanged)
    Q_PROPERTY(QStringList modeNames READ modeNames CONSTANT)
public:
    explicit SceneController(QObject* parent = nullptr);

    [[nodiscard]] mvx::qtquick::Session* session() const { return m_session; }
    void setSession(mvx::qtquick::Session* session);
    [[nodiscard]] int mode() const { return m_mode; }
    void setMode(int mode);
    [[nodiscard]] int peelLayers() const { return m_layers; }
    void setPeelLayers(int layers);
    [[nodiscard]] int aBufferNodes() const { return m_nodes; }
    void setABufferNodes(int nodes);
    [[nodiscard]] bool volumeVisible() const { return m_visible; }
    void setVolumeVisible(bool visible);
    [[nodiscard]] double volumeOpacity() const { return m_opacity; }
    void setVolumeOpacity(double opacity);
    [[nodiscard]] QStringList modeNames() const;

signals:
    void sessionChanged();
    void settingsChanged();

private:
    void populate();
    void applyConfig();
    void applyVolume();

    QPointer<mvx::qtquick::Session> m_session;
    std::shared_ptr<mvx::VolumeLibrary> m_library;
    mvx::VolumeHandle m_handle;
    mvx::Entity m_volume, m_outline;
    int m_mode = 0, m_layers = 4, m_nodes = 8;
    bool m_visible = true;
    double m_opacity = 1.0;
};
