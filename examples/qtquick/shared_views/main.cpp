// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Shared GPU resources across views: one Session (scene, camera, mesh library) shown by several SceneWindows.
// Every SceneWindow builds its own Engine, but all of them run over Qt's one Vulkan device and share the mesh
// cache (docs/adr/0014-shared-gpu-resources.md): "Add view" raises the number of views, while the mesh is still
// uploaded once and the GPU bytes tracked grow only by the per-view targets. The counters come from the
// SceneWindow properties gpuDeviceViews, gpuMeshUploads, gpuMeshBytes and gpuMemoryBytes.
// Usage: mvx_example_shared_views [directory with .stl files] [--grab out.png]
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <cstdio>

#include <mvx/qtquick/Registration.hpp>

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    mvx::qtquick::registerQmlTypes();

    QString dirPath = QStringLiteral(MVX_EXAMPLE_ASSETS_DIR), grabPath;
    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        if (args[i] == QLatin1String("--grab") && i + 1 < args.size())
            grabPath = args[++i];
        else
            dirPath = args[i];
    }
    QVariantList meshes;
    for (const QFileInfo& f : QDir(dirPath).entryInfoList({QStringLiteral("*.stl")}, QDir::Files, QDir::Name)) {
        QVariantMap entry;
        entry[QStringLiteral("name")] = f.completeBaseName();
        entry[QStringLiteral("url")] = QUrl::fromLocalFile(f.absoluteFilePath());
        meshes.append(entry);
    }

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("meshFiles"), meshes);
    engine.load(QUrl(QStringLiteral("qrc:/sharedviews/viewer.qml")));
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
