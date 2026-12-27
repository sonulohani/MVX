// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Segmentation label maps in Qt Quick (docs/segmentation.md): axial, coronal and sagittal planes and a 3D view of a
// synthetic CT phantom with labelled structures, one of them with an id above 16 bits. Hovering inspects, clicking
// selects (in a plane it also moves the crosshair), the panel changes colour, visibility, opacity and pickability.

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QUrl>

#include <mvx/qtquick/Registration.hpp>
#include <mvx/qtquick/SegmentationViews.hpp>
#include <mvx/segmentation/SegmentationPhantom.hpp>

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    mvx::qtquick::registerQmlTypes();
    QQmlApplicationEngine engine;
    engine.load(QUrl(QStringLiteral("qrc:/segmentationviewer/viewer.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;

    mvx::SegmentedPhantomOptions options;
    options.ctSize = 128;
    options.ctSpacingMm = 1.5;
    options.labelSize = 160; // the label map has its own, finer grid
    auto phantom = mvx::makeSegmentedPhantom(options);
    auto* labels = engine.rootObjects().first()->findChild<mvx::qtquick::LabelVolumeSource*>("labels");
    if (!phantom || !labels) {
        qCritical("could not create the phantom");
        return 1;
    }
    if (auto shown = labels->setData(phantom.value().ct, phantom.value().labels, phantom.value().table); !shown) {
        qCritical("%s", shown.error().message.c_str());
        return 1;
    }
    return app.exec();
}
