// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// CPU-only: scene snapshot extraction, including application-defined components.

#include <QtTest>

#include <cstring>
#include <random>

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
struct TagComponent {
    int value = 0;
};
struct TagItem {
    Entity entity;
    int value = 0;
    Mat4f world;
};

template<class T>
bool bytesEqual(const T& a, const T& b)
{
    return std::memcmp(&a, &b, sizeof(T)) == 0;
}
bool same(const MeshItem& a, const MeshItem& b)
{
    return a.entity == b.entity && a.mesh == b.mesh && bytesEqual(a.worldDouble, b.worldDouble) &&
           bytesEqual(a.world, b.world) && bytesEqual(a.baseColor, b.baseColor) && a.opacity == b.opacity &&
           a.ambient == b.ambient && a.diffuse == b.diffuse && a.specular == b.specular && a.shininess == b.shininess &&
           a.shading == b.shading && a.wireframe == b.wireframe && a.doubleSided == b.doubleSided &&
           a.depthTest == b.depthTest && a.depthWrite == b.depthWrite && a.priority == b.priority &&
           a.layerMask == b.layerMask && a.renderer == b.renderer;
}
bool same(const LightItem& a, const LightItem& b)
{
    return a.entity == b.entity && a.type == b.type && bytesEqual(a.directionToLight, b.directionToLight) &&
           bytesEqual(a.position, b.position) && bytesEqual(a.color, b.color);
}
bool same(const CameraItem& a, const CameraItem& b)
{
    return a.entity == b.entity && bytesEqual(a.world, b.world) && a.camera.fovY == b.camera.fovY &&
           a.camera.nearPlane == b.camera.nearPlane && a.camera.farPlane == b.camera.farPlane;
}
bool same(const TagItem& a, const TagItem& b)
{
    return a.entity == b.entity && a.value == b.value && bytesEqual(a.world, b.world);
}
template<class T>
bool sameVec(const std::vector<T>& a, const std::vector<T>& b)
{
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (!same(a[i], b[i]))
            return false;
    return true;
}
bool sameSnapshot(const SceneRenderData& a, const SceneRenderData& b)
{
    return sameVec(a.meshes, b.meshes) && sameVec(a.lights, b.lights) && sameVec(a.cameras, b.cameras) &&
           sameVec(a.items<TagItem>(), b.items<TagItem>());
}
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

    // ---- incremental extraction -------------------------------------------------------------------
    void incrementalExtractionReusesCleanEntities()
    {
        Scene s;
        std::vector<Entity> ents;
        for (int i = 0; i < 50; ++i) {
            const Entity e = s.createEntity("m");
            s.setLocalTransform(e, Transform::fromTranslation({double(i), 0, 0}));
            s.addComponent<MeshComponent>(e, MeshHandle{1, 1, 1});
            ents.push_back(e);
        }
        SceneExtractor ex;
        ExtractionState st;
        auto snap = ex.extract(s, st, s.commit());
        QVERIFY(!st.lastStats().incremental);               // first extraction is a full one
        QCOMPARE(snap->meshes.size(), std::size_t{50});

        s.setLocalTransform(ents[7], Transform::fromTranslation({0, 9, 0}));
        snap = ex.extract(s, st, s.commit());
        QVERIFY(st.lastStats().incremental);
        QCOMPARE(st.lastStats().extractedItems, std::size_t{1});
        QCOMPARE(st.lastStats().reusedItems, std::size_t{49});
        for (const MeshItem& m : snap->meshes)
            if (m.entity == ents[7])
                QCOMPARE(m.world.m[13], 9.f);

        snap = ex.extract(s, st, s.commit());               // nothing changed
        QCOMPARE(st.lastStats().extractedItems, std::size_t{0});
        QVERIFY(sameSnapshot(*snap, *ex.extract(s)));
    }
    void incrementalExtractionRedoesDescendantsOfAChangedParent()
    {
        Scene s;
        const Entity parent = s.createEntity("p");
        const Entity child = s.createEntity("c", parent);
        const Entity other = s.createEntity("o");
        for (Entity e : {child, other})
            s.addComponent<MeshComponent>(e, MeshHandle{1, 1, 1});
        SceneExtractor ex;
        ExtractionState st;
        (void)ex.extract(s, st, s.commit());
        s.setLocalTransform(parent, Transform::fromTranslation({5, 0, 0}));
        auto snap = ex.extract(s, st, s.commit());
        QCOMPARE(st.lastStats().extractedItems, std::size_t{1});   // only the child
        QCOMPARE(st.lastStats().reusedItems, std::size_t{1});
        QVERIFY(sameSnapshot(*snap, *ex.extract(s)));
        s.setVisible(parent, false);                                // hides the child
        snap = ex.extract(s, st, s.commit());
        QCOMPARE(snap->meshes.size(), std::size_t{1});
        QVERIFY(sameSnapshot(*snap, *ex.extract(s)));
    }
    void incrementalFallsBackWhenTheChangeChainBreaks()
    {
        Scene s;
        const Entity e = s.createEntity("m");
        s.addComponent<MeshComponent>(e, MeshHandle{1, 1, 1});
        SceneExtractor ex;
        ExtractionState st;
        (void)ex.extract(s, st, s.commit());
        s.setLocalTransform(e, Transform::fromTranslation({1, 0, 0}));
        (void)s.commit();                                           // a foreign commit swallows the change
        s.setLocalTransform(e, Transform::fromTranslation({2, 0, 0}));
        const auto snap = ex.extract(s, st, s.commit());
        QVERIFY(!st.lastStats().incremental);                       // detected: full extraction, still correct
        QCOMPARE(snap->meshes[0].world.m[12], 2.f);
    }
    void incrementalCustomExtractorsReuseAndOptOut()
    {
        int calls = 0, alwaysCalls = 0;
        SceneExtractor ex;
        ex.registerExtractor<TagComponent, TagItem>([&](const ExtractContext& c, const TagComponent& t) {
            ++calls;
            return TagItem{c.entity, t.value, c.worldFloat()};
        });
        ex.registerExtractor<LandmarkComponent, LandmarkItem>(
            [&](const ExtractContext& c, const LandmarkComponent& l) {
                ++alwaysCalls;
                return LandmarkItem{c.entity, c.worldFloat(), l.radius};
            },
            ExtractMode::EveryExtraction);
        Scene s;
        std::vector<Entity> ents;
        for (int i = 0; i < 10; ++i) {
            const Entity e = s.createEntity("t");
            s.addComponent<TagComponent>(e, TagComponent{i});
            s.addComponent<LandmarkComponent>(e, LandmarkComponent{});
            ents.push_back(e);
        }
        ExtractionState st;
        (void)ex.extract(s, st, s.commit());
        QCOMPARE(calls, 10);
        QCOMPARE(alwaysCalls, 10);
        s.patchComponent<TagComponent>(ents[3], [](TagComponent& t) { t.value = 99; });
        const auto snap = ex.extract(s, st, s.commit());
        QCOMPARE(calls, 11);                 // only the changed entity
        QCOMPARE(alwaysCalls, 20);           // opted out: every entity again
        for (const TagItem& t : snap->items<TagItem>())
            if (t.entity == ents[3])
                QCOMPARE(t.value, 99);
    }
    void incrementalMatchesFullExtractionUnderRandomEdits()
    {
        SceneExtractor ex;
        ex.registerExtractor<TagComponent, TagItem>([](const ExtractContext& c, const TagComponent& t) {
            return TagItem{c.entity, t.value, c.worldFloat()};
        });
        // Like CSG: a whole-scene extractor that edits the built-in items afterwards.
        ex.registerSceneExtractor([](const Scene& scene, SceneRenderData& out) {
            std::erase_if(out.meshes, [&](const MeshItem& m) {
                const auto* t = scene.tryGetComponent<TagComponent>(m.entity);
                return t && t->value % 2 == 1;
            });
        });
        for (unsigned seed = 1; seed <= 8; ++seed) {
            std::mt19937 rng(seed);
            auto rnd = [&](int n) { return int(rng() % unsigned(n)); };
            Scene s;
            std::vector<Entity> live;
            live.push_back(s.createEntity("e0"));
            ExtractionState st;
            for (int step = 0; step < 250; ++step) {
                const int ops = 1 + rnd(4);
                for (int o = 0; o < ops; ++o) {
                    const Entity e = live[std::size_t(rnd(int(live.size())))];
                    switch (rnd(12)) {
                    case 0: case 1: live.push_back(s.createEntity("n", rnd(2) ? e : Entity{})); break;
                    case 2: s.setLocalTransform(e, Transform::fromTranslation({double(rnd(50)), double(rnd(50)), 0})); break;
                    case 3: s.setVisible(e, rnd(3) != 0); break;
                    case 4: s.addComponent<MeshComponent>(e, MeshHandle{std::uint32_t(1 + rnd(3)), 1, 1}); break;
                    case 5: s.removeComponent<MeshComponent>(e); break;
                    case 6: s.addComponent<TagComponent>(e, TagComponent{rnd(1000)}); break;
                    case 7: s.removeComponent<TagComponent>(e); break;
                    case 8: {
                        MaterialComponent m;
                        m.opacity = float(rnd(10)) / 10.f;
                        s.addComponent<MaterialComponent>(e, m);
                        break;
                    }
                    case 9: s.addComponent<LightComponent>(e, LightComponent{}); break;
                    case 10: s.addComponent<CameraComponent>(e, CameraComponent{}); break;
                    case 11: {
                        if (live.size() > 3 && e != s.root()) {
                            const Entity other = live[std::size_t(rnd(int(live.size())))];
                            if (rnd(2)) {
                                (void)s.setParent(e, other);   // may be refused (cycle): that is fine
                            } else if (s.destroyEntity(e).ok()) {
                                std::erase_if(live, [&](Entity x) { return !s.isValid(x); });
                            }
                        }
                        break;
                    }
                    }
                }
                if (rnd(4) != 0 || step % 7 == 0) {   // sometimes let several windows of edits accumulate
                    const auto inc = ex.extract(s, st, s.commit());
                    const auto full = ex.extract(s);
                    QVERIFY2(sameSnapshot(*inc, *full), qPrintable(QString("seed %1 step %2").arg(seed).arg(step)));
                }
            }
        }
    }
};

QTEST_APPLESS_MAIN(TstExtraction)
#include "tst_extraction.moc"
