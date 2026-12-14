// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// A-buffer order-independent transparency in Qt Quick (TransparencyMode::ABuffer). Up to 16 concentric translucent
// shells share one centre, so no per-object order is right, and depth peeling loses every shell beyond its layer
// limit; three translucent plates cut through each other, so the order changes inside each object. The A-buffer
// stores every translucent fragment of a pixel in a linked list and sorts it, which handles both exactly. The combo
// box compares the modes while the view runs, the slider sizes the fragment pool (shrink it to see the dropped
// fragments the SceneWindow reports) and --msaa runs the A-buffer on a multisampled view.
// Left drag orbits, right drag pans, the wheel zooms.
// Usage: mvx_example_abuffer_viewer [--mode sorted|wboit|peeling|abuffer] [--msaa 1|2|4|8] [--grab out.png]
//   --grab saves a screenshot and exits.
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QTimer>
#include <QUrl>

#include <cstdio>

#include <mvx/qtquick/Registration.hpp>

#include "ABufferController.hpp"

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    mvx::qtquick::registerQmlTypes();
    qmlRegisterType<ABufferController>("ABufferViewer", 1, 0, "ABufferController");

    QString grabPath;
    const QStringList args = app.arguments();
    for (int i = 1; i + 1 < args.size(); ++i) {
        if (args[i] == QLatin1String("--grab")) {
            grabPath = args[++i];
        } else if (args[i] == QLatin1String("--msaa")) {
            ABufferController::setStartupSampleCount(args[++i].toInt());
        } else if (args[i] == QLatin1String("--mode")) {
            const QString m = args[++i];
            ABufferController::setStartupMode(m == QLatin1String("sorted")    ? 0
                                              : m == QLatin1String("wboit")   ? 1
                                              : m == QLatin1String("peeling") ? 2
                                                                              : 3);
        }
    }

    QQmlApplicationEngine engine;
    engine.load(QUrl(QStringLiteral("qrc:/abufferviewer/viewer.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;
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
