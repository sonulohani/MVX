// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/qtquick/Registration.hpp>

#include <QtQml/qqml.h>

#include <mvx/qtquick/AnnotationViews.hpp>
#include <mvx/qtquick/CsgVisualizer.hpp>
#include <mvx/qtquick/MeshView.hpp>
#include <mvx/qtquick/OrbitCameraController.hpp>
#include <mvx/qtquick/SceneWindow.hpp>
#ifdef MVX_QTQUICK_HAS_SEGMENTATION
#include <mvx/qtquick/SegmentationViews.hpp>
#endif
#include <mvx/qtquick/Session.hpp>

namespace mvx::qtquick {

void registerQmlTypes(const char* uri, int major, int minor)
{
    qmlRegisterType<Session>(uri, major, minor, "Session");
    qmlRegisterType<SceneWindow>(uri, major, minor, "SceneWindow");
    qmlRegisterType<MeshView>(uri, major, minor, "MeshView");
    qmlRegisterType<PointView>(uri, major, minor, "PointView");
    qmlRegisterType<LineView>(uri, major, minor, "LineView");
    qmlRegisterType<PolylineView>(uri, major, minor, "PolylineView");
    qmlRegisterType<PlaneView>(uri, major, minor, "PlaneView");
    qmlRegisterType<ArrowView>(uri, major, minor, "ArrowView");
    qmlRegisterType<TextView>(uri, major, minor, "TextView");
    qmlRegisterType<PointCloudView>(uri, major, minor, "PointCloudView");
    qmlRegisterType<ScalarFieldView>(uri, major, minor, "ScalarFieldView");
    qmlRegisterType<OrientationMarker>(uri, major, minor, "OrientationMarker");
    qmlRegisterType<MeasurementView>(uri, major, minor, "MeasurementView");
    qmlRegisterType<CrosshairView>(uri, major, minor, "CrosshairView");
    qmlRegisterType<TransformGizmo>(uri, major, minor, "TransformGizmo");
    qmlRegisterType<CsgVisualizer>(uri, major, minor, "CSGVisualizer");
    qmlRegisterUncreatableType<OrbitCameraController>(uri, major, minor, "OrbitCameraController",
                                                      "created by Session");
#ifdef MVX_QTQUICK_HAS_SEGMENTATION
    qmlRegisterType<LabelVolumeSource>(uri, major, minor, "LabelVolume");
    qmlRegisterType<SegmentationView>(uri, major, minor, "SegmentationView");
    qmlRegisterUncreatableType<SegmentationLabelModel>(uri, major, minor, "SegmentationLabelModel",
                                                       "provided by LabelVolume.labels");
#endif
}

} // namespace mvx::qtquick
