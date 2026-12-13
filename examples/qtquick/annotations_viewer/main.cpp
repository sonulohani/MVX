// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// A surgical-planning screen made of MVX's visualization primitives, declared in QML: PointView, LineView,
// PolylineView, PlaneView, ArrowView, TextView, PointCloudView, ScalarFieldView, TransformGizmo,
// OrientationMarker, MeasurementView and CrosshairView on a right knee. Left drag orbits, right drag pans, the wheel
// zooms; drag a gizmo handle to move the implant. The native counterpart is mvx_native_annotations_viewer.
// Usage: mvx_example_annotations_viewer [directory with the .stl files]
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QUrl>
#include <QtQml/qqml.h>

#include <mvx/qtquick/Registration.hpp>

#include "KneeDemo.hpp"

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    mvx::qtquick::registerQmlTypes();

    KneeDemo knee(argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral(MVX_EXAMPLE_ASSETS_DIR));
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("knee"), &knee);
    engine.load(QUrl(QStringLiteral("qrc:/annotations/viewer.qml")));
    return engine.rootObjects().isEmpty() ? 1 : app.exec();
}
