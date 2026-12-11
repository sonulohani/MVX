// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// CPU-only: scene snapshot extraction, including application-defined components.

#include <QtTest>

#include <mvx/rendering/RenderScene.hpp>
#include <mvx/rendering/RenderView.hpp>
#include <mvx/rendering/SceneExtractor.hpp>

using namespace mvx;

namespace {
struct LandmarkComponent {
    Vec3 position;
    float radius = 2.f;
};
struct LandmarkItem {
    Entity entity;
    Mat4f world;
    float radius = 0;
};
struct Unrelated {
    int x = 0;
};
} // namespace

class TstExtraction : public QObject {
    Q_OBJECT
private slots:
    void meshItemsCarryWorldMaterialAndIdentity()
    {
        Scene s;
        const Entity patient = s.createEntity("Patient");
        const Entity femur = s.createEntity("Femur", patient);
        s.setLocalTransform(patient, Transform::fromTranslation({10, 0, 0}));
        s.setLocalTransform(femur, Transform::fromTranslation({0, 5, 0}));
        s.addComponent<MeshComponent>(femur, MeshHandle{1, 1, 1});
        MaterialComponent mat;
        mat.baseColor = {1, 0, 0, 1};
        mat.opacity = 0.5f;
        s.addComponent<MaterialComponent>(femur, mat);
        RenderPropertiesComponent rp;
        rp.opacity = 0.5f;
        rp.wireframe = true;
        rp.renderPriority = 3;
        s.addComponent<RenderPropertiesComponent>(femur, rp);

        SceneExtractor ex;
        const auto snap = ex.extract(s);
        QCOMPARE(snap->meshes.size(), std::size_t{1});
        const MeshItem& m = snap->meshes[0];
        QCOMPARE(m.entity, femur); // same identity as the application scene
        QCOMPARE(m.world.m[12], 10.f);
        QCOMPARE(m.world.m[13], 5.f);
        QCOMPARE(m.opacity, 0.25f); // material * render properties
        QVERIFY(m.wireframe);
        QCOMPARE(m.priority, 3);
        QCOMPARE(m.baseColor.x, 1.f);
        QCOMPARE(snap->sceneVersion, s.version());
        QCOMPARE(snap->sceneId, s.id());
    }
    void hiddenSubtreesAreNotExtracted()
    {
        Scene s;
        const Entity p = s.createEntity("p"), c = s.createEntity("c", p);
        s.addComponent<MeshComponent>(c, MeshHandle{1, 1, 1});
        SceneExtractor ex;
        QCOMPARE(ex.extract(s)->meshes.size(), std::size_t{1});
        s.setVisible(p, false);
        QCOMPARE(ex.extract(s)->meshes.size(), std::size_t{0});
    }
    void invalidMeshHandlesAreSkipped()
    {
        Scene s;
        s.addComponent<MeshComponent>(s.createEntity("x"), MeshComponent{});
        SceneExtractor ex;
        QVERIFY(ex.extract(s)->meshes.empty());
    }
    void snapshotIsDecoupledFromLaterSceneChanges()
    {
        Scene s;
        const Entity e = s.createEntity("e");
        s.addComponent<MeshComponent>(e, MeshHandle{1, 1, 1});
        SceneExtractor ex;
        const auto snap = ex.extract(s);
        s.setLocalTransform(e, Transform::fromTranslation({99, 0, 0}));
        QVERIFY(s.destroyEntity(e).ok());
        // The snapshot still holds the data as of extraction (render thread safety).
        QCOMPARE(snap->meshes.size(), std::size_t{1});
        QCOMPARE(snap->meshes[0].world.m[12], 0.f);
    }
    void camerasAndLightsFollowTheHierarchy()
    {
        Scene s;
        const Entity cam = s.createEntity("Camera");
        const Entity head = s.createEntity("Headlight", cam);
        s.addComponent<CameraComponent>(cam, CameraComponent{});
        s.addComponent<LightComponent>(head, LightComponent{});
        // Camera looks along -Z; moving it must move its attached light too.
        s.setLocalTransform(cam, Transform::fromTranslation({0, 0, 500}));
        SceneExtractor ex;
        auto snap = ex.extract(s);
        QCOMPARE(snap->cameras.size(), std::size_t{1});
        QCOMPARE(snap->lights.size(), std::size_t{1});
        QCOMPARE(snap->lights[0].position.z, 500.f);
        s.setLocalTransform(cam, Transform::fromTranslation({0, 0, 700}));
        snap = ex.extract(s);
        QCOMPARE(snap->lights[0].position.z, 700.f);
        QVERIFY(snap->findCamera(cam) != nullptr);
        QVERIFY(snap->findCamera(head) == nullptr);
    }
    void lightDirectionPointsTowardsTheLight()
    {
        Scene s;
        const Entity l = s.createEntity("light");
        s.addComponent<LightComponent>(l, LightComponent{});
        Transform t;
        t.rotation = quatFromAxisAngle({1, 0, 0}, radians(-90)); // light shines along local -Z -> rotated to -Y? check below
        s.setLocalTransform(l, t);
        SceneExtractor ex;
        const auto snap = ex.extract(s);
        // local +Z rotated by -90deg about X becomes +Y: the light is "above".
        QVERIFY(std::abs(snap->lights[0].directionToLight.y - 1.f) < 1e-5f);
    }
    void customComponentExtraction()
    {
        Scene s;
        const Entity a = s.createEntity("a"), b = s.createEntity("b"), hidden = s.createEntity("h");
        s.setLocalTransform(a, Transform::fromTranslation({1, 2, 3}));
        s.addComponent<LandmarkComponent>(a, LandmarkComponent{{}, 4.f});
        s.addComponent<LandmarkComponent>(b, LandmarkComponent{{}, 6.f});
        s.addComponent<LandmarkComponent>(hidden, LandmarkComponent{{}, 8.f});
        s.setVisible(hidden, false);

        SceneExtractor ex;
        ex.registerExtractor<LandmarkComponent, LandmarkItem>(
            [](const ExtractContext& ctx, const LandmarkComponent& c) {
                return LandmarkItem{ctx.entity, ctx.worldFloat(), c.radius};
            });
        const auto snap = ex.extract(s);
        QCOMPARE(snap->items<LandmarkItem>().size(), std::size_t{2});
        float sum = 0;
        for (const auto& i : snap->items<LandmarkItem>())
            sum += i.radius;
        QCOMPARE(sum, 10.f);
        QVERIFY(snap->items<Unrelated>().empty()); // never produced
    }
    void optionalExtractorCanFilter()
    {
        Scene s;
        s.addComponent<LandmarkComponent>(s.createEntity("a"), LandmarkComponent{{}, 1.f});
        s.addComponent<LandmarkComponent>(s.createEntity("b"), LandmarkComponent{{}, 9.f});
        SceneExtractor ex;
        ex.registerExtractor<LandmarkComponent, LandmarkItem>(
            [](const ExtractContext& ctx, const LandmarkComponent& c) -> std::optional<LandmarkItem> {
                if (c.radius < 5.f)
                    return std::nullopt;
                return LandmarkItem{ctx.entity, ctx.worldFloat(), c.radius};
            });
        QCOMPARE(ex.extract(s)->items<LandmarkItem>().size(), std::size_t{1});
    }
    void rendererOverrideAndLayerAreExtracted()
    {
        Scene s;
        const Entity e = s.createEntity("e");
        s.addComponent<MeshComponent>(e, MeshHandle{1, 1, 1});
        s.addComponent<RendererOverrideComponent>(e, RendererOverrideComponent{RendererId::fromName("custom")});
        s.addComponent<RenderLayerComponent>(e, RenderLayerComponent{0b100});
        SceneExtractor ex;
        const auto snap = ex.extract(s);
        QCOMPARE(snap->meshes[0].renderer, RendererId::fromName("custom"));
        QCOMPARE(snap->meshes[0].layerMask, 4u);
    }
    void renderSceneHoldsOnlySnapshots()
    {
        RenderScene rs; // starts with an empty snapshot, never a Scene
        QVERIFY(rs.meshes().empty());
        Scene s;
        s.addComponent<MeshComponent>(s.createEntity("e"), MeshHandle{1, 1, 1});
        SceneExtractor ex;
        rs.apply(ex.extract(s));
        QCOMPARE(rs.meshes().size(), std::size_t{1});
    }
    void renderViewFromCamera()
    {
        Scene s;
        const Entity cam = s.createEntity("cam");
        CameraComponent cc;
        cc.nearPlane = 1;
        cc.farPlane = 100;
        s.addComponent<CameraComponent>(cam, cc);
        s.setLocalTransform(cam, Transform::fromTranslation({0, 0, 10}));
        SceneExtractor ex;
        const auto snap = ex.extract(s);
        auto view = RenderView::fromSnapshot(*snap, cam, 640, 480, Mat4{});
        QVERIFY(view.ok());
        // origin is 10 units in front of the camera
        const Vec3 inCam = transformPoint(view.value().viewMatrix, {0, 0, 0});
        QVERIFY(std::abs(inCam.z + 10.0) < 1e-9);
        QVERIFY(!view.value().lighting.fromScene); // headlight fallback
        QVERIFY(std::abs(view.value().normalizedDepth({0, 0, 0}) - (10.0 - 1.0) / 99.0) < 1e-9);

        QCOMPARE(RenderView::fromSnapshot(*snap, s.root(), 640, 480, Mat4{}).error().code, ErrorCode::InvalidEntity);
        QCOMPARE(RenderView::fromSnapshot(*snap, cam, 0, 480, Mat4{}).error().code, ErrorCode::InvalidArgument);
    }
    void orthographicCameraIsSupported()
    {
        Scene s;
        const Entity cam = s.createEntity("cam");
        CameraComponent cc;
        cc.projection = CameraComponent::Projection::Orthographic;
        cc.orthoHeight = 50;
        s.addComponent<CameraComponent>(cam, cc);
        SceneExtractor ex;
        auto view = RenderView::fromSnapshot(*ex.extract(s), cam, 100, 100, Mat4{});
        QVERIFY(view.ok());
        const Vec4 p = view.value().projection * Vec4{25, 0, -10, 1};
        QVERIFY(std::abs(p.x / p.w - 1.0) < 1e-9); // half height 25 maps to NDC 1
    }
};

QTEST_APPLESS_MAIN(TstExtraction)
#include "tst_extraction.moc"
