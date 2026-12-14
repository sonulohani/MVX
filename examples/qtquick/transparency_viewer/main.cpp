// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Unified transparency, mesh-volume compositing and CSG picking in Qt Quick: a synthetic CT volume shares the
// scene with translucent meshes, an opaque cylinder and a translucent CSG solid. The combo box switches the
// transparency mode (Sorted, Weighted blended, Depth peeling, A-buffer) while the view runs; a click picks on the GPU and
// the panel shows the surface type, CSG tool, normal and world point. Left drag orbits, right drag pans, the
// wheel zooms (scroll into the volume: the opaque cylinder still ends the rays).
// Usage: mvx_example_transparency_viewer [--mode sorted|wboit|peeling|abuffer] [--grab out.png]
//   --grab saves a screenshot and exits.
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QTimer>
#include <QUrl>

#include <cstdio>

#include <mvx/qtquick/Registration.hpp>

#include "SceneController.hpp"

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    mvx::qtquick::registerQmlTypes();
    qmlRegisterType<SceneController>("TransparencyViewer", 1, 0, "SceneController");

    QString grabPath, startMode;
    const QStringList args = app.arguments();
    for (int i = 1; i + 1 < args.size(); ++i)
        if (args[i] == QLatin1String("--grab"))
            grabPath = args[i + 1];
        else if (args[i] == QLatin1String("--mode"))
            startMode = args[i + 1];

    QQmlApplicationEngine engine;
    engine.load(QUrl(QStringLiteral("qrc:/transparencyviewer/viewer.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;
    if (!startMode.isEmpty()) {
        if (auto* controller = engine.rootObjects().constFirst()->findChild<SceneController*>())
            controller->setMode(startMode == QLatin1String("wboit")     ? 1
                                : startMode == QLatin1String("peeling") ? 2
                                : startMode == QLatin1String("abuffer") ? 3
                                                                        : 0);
    }
    if (!grabPath.isEmpty()) {
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QTimer::singleShot(3000, window, [window, grabPath] {
            const bool ok = window->grabWindow().save(grabPath);
            std::printf("%s %s\n", ok ? "saved" : "could not save", qPrintable(grabPath));
            QGuiApplication::exit(ok ? 0 : 1);
        });
    }
    return app.exec();
}
