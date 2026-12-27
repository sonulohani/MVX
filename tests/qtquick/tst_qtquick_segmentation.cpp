// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// LabelVolume and SegmentationView from QML: selection, hover, label editing and synchronization. Also run with
// QT_SCALE_FACTOR=2 (high DPI).

#include <QtQml/QQmlComponent>
#include <QtQml/QQmlEngine>
#include <QtQuick/QQuickWindow>
#include <QtTest>
#include <QVulkanInstance>
#include <rhi/qrhi_platform.h>

#include <atomic>
#include <cstring>

#include <mvx/qtquick/Registration.hpp>
#include <mvx/qtquick/SegmentationViews.hpp>

using namespace mvx;
using namespace mvx::qtquick;

namespace {

std::atomic<int> g_validationMessages{0};

bool countingFilter(VkDebugReportFlagsEXT, VkDebugReportObjectTypeEXT, uint64_t, size_t, int32_t, const char*,
                    const char* message)
{
    // Qt's own known messages; see tst_qtquick.cpp.
    for (const char* known : {"VUID-VkImageCreateInfo-initialLayout-12478", "VUID-VkShaderModuleCreateInfo-pCode-08740",
                              "presentable VkImage"})
        if (message && std::strstr(message, known))
            return false;
    if (qEnvironmentVariableIsSet("MVX_PRINT_VALIDATION"))
        qWarning("validation: %s", message ? message : "");
    ++g_validationMessages;
    return false;
}

constexpr std::uint32_t kBig = 70000;

/// 40^3 voxels of 2 mm centred on the origin: a 24 mm cube of label 1 in the middle and a cube of label 70000
/// towards +x. The image is 100 HU in the first, 200 HU in the second and 0 elsewhere.
std::pair<std::shared_ptr<const ImageVolume>, std::shared_ptr<const LabelVolume>> phantom()
{
    VolumeGeometry g;
    g.dims = {40, 40, 40};
    g.spacing = {2, 2, 2};
    g.origin = {-39, -39, -39};
    std::vector<std::uint32_t> labels;
    std::vector<std::int16_t> image;
    for (int k = 0; k < 40; ++k)
        for (int j = 0; j < 40; ++j)
            for (int i = 0; i < 40; ++i) {
                const bool mid = j >= 14 && j < 26 && k >= 14 && k < 26;
                const std::uint32_t id = mid && i >= 14 && i < 26 ? 1u : mid && i >= 30 && i < 38 ? kBig : 0u;
                labels.push_back(id);
                image.push_back(std::int16_t(id == 1 ? 100 : id == kBig ? 200 : 0));
            }
    return {ImageVolume::create(g, image).value(), LabelVolume::create(g, labels).value()};
}

} // namespace

class TstQtQuickSegmentation : public QObject {
    Q_OBJECT
    QVulkanInstance m_instance;
    bool m_vulkanOk = false;

private slots:
    void initTestCase()
    {
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
        m_instance.setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
        for (const auto& l : m_instance.supportedLayers())
            if (l.name == "VK_LAYER_KHRONOS_validation") {
                m_instance.setLayers({l.name});
                m_instance.installDebugOutputFilter(&countingFilter);
            }
        m_vulkanOk = m_instance.create();
        registerQmlTypes();
    }

    void selectionHoverAndEditing()
    {
        if (!m_vulkanOk) {
            if (qEnvironmentVariableIsSet("MVX_REQUIRE_GPU"))
                QFAIL("no Vulkan instance");
            QSKIP("no Vulkan instance");
        }
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import MVX.QtQuick 1.0
            Window {
                width: 400; height: 200; color: "black"
                property alias labels: labels
                property alias axial: axial
                property alias spatial: spatial
                Session { id: session }
                LabelVolume { id: labels; session: session }
                SegmentationView { id: axial; width: 200; height: 200; labelVolume: labels
                    orientation: SegmentationView.Axial }
                SegmentationView { id: spatial; x: 200; width: 200; height: 200; labelVolume: labels
                    orientation: SegmentationView.ThreeD }
            }
        )", QUrl("qrc:/segmentation.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> root(component.create());
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        auto* source = root->property("labels").value<LabelVolumeSource*>();
        auto* axial = root->property("axial").value<SegmentationView*>();
        auto* spatial = root->property("spatial").value<SegmentationView*>();
        QVERIFY(source && axial && spatial);

        const auto [image, labels] = phantom();
        LabelTable table;
        table.set({1, "centre", {1, 0, 0}});
        table.set({kBig, "side", {0, 1, 0}});
        QVERIFY(source->setData(image, labels, table));
        QCOMPARE(source->labels()->rowCount(), 2);

        window->setVulkanInstance(&m_instance);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        if (window->rendererInterface()->graphicsApi() != QSGRendererInterface::Vulkan)
            QSKIP("Qt Quick did not select the Vulkan backend");
        QVERIFY2(QTest::qWaitFor([&] { return axial->framesRendered() > 0 && spatial->framesRendered() > 0; }, 15000),
                 qPrintable(axial->error()));
        QVERIFY2(axial->error().isEmpty(), qPrintable(axial->error()));

        QList<QVariantMap> selections;
        auto record = [&](const QVariantMap& hit) {
            QCOMPARE(QThread::currentThread(), qApp->thread());
            selections.append(hit);
        };
        connect(axial, &SegmentationView::selected, this, record);
        connect(spatial, &SegmentationView::selected, this, record);
        const auto click = [&](SegmentationView* view, QPointF pos) {
            const qsizetype before = selections.size();
            view->select(pos.x(), pos.y());
            if (!QTest::qWaitFor([&] { return selections.size() > before; }, 10000))
                return QVariantMap{{"timeout", true}};
            return selections.last();
        };
        const auto axialPixel = [&](const Vec3& patient) {
            const auto p = source->mprViews()->pixelFromPatient(MprAxis::Axial, patient, 200, 200);
            return QPointF(p[0], p[1]);
        };

        QVariantMap hit = click(axial, {101, 99});
        QCOMPARE(hit.value("labelId").toUInt(), 1u);
        QCOMPARE(hit.value("labelName").toString(), QStringLiteral("centre"));
        QCOMPARE(hit.value("value").toDouble(), 100.0);
        QCOMPARE(hit.value("surface").toInt(), int(PickSurface::SegmentationSlice));
        QVERIFY(hit.contains("voxelIndex") && hit.contains("patientPosition"));
        QCOMPARE(source->selectedLabel(), 1u);

        hit = click(axial, axialPixel({27, 1, 1}));
        QCOMPARE(hit.value("labelId").toUInt(), kBig);
        QCOMPARE(hit.value("value").toDouble(), 200.0);
        QCOMPARE(source->selectedLabel(), kBig);
        QVERIFY(std::abs(source->crosshair().x() - 27) < 1.0f); // the other planes follow

        hit = click(spatial, {100, 100}); // the 3D view looks from the front at the middle cube
        QCOMPARE(hit.value("labelId").toUInt(), 1u);
        QCOMPARE(hit.value("surface").toInt(), int(PickSurface::Segmentation));

        hit = click(axial, axialPixel({-30, -30, 1})); // background: the volume answers
        QCOMPARE(hit.value("labelId").toUInt(), 0u);
        QCOMPARE(source->selectedLabel(), 0u);

        // hovering inspects
        QTest::mouseMove(window, QPoint(101, 99));
        QTest::mouseMove(window, QPoint(102, 100));
        source->setCrosshair({0, 0, 1});
        QTest::mouseMove(window, axialPixel({0, 0, 1}).toPoint());
        QTRY_COMPARE_WITH_TIMEOUT(axial->inspection().value("labelId").toUInt(), 1u, 10000);

        // editing through the model changes what every view picks
        QVERIFY(source->labels()->edit(0, "labelVisible", false));
        QCOMPARE(source->labelInfo(1).value("visible").toBool(), false);
        hit = click(axial, axialPixel({0, 0, 1}));
        QCOMPARE(hit.value("labelId").toUInt(), 0u);
        hit = click(spatial, {100, 100});
        QVERIFY(hit.isEmpty());
        QVERIFY(source->labels()->edit(0, "labelVisible", true));
        source->setImageVisible(false);
        source->setBoundaryOnly(true);
        hit = click(axial, axialPixel({0, 0, 1}));
        QCOMPARE(hit.value("labelId").toUInt(), 1u);

        const float z = source->crosshair().z();
        source->scroll(SegmentationView::Axial, 3);
        QVERIFY(std::abs(source->crosshair().z() - z - 6) < 1e-3f);
        QVERIFY(axial->pickingStatistics().value("completed").toULongLong() >= 1);
        window->grabWindow();
        QCOMPARE(g_validationMessages.load(), 0);
    }
};

QTEST_MAIN(TstQtQuickSegmentation)
#include "tst_qtquick_segmentation.moc"
