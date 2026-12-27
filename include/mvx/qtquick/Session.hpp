// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include <QObject>

#include <mvx/engine/EngineBuilder.hpp>
#include <mvx/geometry/MeshProvider.hpp>
#include <mvx/qtquick/Export.hpp>
#include <mvx/scene/Scene.hpp>

namespace mvx::qtquick {

class OrbitCameraController;

/// The application-side half of a Qt Quick scene: it owns the `mvx::Scene`, a
/// shared `MeshLibrary` and the camera entity. Several `SceneWindow`s can show
/// the same session; each one builds its own `Engine` over the window's Vulkan device.
///
/// Thread affinity: a Session and its Scene belong to the GUI thread. The
/// render thread reads the scene only inside `SceneWindow`'s synchronize step,
/// while the GUI thread is blocked (see docs/qtquick_integration.md).
class MVX_QTQUICK_EXPORT Session : public QObject {
    Q_OBJECT
    Q_PROPERTY(mvx::qtquick::OrbitCameraController* orbit READ orbit CONSTANT)
public:
    /// Called on the render thread for every engine a view builds; use it to
    /// add renderers, extractors or a render graph. `MeshRenderer` is always
    /// registered already.
    using EngineSetup = std::function<void(EngineBuilder&)>;

    explicit Session(QObject* parent = nullptr);
    ~Session() override;

    [[nodiscard]] Scene& scene() noexcept { return m_scene; }
    [[nodiscard]] const Scene& scene() const noexcept { return m_scene; }
    [[nodiscard]] std::shared_ptr<MeshLibrary> meshLibrary() const noexcept { return m_meshes; }
    [[nodiscard]] Entity camera() const noexcept { return m_camera; }
    [[nodiscard]] OrbitCameraController* orbit() const noexcept { return m_orbit; }

    [[nodiscard]] CameraComponent cameraComponent() const noexcept { return m_cameraComponent; }
    void setCameraComponent(const CameraComponent& camera);

    /// Configuration applied to every engine built for this session. Set both
    /// before the first view is shown; later changes apply to new engines only, except
    /// `rendering.transparency`, `rendering.depthPeelLayers` and `rendering.aBufferNodesPerPixel`, which running views pick up
    /// at their next frame (see Engine::setTransparency).
    void setEngineConfig(EngineConfig config);
    [[nodiscard]] EngineConfig engineConfig() const;
    void setEngineSetup(EngineSetup setup);
    [[nodiscard]] EngineSetup engineSetup() const;
    /// Like setEngineSetup(), but adds to what is there: components (for example LabelVolume) register their
    /// renderers this way without replacing the application's setup. Extensions run after it.
    void addEngineExtension(EngineSetup extension);
    [[nodiscard]] std::vector<EngineSetup> engineExtensions() const;

    /// Call after mutating the scene so every view re-renders.
    void notifyChanged();

signals:
    void changed();

private:
    Scene m_scene;
    std::shared_ptr<MeshLibrary> m_meshes;
    Entity m_camera;
    CameraComponent m_cameraComponent;
    OrbitCameraController* m_orbit = nullptr;

    mutable std::mutex m_mutex; // guards the two render-thread-visible settings below
    EngineConfig m_engineConfig;
    EngineSetup m_engineSetup;
    std::vector<EngineSetup> m_engineExtensions;
};

} // namespace mvx::qtquick
