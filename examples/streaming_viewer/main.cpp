// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Volume streaming: a volume far larger than the GPU cache is shown from a few hundred bricks that are
// loaded, uploaded and evicted as the camera moves. Left drag orbits, right drag pans, the wheel zooms: zoom in
// and finer bricks stream in where you look.
//
// Usage: mvx_example_streaming_viewer [volume.nrrd] [--dataset 0|1|2] [--cache MB] [--grab out.png]
//   Without a path the synthetic 4096^3 CT phantom is shown; it is generated brick by brick and never exists
//   in memory. --grab saves a screenshot once streaming has settled and exits.
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QTimer>
#include <QUrl>

#include <cstdio>
#include <memory>

#include <mvx/qtquick/Registration.hpp>

#include "StreamingController.hpp"

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    // MVX renders with Vulkan; Qt Quick must use the same backend.
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    mvx::qtquick::registerQmlTypes();
    qmlRegisterType<StreamingController>("StreamingViewer", 1, 0, "StreamingController");

    QString path, grabPath;
    int dataset = -1;
    double cacheMb = -1;
    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        if (args[i] == QLatin1String("--grab") && i + 1 < args.size())
            grabPath = args[++i];
        else if (args[i] == QLatin1String("--dataset") && i + 1 < args.size())
            dataset = args[++i].toInt();
        else if (args[i] == QLatin1String("--cache") && i + 1 < args.size())
            cacheMb = args[++i].toDouble();
        else
            path = args[i];
    }

    QQmlApplicationEngine engine;
    engine.load(QUrl(QStringLiteral("qrc:/streamingviewer/viewer.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
    auto* controller = window ? window->findChild<StreamingController*>() : nullptr;
    if (!controller)
        return 1;
    if (cacheMb > 0)
        controller->setCacheMegabytes(cacheMb);
    if (!path.isEmpty())
        controller->setNrrdPath(path); // also selects the NRRD dataset
    else if (dataset >= 0)
        controller->setDataset(dataset);

    if (!grabPath.isEmpty()) {
        auto done = std::make_shared<bool>(false);
        QObject::connect(controller, &StreamingController::statsChanged, window, [=] {
            const auto stats = controller->stats();
            std::fprintf(stderr, "streaming: %d/%d bricks in view, %d pending, %s%s\n", stats.value("wantedResident").toInt(),
                         stats.value("wanted").toInt(), stats.value("pending").toInt(),
                         qPrintable(stats.value("perLevel").toString()), stats.value("settled").toBool() ? " [settled]" : "");
            if (*done || !stats.value(QStringLiteral("settled")).toBool() || controller->loading())
                return;
            *done = true;
            // let a couple of frames present the settled picture
            QTimer::singleShot(600, window, [=] {
                const bool ok = window->grabWindow().save(grabPath);
                std::printf("%s %s\n", ok ? "saved" : "could not save", qPrintable(grabPath));
                QGuiApplication::exit(ok ? 0 : 1);
            });
        });
        QObject::connect(controller, &StreamingController::stateChanged, window, [controller] {
            if (!controller->loading() && !controller->error().isEmpty()) {
                std::fprintf(stderr, "load failed: %s\n", qPrintable(controller->error()));
                QGuiApplication::exit(2);
            }
        });
    }
    return app.exec();
}
