// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Two SceneWindows side by side, each with its own Session (scene, camera)
// and a combo box that picks which STL mesh of examples/assets it shows.
// Left drag orbits, right drag pans, the wheel zooms, per view.
// Usage: mvx_example_multi_view [directory with .stl files]
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <mvx/qtquick/Registration.hpp>

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    // MVX renders with Vulkan; Qt Quick must use the same backend.
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    mvx::qtquick::registerQmlTypes();

    const QDir dir(argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral(MVX_EXAMPLE_ASSETS_DIR));
    QVariantList meshes;
    for (const QFileInfo& f : dir.entryInfoList({QStringLiteral("*.stl")}, QDir::Files, QDir::Name)) {
        QVariantMap entry;
        entry[QStringLiteral("name")] = f.completeBaseName();
        entry[QStringLiteral("url")] = QUrl::fromLocalFile(f.absoluteFilePath());
        meshes.append(entry);
    }

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("meshFiles"), meshes);
    engine.load(QUrl(QStringLiteral("qrc:/multiview/viewer.qml")));
    return engine.rootObjects().isEmpty() ? 1 : app.exec();
}
