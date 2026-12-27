// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Asynchronous GPU picking in Qt Quick (docs/picking_system.md): hovering reports the mesh triangle,
// barycentric coordinates and surface normal or the CSG surface under the mouse; a click places a landmark;
// a right click lists everything under the pointer. Left drag orbits, the wheel zooms.

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QUrl>

#include <mvx/qtquick/Registration.hpp>

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    mvx::qtquick::registerQmlTypes();
    QQmlApplicationEngine engine;
    engine.load(QUrl(QStringLiteral("qrc:/pickingviewer/viewer.qml")));
    return engine.rootObjects().isEmpty() ? 1 : app.exec();
}
