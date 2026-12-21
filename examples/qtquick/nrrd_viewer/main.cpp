// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Loads a volume (NRRD, NIfTI or a DICOM directory; examples/assets/sample_volume.nrrd by default) and shows it four ways: a 3D view
// (direct volume rendering or MIP; left drag orbits, right drag pans, wheel zooms) and the axial, coronal
// and sagittal slices with a shared crosshair. A slider under each slice view scrolls it (so does the mouse
// wheel over it); further sliders set the window.
// Usage: mvx_example_nrrd_viewer [volume.nrrd | volume.nii[.gz] | dicom-directory] [--grab out.png]
//   --grab saves a screenshot once the volume is on screen and exits.
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QTimer>
#include <QUrl>

#include <cstdio>

#include <mvx/qtquick/Registration.hpp>

#include "VolumeController.hpp"

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    // MVX renders with Vulkan; Qt Quick must use the same backend.
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    mvx::qtquick::registerQmlTypes();
    qmlRegisterType<VolumeController>("NrrdViewer", 1, 0, "VolumeController");

    QString path = QStringLiteral(MVX_EXAMPLE_ASSETS_DIR "/sample_volume.nrrd");
    QString grabPath;
    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        if (args[i] == QLatin1String("--grab") && i + 1 < args.size())
            grabPath = args[++i];
        else
            path = args[i];
    }

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("initialSource"), QUrl::fromLocalFile(path));
    engine.load(QUrl(QStringLiteral("qrc:/nrrdviewer/viewer.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;

    if (!grabPath.isEmpty()) {
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        auto* controller = window->findChild<VolumeController*>();
        auto grab = [window, grabPath] {
            // a few frames after the first slices appear
            QTimer::singleShot(2500, window, [window, grabPath] {
                const bool ok = window->grabWindow().save(grabPath);
                std::printf("%s %s\n", ok ? "saved" : "could not save", qPrintable(grabPath));
                QGuiApplication::exit(ok ? 0 : 1);
            });
        };
        if (!controller)
            return 1;
        QObject::connect(controller, &VolumeController::stateChanged, window, [controller, grab] {
            if (controller->loaded())
                grab();
            else if (!controller->loading() && !controller->error().isEmpty()) {
                std::fprintf(stderr, "load failed: %s\n", qPrintable(controller->error()));
                QGuiApplication::exit(2);
            }
        });
    }
    return app.exec();
}
