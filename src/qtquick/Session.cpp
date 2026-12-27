// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/qtquick/Session.hpp>

#include <mvx/qtquick/OrbitCameraController.hpp>

namespace mvx::qtquick {

Session::Session(QObject* parent) : QObject(parent), m_meshes(std::make_shared<MeshLibrary>())
{
    m_camera = m_scene.createEntity("Camera");
    m_scene.addComponent<CameraComponent>(m_camera, m_cameraComponent);
    m_orbit = new OrbitCameraController(*this);
    m_orbit->apply();
}

Session::~Session() = default;

void Session::setCameraComponent(const CameraComponent& camera)
{
    m_cameraComponent = camera;
    m_scene.addComponent<CameraComponent>(m_camera, camera);
    notifyChanged();
}

void Session::setEngineConfig(EngineConfig config)
{
    std::lock_guard lock(m_mutex);
    m_engineConfig = std::move(config);
}

EngineConfig Session::engineConfig() const
{
    std::lock_guard lock(m_mutex);
    return m_engineConfig;
}

void Session::setEngineSetup(EngineSetup setup)
{
    std::lock_guard lock(m_mutex);
    m_engineSetup = std::move(setup);
}

Session::EngineSetup Session::engineSetup() const
{
    std::lock_guard lock(m_mutex);
    return m_engineSetup;
}

void Session::addEngineExtension(EngineSetup extension)
{
    std::lock_guard lock(m_mutex);
    m_engineExtensions.push_back(std::move(extension));
}

std::vector<Session::EngineSetup> Session::engineExtensions() const
{
    std::lock_guard lock(m_mutex);
    return m_engineExtensions;
}

void Session::notifyChanged()
{
    emit changed();
}

} // namespace mvx::qtquick
