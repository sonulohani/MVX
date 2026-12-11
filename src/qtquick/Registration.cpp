// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/qtquick/Registration.hpp>

#include <QtQml/qqml.h>

#include <mvx/qtquick/CsgVisualizer.hpp>
#include <mvx/qtquick/MeshView.hpp>
#include <mvx/qtquick/OrbitCameraController.hpp>
#include <mvx/qtquick/SceneWindow.hpp>
#include <mvx/qtquick/Session.hpp>

namespace mvx::qtquick {

void registerQmlTypes(const char* uri, int major, int minor)
{
    qmlRegisterType<Session>(uri, major, minor, "Session");
    qmlRegisterType<SceneWindow>(uri, major, minor, "SceneWindow");
    qmlRegisterType<MeshView>(uri, major, minor, "MeshView");
    qmlRegisterType<CsgVisualizer>(uri, major, minor, "CSGVisualizer");
    qmlRegisterUncreatableType<OrbitCameraController>(uri, major, minor, "OrbitCameraController",
                                                      "created by Session");
}

} // namespace mvx::qtquick
