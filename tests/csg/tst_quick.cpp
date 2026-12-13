// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Qt Quick path of the GPU CSG preview: SceneWindow { CSGVisualizer {} } with MeshView operands (Vulkan; skipped without one).

#include <QtQml/QQmlComponent>
#include <QtQml/QQmlEngine>
#include <QtQuick/QQuickWindow>
#include <QtTest>
#include <QVulkanInstance>
#include <rhi/qrhi_platform.h>
#include <rhi/qrhi.h>

#include <atomic>
#include <cstring>

#include <mvx/qtquick/CsgVisualizer.hpp>
#include <mvx/qtquick/MeshView.hpp>
#include <mvx/qtquick/OrbitCameraController.hpp>
#include <mvx/qtquick/Registration.hpp>
#include <mvx/qtquick/SceneWindow.hpp>
#include <mvx/qtquick/Session.hpp>

using namespace mvx;
using namespace mvx::qtquick;

namespace {
std::atomic<int> g_validationMessages{0};

bool countingFilter(VkDebugReportFlagsEXT, VkDebugReportObjectTypeEXT, uint64_t, size_t, int32_t, const char*,
                    const char* message)
{
    if (message && std::strstr(message, "VUID-VkImageCreateInfo-initialLayout-12478"))
        return false;   // known Qt 6.12 internal issue
    // Qt's own qsb-compiled shader modules trip a validation-layer capability check on Qt's Vulkan 1.0
    // device. MVX's SPIR-V is validated on MVX-owned devices by the other GPU test suites.
    if (message && std::strstr(message, "VUID-VkShaderModuleCreateInfo-pCode-08740"))
        return false;
    if (message && std::strstr(message, "presentable VkImage"))
        return false;   // Qt Quick's own swapchain synchronisation
    ++g_validationMessages;
    return false;
}

bool isBackground(const QColor& c) { return c.red() < 60 && c.green() < 60 && c.blue() < 60; }
bool isRed(const QColor& c) { return c.red() > 150 && c.red() > c.green() + 60 && c.red() > c.blue() + 60; }
bool isGreen(const QColor& c) { return c.green() > 150 && c.green() > c.red() + 60 && c.green() > c.blue() + 60; }

const char* kScene = R"(
    import QtQuick
    import MVX.QtQuick 1.0
    Window {
        id: win
        width: 256; height: 256; color: "black"
        property alias view: view
        property alias tool: tool
        property alias bad: bad
        property alias visualizer: visualizer
        Session { id: session }
        MeshView { id: base; session: session; csgRole: MeshView.Base; instanceId: 1
                   shape: MeshView.Box; size: Qt.vector3d(40, 40, 40); color: "#e61a1a" }
        MeshView { id: tool; session: session; csgRole: MeshView.Subtract; targetId: 1
                   shape: MeshView.Box; size: Qt.vector3d(20, 20, 60); color: "#1ae61a" }
        MeshView { id: bad; session: session; csgRole: MeshView.Subtract; targetId: 99; visible: false
                   shape: MeshView.Box; size: Qt.vector3d(5, 5, 5) }
        SceneWindow {
            id: view; anchors.fill: parent; session: session
            CSGVisualizer { id: visualizer }
            Component.onCompleted: { session.orbit.elevation = 89; session.orbit.distance = 200 }
        }
    }
)";
} // namespace

class TstGpuCsgQuick : public QObject {
    Q_OBJECT
    QVulkanInstance m_instance;
    bool m_vulkanOk = false;

    /// `dx`: horizontal offset from the centre as a fraction of the window width (the window may be HiDPI)
    static QColor pixel(QQuickWindow* w, double dx = 0)
    {
        const QImage img = w->grabWindow();
        return img.pixelColor(img.width() / 2 + int(dx * img.width()), img.height() / 2);
    }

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

    void visualizerSettingsAreClamped()
    {
        CsgVisualizer v;
        QCOMPARE(v.maxLayers(), 4);
        QCOMPARE(v.fragmentsPerPixel(), 16);
        v.setMaxLayers(100);
        QCOMPARE(v.maxLayers(), 32);
        v.setMaxLayers(-5);
        QCOMPARE(v.maxLayers(), 1);
        v.setFragmentsPerPixel(1000);
        QCOMPARE(v.fragmentsPerPixel(), 64);
        v.setFragmentsPerPixel(0);
        QCOMPARE(v.fragmentsPerPixel(), 1);
    }

    void visualizerWritesItsSettingsIntoTheScene()
    {
        Session session;
        SceneWindow window;
        window.setSession(&session);
        CsgVisualizer v(&window);
        v.componentComplete();
        v.setMaxLayers(9);
        v.setFragmentsPerPixel(33);
        int found = 0;
        session.scene().each<CsgSettingsComponent>([&](Entity, const CsgSettingsComponent& s) {
            ++found;
            QCOMPARE(s.maxLayers, 9);
            QCOMPARE(s.fragmentsPerPixel, 33);
        });
        QCOMPARE(found, 1);
    }

    void meshViewWritesCsgComponents()
    {
        Session session;
        MeshView base, tool;
        base.setSession(&session);
        tool.setSession(&session);
        QVERIFY(!session.scene().hasComponent<CsgComponent>(base.entity()));
        base.setCsgRole(MeshView::CsgRole::Base);
        base.setInstanceId(3);
        base.setSurfaceMode(MeshView::SurfaceMode::All);
        tool.setCsgRole(MeshView::CsgRole::Paint);
        tool.setTargetId(3);
        tool.setParentId(3);
        tool.setPaintInside(true);
        const auto& b = session.scene().getComponent<CsgComponent>(base.entity());
        QCOMPARE(b.role, mvx::CsgRole::Base);
        QCOMPARE(b.instanceId, 3u);
        QCOMPARE(b.surfaceMode, CsgSurfaceMode::All);
        const auto& t = session.scene().getComponent<CsgComponent>(tool.entity());
        QCOMPARE(t.role, mvx::CsgRole::Paint);
        QCOMPARE(t.targetId, 3u);
        QCOMPARE(t.parentId, 3u);
        QVERIFY(t.paintInside);
        base.setCsgRole(MeshView::CsgRole::None);
        QVERIFY(!session.scene().hasComponent<CsgComponent>(base.entity()));
    }

    void qmlSceneRendersCutsAndReportsInvalidTools()
    {
        if (!m_vulkanOk) {
            if (qEnvironmentVariableIsSet("MVX_REQUIRE_GPU"))
                QFAIL("no Vulkan instance");
            QSKIP("no Vulkan instance");
        }
        g_validationMessages = 0;
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(kScene, QUrl("qrc:/csg.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        window->setVulkanInstance(&m_instance);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* view = root->property("view").value<SceneWindow*>();
        QVERIFY(view);
        QVERIFY2(QTest::qWaitFor([&] { return view->framesRendered() >= 1; }, 15000), qPrintable(view->error()));
        QVERIFY2(view->error().isEmpty(), qPrintable(view->error()));
        QTest::qWait(500);
        if (qEnvironmentVariableIsSet("MVX_DUMP_DIR"))
            window->grabWindow().save(qEnvironmentVariable("MVX_DUMP_DIR") + "/csg_quick.png");

        // top view (the base is a diamond with the hole in the middle): the hole shows the background, the ring is red
        QTRY_VERIFY_WITH_TIMEOUT(isBackground(pixel(window)), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(isRed(pixel(window, 0.14)), 10000);

        // an invisible invalid tool is inactive, so it is not an error
        QVERIFY(view->sceneError().isEmpty());

        // properties reach the GPU: hide the tool and the base closes up
        auto* tool = root->property("tool").value<MeshView*>();
        QVERIFY(tool);
        tool->setVisible(false);
        QTRY_VERIFY_WITH_TIMEOUT(isRed(pixel(window)), 10000);
        tool->setVisible(true);
        QTRY_VERIFY_WITH_TIMEOUT(isBackground(pixel(window)), 10000);

        // visible but invalid: dropped, reported through sceneError, the rest keeps rendering
        auto* bad = root->property("bad").value<MeshView*>();
        QVERIFY(bad);
        bad->setVisible(true);
        QTRY_VERIFY_WITH_TIMEOUT(view->sceneError().contains("target id 99"), 10000);
        QVERIFY(isBackground(pixel(window)));
        QVERIFY(view->error().isEmpty());
        bad->setVisible(false);
        QTRY_VERIFY_WITH_TIMEOUT(view->sceneError().isEmpty(), 10000);

        // colour the cut: switch the through-hole into a pocket by lowering the tool, then colour its floor
        tool->setCsgRole(MeshView::CsgRole::Subtract);
        tool->setColorCutFaces(true);
        tool->setPosition({0, 0, 50});   // tool z in [20, 80]: the base's top face (z = 20) is only touched
        tool->setSize({20, 20, 60});
        QTRY_VERIFY_WITH_TIMEOUT(isRed(pixel(window)), 10000);   // nothing is cut any more
        tool->setPosition({0, 0, 40});   // z in [10, 70]: a 10 mm pocket whose floor is the tool's colour
        QTRY_VERIFY_WITH_TIMEOUT(isGreen(pixel(window)), 10000);

        // the visualizer is configurable from QML
        auto* visualizer = root->property("visualizer").value<CsgVisualizer*>();
        QVERIFY(visualizer);
        QCOMPARE(visualizer->maxLayers(), 4);
        visualizer->setMaxLayers(8);
        visualizer->setFragmentsPerPixel(8);
        const int before = view->framesRendered();
        QTRY_VERIFY_WITH_TIMEOUT(view->framesRendered() > before, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(isGreen(pixel(window)), 10000);

        QCOMPARE(g_validationMessages.load(), 0);
    }
};

QTEST_MAIN(TstGpuCsgQuick)
#include "tst_quick.moc"
