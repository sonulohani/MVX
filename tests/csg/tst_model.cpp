// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// CPU-only: operand validation, transform/parent resolution, target binding and limits.

#include <QtTest>

#include <mvx/csg/CsgModel.hpp>
#include <mvx/geometry/MeshProvider.hpp>
#include <mvx/rendering/SceneExtractor.hpp>

using namespace mvx;

namespace {

struct Fixture {
    Scene scene;
    MeshLibrary meshes;
    CsgMeshValidator validator;
    MeshHandle box, sphere;
    std::vector<std::string> diagnostics;

    Fixture()
    {
        box = meshes.add(primitives::makeBox({10, 10, 10})).value();
        sphere = meshes.add(primitives::makeSphere(5.0)).value();
    }

    Entity add(const char* name, CsgComponent c, Vec3 pos = {}, MeshHandle mesh = {})
    {
        const Entity e = scene.createEntity(name);
        scene.addComponent<MeshComponent>(e, MeshComponent{mesh.isValid() ? mesh : box});
        scene.addComponent<CsgComponent>(e, c);
        scene.setLocalTransform(e, Transform::fromTranslation(pos));
        return e;
    }
    Entity base(const char* name, std::uint32_t id, Vec3 pos = {})
    {
        CsgComponent c;
        c.role = CsgRole::Base;
        c.instanceId = id;
        return add(name, c, pos);
    }
    Entity tool(const char* name, CsgRole role, std::uint32_t target, Vec3 pos = {}, std::uint32_t id = 0)
    {
        CsgComponent c;
        c.role = role;
        c.targetId = target;
        c.instanceId = id;
        return add(name, c, pos);
    }
    CsgSnapshot resolve()
    {
        diagnostics.clear();
        return resolveCsgScene(scene, meshes, validator, diagnostics);
    }
    [[nodiscard]] bool mentions(const QString& text) const
    {
        for (const auto& d : diagnostics)
            if (QString::fromStdString(d).contains(text))
                return true;
        return false;
    }
};

} // namespace

class TstCsgModel : public QObject {
    Q_OBJECT
private slots:
    // ---- operand validation ------------------------------------------------
    void primitivesAreValidOperands()
    {
        QVERIFY(validateCsgMesh(primitives::makeBox({1, 2, 3})).ok());
        { const auto r = validateCsgMesh(primitives::makeSphere(2.0)); QVERIFY2(r.ok(), r.ok() ? "" : r.error().message.c_str()); }
        { const auto r = validateCsgMesh(primitives::makeCylinder(1.0, 4.0)); QVERIFY2(r.ok(), r.ok() ? "" : r.error().message.c_str()); }
    }
    void openMeshIsRejected()
    {
        TriangleMesh m = primitives::makeBox({1, 1, 1});
        m.indices.resize(m.indices.size() - 3);
        const auto r = validateCsgMesh(m);
        QVERIFY(!r.ok());
        QVERIFY(QString::fromStdString(r.error().message).contains("closed"));
    }
    void invertedMeshIsRejected()
    {
        TriangleMesh m = primitives::makeBox({1, 1, 1});
        for (std::size_t i = 0; i < m.indices.size(); i += 3)
            std::swap(m.indices[i + 1], m.indices[i + 2]);
        const auto r = validateCsgMesh(m);
        QVERIFY(!r.ok());
        QVERIFY(QString::fromStdString(r.error().message).contains("inward"));
    }
    void inconsistentWindingIsRejected()
    {
        TriangleMesh m = primitives::makeBox({1, 1, 1});
        std::swap(m.indices[1], m.indices[2]); // flip one triangle
        QVERIFY(!validateCsgMesh(m).ok());
    }
    void nonManifoldEdgeIsRejected()
    {
        TriangleMesh m = primitives::makeBox({1, 1, 1});
        const auto extra = std::vector<std::uint32_t>(m.indices.begin(), m.indices.begin() + 3);
        m.indices.insert(m.indices.end(), extra.begin(), extra.end()); // a triangle twice
        QVERIFY(!validateCsgMesh(m).ok());
    }
    void triangleSoupIsAcceptedWhenItIsClosed()
    {
        // STL-style: every triangle owns its three vertices; positions are welded by the validator.
        const TriangleMesh box = primitives::makeBox({4, 4, 4});
        TriangleMesh soup;
        for (std::uint32_t i : box.indices) {
            soup.positions.push_back(box.positions[i]);
            soup.indices.push_back(static_cast<std::uint32_t>(soup.positions.size() - 1));
        }
        QVERIFY(soup.normals.empty()); // normal preparation is the renderer's job
        QVERIFY(validateCsgMesh(soup).ok());
    }
    void tooSmallMeshIsRejected()
    {
        TriangleMesh m;
        m.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
        m.indices = {0, 1, 2};
        QVERIFY(!validateCsgMesh(m).ok());
    }
    void validatorCachesByRevision()
    {
        Fixture f;
        QVERIFY(f.validator.check(f.meshes, f.box).empty());
        TriangleMesh open = primitives::makeBox({1, 1, 1});
        open.indices.resize(open.indices.size() - 3);
        QVERIFY(f.meshes.update(f.box, std::make_shared<TriangleMesh>(open)).ok());
        QVERIFY(!f.validator.check(f.meshes, f.box).empty()); // new revision is re-checked
    }

    // ---- scene resolution -------------------------------------------------------
    void baseWithoutToolsStillResolves()
    {
        Fixture f;
        f.base("B", 1);
        const auto s = f.resolve();
        QCOMPARE(s.bases.size(), std::size_t{1});
        QVERIFY(s.bases[0].tools.empty());
        QVERIFY(f.diagnostics.empty());
    }
    void toolsBindToTheirTargetIncludingForwardReferences()
    {
        Fixture f;
        // tools are created before the base they name
        f.tool("T1", CsgRole::Subtract, 2);
        f.tool("T2", CsgRole::Paint, 1);
        f.base("B1", 1);
        f.base("B2", 2);
        const auto s = f.resolve();
        QCOMPARE(s.bases.size(), std::size_t{2});
        for (const auto& b : s.bases) {
            QCOMPARE(b.tools.size(), std::size_t{1});
            QCOMPARE(b.tools[0].role, b.base.instanceId == 2 ? CsgRole::Subtract : CsgRole::Paint);
        }
        QVERIFY(f.diagnostics.empty());
    }
    void worldTransformsFollowSceneHierarchyAndParentId()
    {
        Fixture f;
        const Entity b = f.base("B", 1, {100, 0, 0});
        CsgComponent t;
        t.role = CsgRole::Subtract;
        t.targetId = 1;
        t.parentId = 7; // forward reference: operand 7 is created below
        const Entity tool = f.add("T", t, {0, 5, 0});
        CsgComponent holder;
        holder.role = CsgRole::Paint;
        holder.targetId = 1;
        holder.instanceId = 7;
        const Entity h = f.add("H", holder, {0, 0, 30});
        // scene hierarchy still applies: H sits under B
        QVERIFY(f.scene.setParent(h, b).ok());
        const auto s = f.resolve();
        QVERIFY2(f.diagnostics.empty(), f.diagnostics.empty() ? "" : f.diagnostics[0].c_str());
        QCOMPARE(s.bases[0].tools.size(), std::size_t{2});
        const CsgOperandItem* resolvedTool = nullptr;
        for (const auto& op : s.bases[0].tools)
            if (op.entity == tool)
                resolvedTool = &op;
        QVERIFY(resolvedTool);
        // H world = B(100,0,0) * (0,0,30); tool world = H world * (0,5,0)
        QCOMPARE(resolvedTool->world.m[12], 100.f);
        QCOMPARE(resolvedTool->world.m[13], 5.f);
        QCOMPARE(resolvedTool->world.m[14], 30.f);
    }
    void parentIdIsIndependentOfTargetId()
    {
        Fixture f;
        f.base("B1", 1, {10, 0, 0});
        f.base("B2", 2, {0, 20, 0});
        CsgComponent t;
        t.role = CsgRole::Subtract;
        t.targetId = 1;  // cuts B1 ...
        t.parentId = 2;  // ... but is placed relative to B2
        f.add("T", t, {1, 1, 1});
        const auto s = f.resolve();
        const auto& tool = s.bases[0].tools.at(0);
        QCOMPARE(tool.world.m[12], 1.f);
        QCOMPARE(tool.world.m[13], 21.f);
    }
    void parentCyclesDropTheOperands()
    {
        Fixture f;
        f.base("B", 1);
        CsgComponent a, b;
        a.role = b.role = CsgRole::Subtract;
        a.targetId = b.targetId = 1;
        a.instanceId = 10;
        a.parentId = 11;
        b.instanceId = 11;
        b.parentId = 10;
        f.add("A", a);
        f.add("B2", b);
        const auto s = f.resolve();
        QVERIFY(s.bases[0].tools.empty());
        QVERIFY(f.mentions("cycle"));
        QCOMPARE(f.diagnostics.size(), std::size_t{2});
    }
    void unknownParentAndTargetAreDroppedAndReported()
    {
        Fixture f;
        f.base("B", 1);
        CsgComponent badParent;
        badParent.role = CsgRole::Subtract;
        badParent.targetId = 1;
        badParent.parentId = 99;
        f.add("BadParent", badParent);
        f.tool("NoTarget", CsgRole::Subtract, 42);
        f.tool("ZeroTarget", CsgRole::Paint, 0);
        f.tool("Good", CsgRole::Subtract, 1);
        const auto s = f.resolve(); // the scene update continues
        QCOMPARE(s.bases.size(), std::size_t{1});
        QCOMPARE(s.bases[0].tools.size(), std::size_t{1});
        QCOMPARE(f.diagnostics.size(), std::size_t{3});
        QVERIFY(f.mentions("BadParent"));
        QVERIFY(f.mentions("NoTarget"));
        QVERIFY(f.mentions("ZeroTarget"));
    }
    void toolTargetingAToolIsInvalid()
    {
        Fixture f;
        f.base("B", 1);
        f.tool("T", CsgRole::Subtract, 1, {}, 5);
        f.tool("T2", CsgRole::Subtract, 5); // chains of Boolean operations are out of scope
        const auto s = f.resolve();
        QCOMPARE(s.bases[0].tools.size(), std::size_t{1});
        QVERIFY(f.mentions("T2"));
    }
    void duplicateAndMissingBaseIdsAreDropped()
    {
        Fixture f;
        f.base("First", 1);
        f.base("Duplicate", 1);
        f.base("NoId", 0);
        const auto s = f.resolve();
        QCOMPARE(s.bases.size(), std::size_t{1});
        QCOMPARE(f.diagnostics.size(), std::size_t{2});
        QVERIFY(f.mentions("already used"));
        QVERIFY(f.mentions("non-zero"));
    }
    void invalidMeshesAreDroppedWithTheirReason()
    {
        Fixture f;
        TriangleMesh open = primitives::makeBox({1, 1, 1});
        open.indices.resize(open.indices.size() - 3);
        const MeshHandle openHandle = f.meshes.add(open).value();
        f.base("B", 1);
        CsgComponent c;
        c.role = CsgRole::Subtract;
        c.targetId = 1;
        f.add("Leaky", c, {}, openHandle);
        CsgComponent noMesh = c;
        const Entity e = f.scene.createEntity("NoMesh");
        f.scene.addComponent<CsgComponent>(e, noMesh);
        const auto s = f.resolve();
        QVERIFY(s.bases[0].tools.empty());
        QVERIFY(f.mentions("Leaky"));
        QVERIFY(f.mentions("not closed"));
        QVERIFY(f.mentions("MeshComponent"));
    }
    void invalidBaseIsDroppedAndItsToolsReported()
    {
        Fixture f;
        TriangleMesh open = primitives::makeBox({1, 1, 1});
        open.indices.resize(open.indices.size() - 3);
        CsgComponent c;
        c.role = CsgRole::Base;
        c.instanceId = 1;
        f.add("BadBase", c, {}, f.meshes.add(open).value());
        f.tool("T", CsgRole::Subtract, 1);
        const auto s = f.resolve();
        QVERIFY(s.bases.empty());
        QVERIFY(f.mentions("BadBase"));
        QVERIFY(f.mentions("target id 1"));
    }
    void fifteenToolsPerBase()
    {
        Fixture f;
        f.base("B", 1);
        for (int i = 0; i < 17; ++i)
            f.tool("T", i % 2 ? CsgRole::Subtract : CsgRole::Paint, 1);
        const auto s = f.resolve();
        QCOMPARE(s.bases[0].tools.size(), std::size_t(csg::kMaxToolsPerBase));
        QCOMPARE(f.diagnostics.size(), std::size_t{2});
        QVERIFY(f.mentions("more than 15 tools"));
    }
    void eightBasesPerView()
    {
        Fixture f;
        for (std::uint32_t i = 1; i <= 10; ++i)
            f.base("B", i);
        const auto s = f.resolve();
        QCOMPARE(s.bases.size(), std::size_t(csg::kMaxBasesPerView));
        QCOMPARE(f.diagnostics.size(), std::size_t{2});
        QVERIFY(f.mentions("more than 8 bases"));
    }
    void thirtyTwoOperandsPerView()
    {
        Fixture f;
        for (std::uint32_t b = 1; b <= 3; ++b) {
            f.base("B", b);
            for (int i = 0; i < 15; ++i)
                f.tool("T", CsgRole::Subtract, b);
        }
        const auto s = f.resolve();
        std::size_t operands = 0;
        for (const auto& b : s.bases)
            operands += 1 + b.tools.size();
        QCOMPARE(operands, std::size_t(csg::kMaxOperandsPerView));
        QVERIFY(f.mentions("more than 32 operands"));
        QVERIFY(!f.diagnostics.empty());
    }
    void invisibleToolsAreInactiveAndInvisibleOrTransparentBasesAreHidden()
    {
        Fixture f;
        const Entity b = f.base("B", 1);
        const Entity t = f.tool("T", CsgRole::Subtract, 1);
        const Entity hiddenBase = f.base("Hidden", 2);
        const Entity clear = f.base("Clear", 3);
        f.tool("OfHidden", CsgRole::Paint, 2);
        MaterialComponent m;
        m.opacity = 0.0f;
        f.scene.addComponent<MaterialComponent>(clear, m);
        f.scene.setVisible(t, false);
        f.scene.setVisible(hiddenBase, false);
        f.scene.setVisible(f.tool("InvisibleOrphan", CsgRole::Subtract, 77), false); // invalid, but inactive
        auto s = f.resolve();
        QCOMPARE(s.bases.size(), std::size_t{1}); // Hidden (invisible) and Clear (opacity 0) are gone
        QVERIFY(s.bases[0].tools.empty());
        QVERIFY2(f.diagnostics.empty(), "hidden operands are inactive, not errors");
        f.scene.setVisible(t, true);
        s = f.resolve();
        QCOMPARE(s.bases[0].tools.size(), std::size_t{1});
        f.scene.setVisible(b, false); // hiding the parent chain hides the subtree
        QVERIFY(f.resolve().bases.empty());
    }
    void materialsCarryOver()
    {
        Fixture f;
        const Entity b = f.base("B", 1);
        const Entity t = f.tool("T", CsgRole::Subtract, 1);
        MaterialComponent bm;
        bm.baseColor = {1, 0, 0, 1};
        bm.opacity = 0.5f;
        bm.ambient = 0.3f;
        bm.shininess = 10.f;
        f.scene.addComponent<MaterialComponent>(b, bm);
        RenderPropertiesComponent rp;
        rp.opacity = 0.5f;
        f.scene.addComponent<RenderPropertiesComponent>(b, rp);
        MaterialComponent tm;
        tm.baseColor = {0, 1, 0, 1};
        f.scene.addComponent<MaterialComponent>(t, tm);
        f.scene.patchComponent<CsgComponent>(t, [](CsgComponent& c) { c.colorCutFaces = true; });
        f.scene.patchComponent<CsgComponent>(b, [](CsgComponent& c) { c.surfaceMode = CsgSurfaceMode::All; });
        const auto s = f.resolve();
        QCOMPARE(s.bases[0].opacity, 0.25f);
        QCOMPARE(s.bases[0].ambient, 0.3f);
        QCOMPARE(s.bases[0].shininess, 10.f);
        QCOMPARE(s.bases[0].mode, CsgSurfaceMode::All);
        QCOMPARE(s.bases[0].base.color.x, 1.f);
        QCOMPARE(s.bases[0].tools[0].color.y, 1.f);
        QVERIFY(s.bases[0].tools[0].colorCutFaces);
    }
    void settingsAreClamped()
    {
        Fixture f;
        f.base("B", 1);
        CsgSettingsComponent st;
        st.maxLayers = 100;
        st.fragmentsPerPixel = 0;
        f.scene.addComponent<CsgSettingsComponent>(f.scene.createEntity("S"), st);
        const auto s = f.resolve();
        QCOMPARE(s.maxLayers, csg::kMaxLayers);
        QCOMPARE(s.fragmentsPerPixel, csg::kMinFragmentsPerPixel);
        Fixture g;
        g.base("B", 1);
        QCOMPARE(g.resolve().maxLayers, csg::kDefaultLayers);
        QCOMPARE(g.resolve().fragmentsPerPixel, csg::kDefaultFragmentsPerPixel);
    }
    void sceneExtractorRemovesOperandsFromTheOrdinaryMeshList()
    {
        Fixture f;
        f.base("B", 1);
        f.tool("T", CsgRole::Subtract, 1);
        const Entity plain = f.scene.createEntity("Plain");
        f.scene.addComponent<MeshComponent>(plain, MeshComponent{f.box});
        SceneExtractor ex;
        auto provider = std::shared_ptr<IMeshProvider>(&f.meshes, [](IMeshProvider*) {});
        ex.registerSceneExtractor(csgSceneExtractor(provider));
        const auto snap = ex.extract(f.scene);
        QCOMPARE(snap->meshes.size(), std::size_t{1});
        QCOMPARE(snap->meshes[0].entity, plain);
        QCOMPARE(snap->items<CsgSnapshot>().size(), std::size_t{1});
        QVERIFY(snap->diagnostics.empty());
    }
    void sceneExtractorReportsDiagnosticsInTheSnapshot()
    {
        Fixture f;
        f.base("B", 1);
        f.tool("Orphan", CsgRole::Subtract, 9);
        SceneExtractor ex;
        auto provider = std::shared_ptr<IMeshProvider>(&f.meshes, [](IMeshProvider*) {});
        ex.registerSceneExtractor(csgSceneExtractor(provider));
        const auto snap = ex.extract(f.scene);
        QCOMPARE(snap->diagnostics.size(), std::size_t{1});
        QCOMPARE(snap->items<CsgSnapshot>().front().bases.size(), std::size_t{1}); // the update went on
    }
    void sceneWithoutCsgExtractsNothing()
    {
        Fixture f;
        SceneExtractor ex;
        auto provider = std::shared_ptr<IMeshProvider>(&f.meshes, [](IMeshProvider*) {});
        ex.registerSceneExtractor(csgSceneExtractor(provider));
        QVERIFY(ex.extract(f.scene)->items<CsgSnapshot>().empty());
    }
};

QTEST_APPLESS_MAIN(TstCsgModel)
#include "tst_model.moc"
