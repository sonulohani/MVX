// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Pick points on a bone: left click places a marker on the surface under the cursor (a CPU ray cast against the
// mesh), right click removes the last one. The panel shows the coordinates, the distance between the last two
// points and the angle of the last three. Left drag orbits, right drag pans, the wheel zooms.
// Usage: mvx_example_bone_picker [directory with .stl files]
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
#include <QtQml/qqml.h>

#include <mvx/qtquick/Registration.hpp>

#include "BonePicker.hpp"

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    mvx::qtquick::registerQmlTypes();
    qmlRegisterType<BonePicker>("BonePicker", 1, 0, "BonePicker");

    const QDir dir(argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral(MVX_EXAMPLE_ASSETS_DIR));
    QVariantList bones;
    for (const QFileInfo& f : dir.entryInfoList({QStringLiteral("*.stl")}, QDir::Files, QDir::Name)) {
        QVariantMap entry;
        entry[QStringLiteral("name")] = f.completeBaseName();
        entry[QStringLiteral("url")] = QUrl::fromLocalFile(f.absoluteFilePath());
        bones.append(entry);
    }

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("boneFiles"), bones);
    engine.load(QUrl(QStringLiteral("qrc:/bonepicker/viewer.qml")));
    return engine.rootObjects().isEmpty() ? 1 : app.exec();
}
