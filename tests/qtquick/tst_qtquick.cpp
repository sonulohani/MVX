// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <QtQml/QQmlComponent>
#include <QtQml/QQmlEngine>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>
#include <QtTest>
#include <QVulkanInstance>
#include <rhi/qrhi_platform.h>
#include <rhi/qrhi.h>

#include <atomic>
#include <cstring>

#include <mvx/imaging/Phantom.hpp>
#include <mvx/engine/EngineBuilder.hpp>
#include <mvx/qtquick/MeshView.hpp>
#include <mvx/qtquick/OrbitCameraController.hpp>
#include <mvx/qtquick/Registration.hpp>
#include <mvx/qtquick/SceneWindow.hpp>
#include <mvx/qtquick/Session.hpp>
#include <mvx/volume/VolumeRenderer.hpp>

using namespace mvx;
using namespace mvx::qtquick;

namespace {
std::atomic<int> g_validationMessages{0};

bool countingFilter(VkDebugReportFlagsEXT, VkDebugReportObjectTypeEXT, uint64_t, size_t, int32_t, const char*,
                    const char* message)
{
    // Same known Qt 6.12 internal issue the graphics tests ignore.
    if (message && std::strstr(message, "VUID-VkImageCreateInfo-initialLayout-12478"))
        return false;
    // Qt Quick's own swapchain image-acquire synchronisation (not MVX work).
    // Qt's own qsb-compiled shader modules trip a validation-layer capability check on Qt's Vulkan 1.0
    // device. MVX's SPIR-V is validated on MVX-owned devices by the other GPU test suites.
    if (message && std::strstr(message, "VUID-VkShaderModuleCreateInfo-pCode-08740"))
        return false;
    if (message && std::strstr(message, "presentable VkImage"))
        return false;
    if (qEnvironmentVariableIsSet("MVX_PRINT_VALIDATION"))
        qWarning("validation: %s", message ? message : "");
    ++g_validationMessages;
    return false;
}

void dump(const QImage& img, const char* name)
{
    if (qEnvironmentVariableIsSet("MVX_DUMP_DIR"))
        img.save(qEnvironmentVariable("MVX_DUMP_DIR") + "/" + name);
}

bool isBackground(const QColor& c)
{
    return c.red() < 60 && c.green() < 60 && c.blue() < 60;
}
} // namespace

class TstQtQuick : public QObject {
    Q_OBJECT
    QVulkanInstance m_instance;
    bool m_vulkanOk = false;

    // Shows `root` content in a window and waits for the first SceneWindow frame.
    bool waitForFrames(SceneWindow* view, int count)
    {
        return QTest::qWaitFor([&] { return view->framesRendered() >= count; }, 15000);
    }

private slots:
    void initTestCase()
    {
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
        m_instance.setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
        const auto layers = m_instance.supportedLayers();
        for (const auto& l : layers)
            if (l.name == "VK_LAYER_KHRONOS_validation") {
                m_instance.setLayers({l.name});
                m_instance.installDebugOutputFilter(&countingFilter);
            }
        m_vulkanOk = m_instance.create();
        registerQmlTypes();
    }

    void sceneWindowRendersSessionContent()
    {
        if (!m_vulkanOk) {
            if (qEnvironmentVariableIsSet("MVX_REQUIRE_GPU"))
                QFAIL("no Vulkan instance");
            QSKIP("no Vulkan instance");
        }
        g_validationMessages = 0;
        QQuickWindow window;
        window.setVulkanInstance(&m_instance);
        window.setColor(Qt::black);
        window.resize(256, 256);

        Session session;
        session.orbit()->frame({0, 0, 0}, 40);
        MeshView box;
        box.setSession(&session);
        box.setSize({40, 40, 40});
        box.setColor(QColor(255, 0, 0));

        auto* view = new SceneWindow(window.contentItem());
        view->setSize({256, 256});
        view->setSession(&session);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        if (window.rendererInterface()->graphicsApi() != QSGRendererInterface::Vulkan)
            QSKIP("Qt Quick did not select the Vulkan backend");
        QVERIFY2(waitForFrames(view, 1), qPrintable(view->error()));
        QVERIFY2(view->error().isEmpty(), qPrintable(view->error()));

        auto centre = [&] {
            const QImage img = window.grabWindow();
            return img.pixelColor(img.width() / 2, img.height() / 2);
        };
        QTest::qWait(500);
        if (qEnvironmentVariableIsSet("MVX_DUMP_DIR"))
            window.grabWindow().save(qEnvironmentVariable("MVX_DUMP_DIR") + "/qtquick_first.png");
        QTRY_VERIFY_WITH_TIMEOUT(centre().red() > 100 && centre().green() < 60, 10000); // lit red box

        // A property change reaches the GPU.
        box.setColor(QColor(0, 255, 0));
        QTRY_VERIFY_WITH_TIMEOUT(centre().green() > 100 && centre().red() < 60, 10000);

        // Hiding removes it.
        box.setVisible(false);
        QTRY_VERIFY_WITH_TIMEOUT(isBackground(centre()), 10000);
        box.setVisible(true);

        // Orbiting re-renders without error.
        const int before = view->framesRendered();
        session.orbit()->orbitBy(40, 10);
        QTRY_VERIFY_WITH_TIMEOUT(view->framesRendered() > before, 10000);
        QVERIFY(view->error().isEmpty());

        // Mouse input reaches the controller.
        const double az = session.orbit()->azimuth();
        QTest::mousePress(&window, Qt::LeftButton, {}, QPoint(100, 100));
        QTest::mouseMove(&window, QPoint(140, 100));
        QTest::mouseRelease(&window, Qt::LeftButton, {}, QPoint(140, 100));
        QVERIFY(session.orbit()->azimuth() != az);
        const double distance = session.orbit()->distance();
        QWheelEvent wheel(QPointF(100, 100), QPointF(100, 100), {}, QPoint(0, 120), Qt::NoButton, {}, Qt::NoScrollPhase,
                          false);
        QCoreApplication::sendEvent(&window, &wheel);
        QVERIFY(session.orbit()->distance() < distance);

        QCOMPARE(g_validationMessages.load(), 0);
    }

    void sceneWindowRendersMultisampled()
    {
        if (!m_vulkanOk)
            QSKIP("no Vulkan instance");
        QQuickWindow window;
        window.setVulkanInstance(&m_instance);
        window.setColor(Qt::black);
        window.resize(256, 256);

        Session session;
        EngineConfig config = session.engineConfig();
        config.rendering.sampleCount = 4; // resolved into Qt Quick's single-sampled texture
        session.setEngineConfig(config);
        session.orbit()->frame({0, 0, 0}, 40);
        MeshView box;
        box.setSession(&session);
        box.setSize({40, 40, 40});
        box.setColor(QColor(255, 0, 0));

        auto* view = new SceneWindow(window.contentItem());
        view->setSize({256, 256});
        view->setSession(&session);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        if (window.rendererInterface()->graphicsApi() != QSGRendererInterface::Vulkan)
            QSKIP("Qt Quick did not select the Vulkan backend");
        QVERIFY2(waitForFrames(view, 1), qPrintable(view->error()));
        QVERIFY2(view->error().isEmpty(), qPrintable(view->error()));
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                const QImage img = window.grabWindow();
                const QColor c = img.pixelColor(img.width() / 2, img.height() / 2);
                return c.red() > 100 && c.green() < 60;
            }(),
            10000);
    }

    // The A-buffer statistics come back through a GPU readback that a hosted frame completes only when a later
    // frame reuses its slot: the view must ask for those frames, publish the numbers, and then stop rendering.
    void sceneWindowReportsABufferStatsAndSettles()
    {
        if (!m_vulkanOk)
            QSKIP("no Vulkan instance");
        g_validationMessages = 0;
        QQuickWindow window;
        window.setVulkanInstance(&m_instance);
        window.setColor(Qt::black);
        window.resize(256, 256);

        Session session;
        EngineConfig config = session.engineConfig();
        config.rendering.transparency = TransparencyMode::ABuffer;
        config.rendering.aBufferNodesPerPixel = 4;
        session.setEngineConfig(config);
        session.orbit()->frame({0, 0, 0}, 40);
        std::vector<std::unique_ptr<MeshView>> shells;
        for (int i = 0; i < 3; ++i) {
            auto m = std::make_unique<MeshView>();
            m->setSession(&session);
            m->setShape(MeshView::Shape::Sphere);
            m->setSize({20.0f + 10.0f * float(i), 0, 0});
            m->setColor(QColor(255, 80 * i, 0));
            m->setOpacity(0.4);
            shells.push_back(std::move(m));
        }

        auto* view = new SceneWindow(window.contentItem());
        view->setSize({256, 256});
        view->setSession(&session);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        if (window.rendererInterface()->graphicsApi() != QSGRendererInterface::Vulkan)
            QSKIP("Qt Quick did not select the Vulkan backend");
        QVERIFY2(waitForFrames(view, 1), qPrintable(view->error()));
        QCOMPARE(view->effectiveTransparency(), int(TransparencyMode::ABuffer));
        QTRY_VERIFY_WITH_TIMEOUT(view->aBufferFragments() > 0, 10000);
        QVERIFY(view->aBufferCapacity() >= quint64(4) * 256 * 256 / 4);   // at least the logical pixels
        QCOMPARE(view->aBufferDroppedFragments(), quint64(0));

        // nothing changes now: the frames requested for the readback stop
        QTest::qWait(500);
        const int settled = view->framesRendered();
        QTest::qWait(1000);
        QVERIFY2(view->framesRendered() - settled <= 1, "a still A-buffer scene keeps rendering");
        QCOMPARE(g_validationMessages.load(), 0);
    }

    void twoViewsShareOneSession()
    {
        if (!m_vulkanOk)
            QSKIP("no Vulkan instance");
        g_validationMessages = 0;
        QQuickWindow window;
        window.setVulkanInstance(&m_instance);
        window.setColor(Qt::black);
        window.resize(400, 200);
        Session session;
        session.orbit()->frame({0, 0, 0}, 40);
        MeshView ball;
        ball.setSession(&session);
        ball.setShape(MeshView::Shape::Sphere);
        ball.setSize({50, 50, 50});
        ball.setColor(QColor(255, 255, 0));
        QList<SceneWindow*> views;
        for (int i = 0; i < 2; ++i) {
            auto* v = new SceneWindow(window.contentItem());
            v->setPosition({i * 200.0, 0});
            v->setSize({200, 200});
            v->setSession(&session);
            views << v;
        }
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY2(waitForFrames(views[0], 1) && waitForFrames(views[1], 1), "views did not render");
        QTest::qWait(500);
        dump(window.grabWindow(), "qtquick_two.png");
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                const QImage img = window.grabWindow();
                const qreal dpr = img.devicePixelRatio() > 0 ? img.width() / 400.0 : 1.0;
                return img.pixelColor(int(100 * dpr), int(100 * dpr)).red() > 100 &&
                       img.pixelColor(int(300 * dpr), int(100 * dpr)).red() > 100;
            }(),
            10000);
        QCOMPARE(g_validationMessages.load(), 0);
    }

    void twoViewsShareMeshAndVolumeGpuMemory()
    {
        if (!m_vulkanOk)
            QSKIP("no Vulkan instance");
        g_validationMessages = 0;
        QQuickWindow window;
        window.setVulkanInstance(&m_instance);
        window.setColor(Qt::black);
        window.resize(400, 200);
        Session session;
        session.orbit()->frame({0, 0, 0}, 40);
        auto volumes = std::make_shared<VolumeLibrary>();
        session.setEngineSetup([volumes](EngineBuilder& b) {
            b.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor());
            b.addRenderer(std::make_unique<VolumeRenderer>(volumes));
        });
        MeshView ball;
        ball.setSession(&session);
        ball.setShape(MeshView::Shape::Sphere);
        ball.setSize({8, 8, 8});
        ball.setColor(QColor(255, 255, 0));

        // Phase 1: one view. Its device-wide byte count is mesh + its own render target.
        auto* first = new SceneWindow(window.contentItem());
        first->setPosition({0, 0});
        first->setSize({200, 200});
        first->setSession(&session);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY2(waitForFrames(first, 1), "the first view did not render");
        QTRY_VERIFY_WITH_TIMEOUT(first->gpuMeshBytes() > 0 && first->gpuDeviceViews() == 1, 10000);
        const qulonglong meshBytes = first->gpuMeshBytes();
        const qulonglong bytesOneView = first->gpuMemoryBytes();
        QCOMPARE(first->gpuMeshUploads(), qulonglong(1));
        QVERIFY(bytesOneView > meshBytes);   // plus the colour/depth target

        // Phase 2: a second view over the same session shares the mesh (one upload, one copy).
        auto* second = new SceneWindow(window.contentItem());
        second->setPosition({200, 0});
        second->setSize({200, 200});
        second->setSession(&session);
        QVERIFY2(waitForFrames(second, 1), "the second view did not render");
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                first->update();
                second->update();
                return first->gpuDeviceViews() == 2 && second->gpuDeviceViews() == 2;
            }(),
            10000);
        QCOMPARE(second->gpuMeshBytes(), meshBytes);
        QCOMPARE(first->gpuMeshUploads(), qulonglong(1));
        QCOMPARE(second->gpuMeshUploads(), qulonglong(1));   // not uploaded again for the second view
        // mesh once + one target per view: a duplicated mesh would add meshBytes on top.
        QCOMPARE(second->gpuMemoryBytes(), 2 * bytesOneView - meshBytes);
        QCOMPARE(first->gpuMemoryBytes(), second->gpuMemoryBytes());

        // Phase 3: a volume appears in the scene: one texture for both views.
        auto phantom = makeSpherePhantom({32, 32, 32}, {0.5, 0.5, 0.5}, 6.0, 800, -1000);
        QVERIFY(phantom.ok());
        const qulonglong volumeBytes = qulonglong(phantom.value()->byteSize());
        const VolumeHandle handle = volumes->add(phantom.value()).value();
        Scene& scene = session.scene();
        const Entity ve = scene.createEntity("Volume");
        VolumeComponent vc;
        vc.volume = handle;
        vc.mode = VolumeRenderMode::Mip;
        vc.transferFunction = TransferFunction::opaqueGrayscale();
        scene.addComponent<VolumeComponent>(ve, vc);
        scene.setLocalTransform(ve, Transform::fromTranslation({0, 0, 0}));
        session.notifyChanged();
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                first->update();
                second->update();
                return second->gpuMemoryBytes() >= 2 * bytesOneView - meshBytes + volumeBytes;
            }(),
            10000);
        QTest::qWait(300);
        first->update();
        second->update();
        QTest::qWait(300);
        QCOMPARE(first->gpuMemoryBytes(), 2 * bytesOneView - meshBytes + volumeBytes);   // exactly one volume copy
        QCOMPARE(second->gpuMemoryBytes(), first->gpuMemoryBytes());
        QCOMPARE(first->gpuMeshBytes(), meshBytes);

        // Both views draw the mesh and the volume (the volume is the bright sphere over the yellow ball).
        dump(window.grabWindow(), "qtquick_shared.png");
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                const QImage img = window.grabWindow();
                const qreal dpr = img.devicePixelRatio() > 0 ? img.width() / 400.0 : 1.0;
                for (int v = 0; v < 2; ++v) {
                    int bright = 0;
                    for (int y = int(60 * dpr); y < int(140 * dpr); ++y)
                        for (int x = int((v * 200 + 60) * dpr); x < int((v * 200 + 140) * dpr); ++x)
                            bright += img.pixelColor(x, y).blue() > 200 ? 1 : 0;
                    if (bright < 30)
                        return false;
                }
                return true;
            }(),
            10000);

        QVERIFY(first->error().isEmpty() && second->error().isEmpty());
        QCOMPARE(g_validationMessages.load(), 0);
    }

    void deletingASharedViewLeavesTheOtherRendering()
    {
        if (!m_vulkanOk)
            QSKIP("no Vulkan instance");
        g_validationMessages = 0;
        QQuickWindow window;
        window.setVulkanInstance(&m_instance);
        window.setColor(Qt::black);
        window.resize(400, 200);
        Session session;
        session.orbit()->frame({0, 0, 0}, 40);
        MeshView ball;
        ball.setSession(&session);
        ball.setShape(MeshView::Shape::Sphere);
        ball.setSize({20, 20, 20});
        ball.setColor(QColor(255, 255, 0));
        QList<SceneWindow*> views;
        for (int i = 0; i < 2; ++i) {
            auto* v = new SceneWindow(window.contentItem());
            v->setPosition({i * 200.0, 0});
            v->setSize({200, 200});
            v->setSession(&session);
            views << v;
        }
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(waitForFrames(views[0], 1) && waitForFrames(views[1], 1));
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                views[0]->update();
                views[1]->update();
                return views[0]->gpuDeviceViews() == 2 && views[1]->gpuDeviceViews() == 2;
            }(),
            10000);
        const qulonglong withTwo = views[0]->gpuMemoryBytes();
        const qulonglong meshBytes = views[0]->gpuMeshBytes();

        SceneWindow* survivor = views[0];
        delete views[1];   // the shared device, meshes and accounting stay with the first view
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                survivor->update();
                return survivor->gpuDeviceViews() == 1;
            }(),
            10000);
        QVERIFY(survivor->gpuMemoryBytes() < withTwo);          // the deleted view's target is gone ...
        QVERIFY(survivor->gpuMemoryBytes() > meshBytes);        // ... the mesh and its own target are not
        QCOMPARE(survivor->gpuMeshBytes(), meshBytes);
        QCOMPARE(survivor->gpuMeshUploads(), qulonglong(1));
        const int framesBefore = survivor->framesRendered();
        survivor->update();
        QTRY_VERIFY_WITH_TIMEOUT(survivor->framesRendered() > framesBefore, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                const QImage img = window.grabWindow();
                const qreal dpr = img.devicePixelRatio() > 0 ? img.width() / 400.0 : 1.0;
                return img.pixelColor(int(100 * dpr), int(100 * dpr)).red() > 100;
            }(),
            10000);
        QVERIFY(survivor->error().isEmpty());
        QCOMPARE(g_validationMessages.load(), 0);
    }

    void qmlDeclaresTheScene()
    {
        if (!m_vulkanOk)
            QSKIP("no Vulkan instance");
        g_validationMessages = 0;
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import MVX.QtQuick 1.0
            Window {
                id: win
                width: 200; height: 200; color: "black"
                property alias view: view
                Session { id: session }
                MeshView { session: session; shape: MeshView.Sphere; size: Qt.vector3d(60, 60, 60); color: "blue" }
                SceneWindow { id: view; anchors.fill: parent; session: session
                    Component.onCompleted: session.orbit.frame(Qt.vector3d(0, 0, 0), 30) }
            }
        )", QUrl("qrc:/test.qml"));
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
        QVERIFY2(waitForFrames(view, 1), qPrintable(view->error()));
        QTest::qWait(500);
        dump(window->grabWindow(), "qtquick_qml.png");
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                const QImage img = window->grabWindow();
                const QColor c = img.pixelColor(img.width() / 2, img.height() / 2);
                return c.blue() > 100 && c.red() < 60;
            }(),
            10000);
        QCOMPARE(g_validationMessages.load(), 0);
    }

    void sceneWindowPicksOnTheGpu()
    {
        if (!m_vulkanOk) {
            if (qEnvironmentVariableIsSet("MVX_REQUIRE_GPU"))
                QFAIL("no Vulkan instance");
            QSKIP("no Vulkan instance");
        }
        g_validationMessages = 0;
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import MVX.QtQuick 1.0
            Window {
                id: win
                width: 200; height: 200; color: "black"
                property alias view: view
                property alias ball: ball
                Session { id: session }
                MeshView { id: ball; session: session; shape: MeshView.Sphere; size: Qt.vector3d(60, 60, 60); color: "blue" }
                SceneWindow { id: view; anchors.fill: parent; session: session
                    Component.onCompleted: session.orbit.frame(Qt.vector3d(0, 0, 0), 30) }
            }
        )", QUrl("qrc:/pick.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> root(component.create());
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        window->setVulkanInstance(&m_instance);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* view = root->property("view").value<SceneWindow*>();
        auto* ball = root->property("ball").value<MeshView*>();
        QVERIFY(view && ball);
        QVERIFY2(waitForFrames(view, 1), qPrintable(view->error()));

        struct Answer { int id; bool hit; QVector3D point; uint entity; };
        QList<Answer> answers;
        connect(view, &SceneWindow::picked, this, [&](int id, bool hit, const QVector3D& p, uint e) { answers.append({id, hit, p, e}); });

        const int onBall = view->pick(view->width() / 2, view->height() / 2);
        const int offBall = view->pick(1, 1);
        QVERIFY(onBall != offBall);
        QTRY_COMPARE_WITH_TIMEOUT(answers.size(), 2, 10000);
        for (const Answer& a : answers) {
            if (a.id == onBall) {
                QVERIFY(a.hit);
                QCOMPARE(a.entity, ball->entityId());
                // the centre ray hits the sphere's camera-facing pole, 30 mm from its centre (radius 30)
                QVERIFY2(qAbs(a.point.length() - 30.0f) < 0.5f, qPrintable(QString::number(a.point.length())));
            } else {
                QCOMPARE(a.id, offBall);
                QVERIFY(!a.hit);
            }
        }
        QCOMPARE(g_validationMessages.load(), 0);
    }

    void sceneWindowAnswersDetailedHoverAndCancelledPicks()
    {
        if (!m_vulkanOk) {
            if (qEnvironmentVariableIsSet("MVX_REQUIRE_GPU"))
                QFAIL("no Vulkan instance");
            QSKIP("no Vulkan instance");
        }
        g_validationMessages = 0;
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import MVX.QtQuick 1.0
            Window {
                id: win
                width: 200; height: 200; color: "black"
                property alias view: view
                property alias ball: ball
                Session { id: session }
                MeshView { id: ball; session: session; shape: MeshView.Sphere; size: Qt.vector3d(60, 60, 60); color: "blue" }
                SceneWindow { id: view; anchors.fill: parent; session: session
                    Component.onCompleted: session.orbit.frame(Qt.vector3d(0, 0, 0), 30) }
            }
        )", QUrl("qrc:/hover.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> root(component.create());
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        window->setVulkanInstance(&m_instance);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* view = root->property("view").value<SceneWindow*>();
        auto* ball = root->property("ball").value<MeshView*>();
        QVERIFY(view && ball);
        QVERIFY2(waitForFrames(view, 1), qPrintable(view->error()));

        QHash<int, QVariantList> finished;
        QList<mvx::PickResult> typed;
        QList<QVariantList> hovers;
        connect(view, &SceneWindow::pickFinished, this, [&](int id, const QVariantList& h) { finished.insert(id, h); });
        connect(view, &SceneWindow::pickCompleted, this, [&](int, const mvx::PickResult& r) {
            QCOMPARE(QThread::currentThread(), qApp->thread());
            typed.append(r);
        });
        connect(view, &SceneWindow::hovered, this, [&](int, const QVariantList& h) { hovers.append(h); });

        const qreal cx = view->width() / 2, cy = view->height() / 2;
        QList<int> ids;
        for (int i = 0; i < 6; ++i)
            ids << view->pickDetailed(cx + i, cy);
        const int cancelled = view->pickDetailed(cx, cy);
        QVERIFY(view->cancelPick(cancelled));
        QVERIFY(!view->cancelPick(cancelled));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 6, 10000);
        QCOMPARE(typed.size(), 6);
        QVERIFY(!finished.contains(cancelled));
        for (int id : ids) {
            QCOMPARE(finished[id].size(), 1);
            const QVariantMap hit = finished[id][0].toMap();
            QCOMPARE(hit["entityId"].toUInt(), ball->entityId());
            QVERIFY(hit.contains("primitiveId") && hit.contains("barycentric"));
            QVERIFY(hit["hasNormal"].toBool());
        }
        QVERIFY(typed[0].nearest() && typed[0].nearest()->as<mvx::MeshPickDetail>());

        view->setHoverPicking(true);
        for (int i = 0; i < 20; ++i)
            QTest::mouseMove(window, QPoint(int(cx) - 10 + i, int(cy)));
        QTRY_VERIFY_WITH_TIMEOUT(!hovers.isEmpty(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!hovers.last().isEmpty(), 10000);
        QCOMPARE(hovers.last()[0].toMap()["entityId"].toUInt(), ball->entityId());
        QVERIFY(hovers.size() <= 20);

        // closing the view with picks outstanding delivers nothing and does not crash
        for (int i = 0; i < 4; ++i)
            view->pickDetailed(cx, cy);
        QTest::qWait(1);
        root.reset();
        QTest::qWait(50);
        QCOMPARE(g_validationMessages.load(), 0);
    }
};

QTEST_MAIN(TstQtQuick)
#include "tst_qtquick.moc"
