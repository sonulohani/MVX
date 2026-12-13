// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Declares a scene in QML (MeshView items in a Session) and shows it in a
// SceneWindow. Left drag orbits, right drag pans, the wheel zooms.
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QSGRendererInterface>

#include <mvx/qtquick/Registration.hpp>

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    // MVX renders with Vulkan; Qt Quick must use the same backend.
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    mvx::qtquick::registerQmlTypes();
    QQmlApplicationEngine engine(QUrl("qrc:/viewer/viewer.qml"));
    return engine.rootObjects().isEmpty() ? 1 : app.exec();
}
