// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <QtTest>

#include <unordered_set>

#include <mvx/scene/Scene.hpp>

using namespace mvx;

namespace {
struct SurgicalInstrumentComponent {
    MeshHandle mesh;
    bool trackingEnabled = true;
    bool showTrajectory = false;
    float shaftLength = 150.0f;
};
struct PlainCounter { int value = 0; };
struct TagComponent {};

bool near(const Vec3& a, const Vec3& b, double eps = 1e-9)
{
    return length(a - b) < eps;
}
} // namespace

class TstScene : public QObject {
    Q_OBJECT
private slots:
    // ---- entities --------------------------------------------------------
    void worldRootExists()
    {
        Scene s;
        QVERIFY(s.isValid(s.root()));
        QCOMPARE(QString::fromUtf8(s.name(s.root()).data(), int(s.name(s.root()).size())), QString("World"));
        QVERIFY(s.getParent(s.root()).isNull());
        QCOMPARE(s.entityCount(), std::size_t{1});
    }
    void createEntityDefaultsToRoot()
    {
        Scene s;
        const Entity e = s.createEntity("A");
        QCOMPARE(s.getParent(e), s.root());
        QCOMPARE(s.getChildren(s.root()), std::vector<Entity>{e});
        QCOMPARE(s.entityCount(), std::size_t{2});
    }
    void nullAndInvalidEntities()
    {
        Scene s;
        QVERIFY(!s.isValid(Entity{}));
        QVERIFY(s.createEntity("x", Entity{5, s.id()}).isNull()); // invalid parent
        QVERIFY(!s.setName(Entity{}, "n"));
        QVERIFY(!s.hasComponent<MeshComponent>(Entity{}));
        QVERIFY(s.tryGetComponent<MeshComponent>(Entity{}) == nullptr);
    }
    void staleHandleDetectedAfterSlotReuse()
    {
        Scene s;
        const Entity a = s.createEntity("a");
        QVERIFY(s.destroyEntity(a).ok());
        QVERIFY(!s.isValid(a));
        const Entity b = s.createEntity("b"); // EnTT recycles the index with a new version
        QCOMPARE(b.id & 0xFFFFF, a.id & 0xFFFFF);
        QVERIFY(b != a);
        QVERIFY(!s.isValid(a));
        QVERIFY(s.isValid(b));
    }
    void foreignEntityRejected()
    {
        Scene s1, s2;
        const Entity e1 = s1.createEntity("e");
        QVERIFY(!s2.isValid(e1));
        QVERIFY(!s2.setName(e1, "x"));
        QVERIFY(!s2.addComponent<MeshComponent>(e1));
        QVERIFY(!s2.setParent(s2.createEntity("m"), e1).ok());
    }
    void entityIsHashableAndComparable()
    {
        Scene s;
        const Entity a = s.createEntity(), b = s.createEntity();
        std::unordered_set<Entity> set{a, b, a};
        QCOMPARE(set.size(), std::size_t{2});
        QVERIFY(a != b);
    }
    void names()
    {
        Scene s;
        const Entity e = s.createEntity("Femur");
        QCOMPARE(s.findByName("Femur"), e);
        QVERIFY(s.setName(e, "Tibia"));
        QVERIFY(s.findByName("Femur").isNull());
        QCOMPARE(s.findByName("Tibia"), e);
    }

    // ---- hierarchy -------------------------------------------------------
    void childrenKeepCreationOrder()
    {
        Scene s;
        const Entity p = s.createEntity("p");
        const Entity a = s.createEntity("a", p), b = s.createEntity("b", p), c = s.createEntity("c", p);
        QCOMPARE(s.getChildren(p), (std::vector<Entity>{a, b, c}));
        QVERIFY(s.validateHierarchy().ok());
    }
    void traversalIsPreOrder()
    {
        Scene s;
        const Entity patient = s.createEntity("Patient");
        const Entity femur = s.createEntity("Femur", patient);
        const Entity implant = s.createEntity("Implant", femur);
        const Entity tibia = s.createEntity("Tibia", patient);
        std::vector<Entity> order;
        s.forEachDescendant(s.root(), [&](Entity e) { order.push_back(e); });
        QCOMPARE(order, (std::vector<Entity>{patient, femur, implant, tibia}));
        QVERIFY(s.isAncestorOf(patient, implant));
        QVERIFY(!s.isAncestorOf(tibia, implant));
    }
    void cycleDetection()
    {
        Scene s;
        const Entity a = s.createEntity("a");
        const Entity b = s.createEntity("b", a);
        const Entity c = s.createEntity("c", b);
        auto r = s.setParent(a, c);
        QVERIFY(!r.ok());
        QCOMPARE(r.error().code, ErrorCode::HierarchyViolation);
        QVERIFY(!s.setParent(a, a).ok());
        QVERIFY(s.validateHierarchy().ok());
        QCOMPARE(s.getParent(a), s.root()); // unchanged
    }
    void rootCannotBeMovedOrDestroyed()
    {
        Scene s;
        const Entity a = s.createEntity("a");
        QVERIFY(!s.setParent(s.root(), a).ok());
        QVERIFY(!s.destroyEntity(s.root()).ok());
        QVERIFY(s.isValid(s.root()));
    }
    void reparentKeepLocalChangesWorld()
    {
        Scene s;
        const Entity p1 = s.createEntity("p1"), p2 = s.createEntity("p2"), c = s.createEntity("c", p1);
        s.setLocalTransform(p1, Transform::fromTranslation({10, 0, 0}));
        s.setLocalTransform(p2, Transform::fromTranslation({0, 5, 0}));
        s.setLocalTransform(c, Transform::fromTranslation({1, 0, 0}));
        QVERIFY(near(transformPoint(s.getWorldTransform(c), {}), {11, 0, 0}));
        QVERIFY(s.setParent(c, p2, ReparentMode::KeepLocal).ok());
        QVERIFY(near(transformPoint(s.getWorldTransform(c), {}), {1, 5, 0}));
        QVERIFY(s.validateHierarchy().ok());
    }
    void reparentKeepWorldPreservesWorld()
    {
        Scene s;
        const Entity p1 = s.createEntity("p1"), p2 = s.createEntity("p2"), c = s.createEntity("c", p1);
        Transform t1;
        t1.translation = {10, 0, 0};
        t1.rotation = quatFromAxisAngle({0, 0, 1}, radians(90));
        t1.scale = {2, 2, 2};
        s.setLocalTransform(p1, t1);
        Transform t2;
        t2.translation = {-3, 4, 1};
        t2.rotation = quatFromAxisAngle({1, 0, 0}, radians(30));
        s.setLocalTransform(p2, t2);
        s.setLocalTransform(c, Transform::fromTranslation({1, 2, 3}));
        const Mat4 before = s.getWorldTransform(c);
        QVERIFY(s.setParent(c, p2, ReparentMode::KeepWorld).ok());
        QVERIFY(nearlyEqual(s.getWorldTransform(c), before, 1e-9));
    }
    void reparentKeepWorldFailsOnShearWithoutSideEffects()
    {
        Scene s;
        const Entity p1 = s.createEntity("p1"), p2 = s.createEntity("p2"), c = s.createEntity("c", p1);
        Transform t;
        t.scale = {1, 4, 1};
        s.setLocalTransform(p2, t); // non-uniform scale parent
        Transform rotated;
        rotated.rotation = quatFromAxisAngle({0, 0, 1}, radians(45));
        s.setLocalTransform(c, rotated);
        auto r = s.setParent(c, p2, ReparentMode::KeepWorld);
        // inverse(p2 world) * c world has shear -> must be refused, not silently altered
        QVERIFY(!r.ok());
        QCOMPARE(s.getParent(c), p1);
        QVERIFY(s.validateHierarchy().ok());
    }
    void destroyPolicies()
    {
        Scene s;
        const Entity p = s.createEntity("p"), c = s.createEntity("c", p), g = s.createEntity("g", c);

        auto rej = s.destroyEntity(p, DestroyPolicy::RejectIfHasChildren);
        QVERIFY(!rej.ok());
        QCOMPARE(rej.error().code, ErrorCode::NotEmpty);
        QVERIFY(s.isValid(p));

        s.setLocalTransform(p, Transform::fromTranslation({5, 0, 0}));
        s.setLocalTransform(c, Transform::fromTranslation({0, 7, 0}));
        const Mat4 childWorld = s.getWorldTransform(c);
        QVERIFY(s.destroyEntity(p, DestroyPolicy::ReparentChildren).ok());
        QVERIFY(!s.isValid(p));
        QVERIFY(s.isValid(c));
        QCOMPARE(s.getParent(c), s.root());
        QVERIFY(nearlyEqual(s.getWorldTransform(c), childWorld));
        QVERIFY(s.validateHierarchy().ok());

        QVERIFY(s.destroyEntity(c, DestroyPolicy::DestroyDescendants).ok());
        QVERIFY(!s.isValid(c));
        QVERIFY(!s.isValid(g));
        QCOMPARE(s.entityCount(), std::size_t{1});
        QVERIFY(s.validateHierarchy().ok());
    }
    void destroyMiddleSiblingKeepsList()
    {
        Scene s;
        const Entity p = s.createEntity("p");
        const Entity a = s.createEntity("a", p), b = s.createEntity("b", p), c = s.createEntity("c", p);
        QVERIFY(s.destroyEntity(b).ok());
        QCOMPARE(s.getChildren(p), (std::vector<Entity>{a, c}));
        QVERIFY(s.destroyEntity(c).ok());
        QCOMPARE(s.getChildren(p), (std::vector<Entity>{a}));
        QVERIFY(s.validateHierarchy().ok());
    }

    // ---- transforms --------------------------------------------------------
    void hierarchicalTransformPropagation()
    {
        Scene s;
        const Entity patient = s.createEntity("Patient");
        const Entity femur = s.createEntity("Femur", patient);
        const Entity implant = s.createEntity("Implant", femur);
        s.setLocalTransform(patient, Transform::fromTranslation({100, 0, 0}));
        Transform f;
        f.rotation = quatFromAxisAngle({0, 0, 1}, radians(90));
        s.setLocalTransform(femur, f);
        s.setLocalTransform(implant, Transform::fromTranslation({10, 0, 0}));
        // implant local (10,0,0) -> rotated 90deg about Z -> (0,10,0) -> + patient (100,0,0)
        QVERIFY(near(transformPoint(s.getWorldTransform(implant), {}), {100, 10, 0}));
        s.commit();
        QVERIFY(near(transformPoint(s.getWorldTransform(implant), {}), {100, 10, 0})); // cached path agrees
        // Moving the patient moves everything below it.
        s.setLocalTransform(patient, Transform::fromTranslation({0, 0, 50}));
        QVERIFY(near(transformPoint(s.getWorldTransform(implant), {}), {0, 10, 50}));
        s.commit();
        QVERIFY(near(transformPoint(s.getWorldTransform(implant), {}), {0, 10, 50}));
    }
    void worldMatrixIsParentTimesLocal()
    {
        Scene s;
        const Entity p = s.createEntity("p"), c = s.createEntity("c", p);
        Transform tp;
        tp.translation = {1, 2, 3};
        tp.rotation = quatFromAxisAngle({0, 1, 0}, radians(33));
        tp.scale = {2, 2, 2};
        Transform tc;
        tc.translation = {-4, 5, 6};
        tc.rotation = quatFromAxisAngle({1, 0, 0}, radians(10));
        s.setLocalTransform(p, tp);
        s.setLocalTransform(c, tc);
        QVERIFY(nearlyEqual(s.getWorldTransform(c), tp.toMatrix() * tc.toMatrix(), 1e-12));
    }
    void onlyAffectedSubtreesAreRecomputed()
    {
        Scene s;
        const Entity a = s.createEntity("a"), b = s.createEntity("b");
        const Entity a1 = s.createEntity("a1", a), b1 = s.createEntity("b1", b);
        s.commit();
        const auto bVersion = s.getComponent<TransformComponent>(b1).version;
        s.setLocalTransform(a, Transform::fromTranslation({1, 0, 0}));
        QVERIFY(s.getComponent<TransformComponent>(a).worldDirty);
        QVERIFY(s.getComponent<TransformComponent>(a1).worldDirty);
        QVERIFY(!s.getComponent<TransformComponent>(b).worldDirty);   // untouched subtree stays clean
        QVERIFY(!s.getComponent<TransformComponent>(b1).worldDirty);
        s.commit();
        QVERIFY(!s.getComponent<TransformComponent>(a1).worldDirty);
        QCOMPARE(s.getComponent<TransformComponent>(b1).version, bVersion);
    }
    void dirtyChildUnderCleanParentIsUpdated()
    {
        Scene s;
        const Entity p = s.createEntity("p");
        s.setLocalTransform(p, Transform::fromTranslation({1, 0, 0}));
        s.commit();
        const Entity c = s.createEntity("c", p); // new dirty node under a clean parent
        s.setLocalTransform(c, Transform::fromTranslation({0, 2, 0}));
        s.commit();
        QVERIFY(!s.getComponent<TransformComponent>(c).worldDirty);
        QVERIFY(near(transformPoint(s.getComponent<TransformComponent>(c).world, {}), {1, 2, 0}));
    }
    void deepChainStaysConsistent()
    {
        Scene s;
        Entity prev = s.root();
        std::vector<Entity> chain;
        for (int i = 0; i < 200; ++i) {
            prev = s.createEntity("n", prev);
            s.setLocalTransform(prev, Transform::fromTranslation({1, 0, 0}));
            chain.push_back(prev);
        }
        s.commit();
        QVERIFY(near(transformPoint(s.getWorldTransform(chain.back()), {}), {200, 0, 0}));
        s.setLocalTransform(chain[0], Transform::fromTranslation({-1, 0, 0}));
        QVERIFY(near(transformPoint(s.getWorldTransform(chain.back()), {}), {198, 0, 0}));
    }

    // ---- visibility --------------------------------------------------------
    void hierarchicalVisibility()
    {
        Scene s;
        const Entity p = s.createEntity("p"), c = s.createEntity("c", p);
        QVERIFY(s.isEffectivelyVisible(c));
        s.setVisible(p, false);
        QVERIFY(s.isVisible(c));
        QVERIFY(!s.isEffectivelyVisible(c));
        int visited = 0;
        s.forEachVisible([&](Entity, const Mat4&) { ++visited; });
        QCOMPARE(visited, 1); // root only
        s.setVisible(p, true);
        visited = 0;
        s.forEachVisible([&](Entity, const Mat4&) { ++visited; });
        QCOMPARE(visited, 3);
    }
    void forEachVisibleReportsWorldTransforms()
    {
        Scene s;
        const Entity p = s.createEntity("p"), c = s.createEntity("c", p);
        s.setLocalTransform(p, Transform::fromTranslation({1, 0, 0}));
        s.setLocalTransform(c, Transform::fromTranslation({0, 1, 0}));
        // Before and after commit (dirty vs cached path) must agree.
        for (int pass = 0; pass < 2; ++pass) {
            Vec3 seen;
            s.forEachVisible([&](Entity e, const Mat4& w) {
                if (e == c)
                    seen = transformPoint(w, {});
            });
            QVERIFY(near(seen, {1, 1, 0}));
            s.commit();
        }
    }

    // ---- components --------------------------------------------------------
    void builtinComponents()
    {
        Scene s;
        const Entity e = s.createEntity("mesh");
        MeshHandle h{3, 1, 9};
        QVERIFY(s.addComponent<MeshComponent>(e, h)); // aggregate init from a handle
        QVERIFY(s.hasComponent<MeshComponent>(e));
        QCOMPARE(s.getComponent<MeshComponent>(e).mesh, h);
        QVERIFY(s.removeComponent<MeshComponent>(e));
        QVERIFY(!s.hasComponent<MeshComponent>(e));
        QVERIFY(!s.removeComponent<MeshComponent>(e));
    }
    void customApplicationComponent()
    {
        Scene s;
        const Entity instrument = s.createEntity("Instrument");
        SurgicalInstrumentComponent data;
        data.shaftLength = 120.f;
        QVERIFY(s.addComponent<SurgicalInstrumentComponent>(instrument, data));
        QCOMPARE(s.getComponent<SurgicalInstrumentComponent>(instrument).shaftLength, 120.f);
        QVERIFY(s.patchComponent<SurgicalInstrumentComponent>(instrument, [](auto& c) { c.showTrajectory = true; }));
        QVERIFY(s.getComponent<SurgicalInstrumentComponent>(instrument).showTrajectory);
    }
    void tagComponents()
    {
        Scene s;
        const Entity e = s.createEntity();
        QVERIFY(s.addComponent<TagComponent>(e));
        QVERIFY(s.hasComponent<TagComponent>(e));
    }
    void typedQueries()
    {
        Scene s;
        const Entity a = s.createEntity("a"), b = s.createEntity("b"), c = s.createEntity("c");
        s.addComponent<MeshComponent>(a, MeshHandle{1, 1, 1});
        s.addComponent<MeshComponent>(b, MeshHandle{2, 1, 1});
        s.addComponent<PlainCounter>(b, PlainCounter{7});
        s.addComponent<PlainCounter>(c, PlainCounter{9});
        int both = 0, meshOnly = 0;
        s.each<MeshComponent, PlainCounter>([&](Entity e, const MeshComponent&, const PlainCounter& pc) {
            QCOMPARE(e, b);
            QCOMPARE(pc.value, 7);
            ++both;
        });
        s.each<MeshComponent>([&](Entity, const MeshComponent&) { ++meshOnly; });
        QCOMPARE(both, 1);
        QCOMPARE(meshOnly, 2);
        // A component type that was never added iterates nothing.
        int none = 0;
        s.each<SurgicalInstrumentComponent>([&](Entity, const SurgicalInstrumentComponent&) { ++none; });
        QCOMPARE(none, 0);
    }
    void destroyedEntitiesLoseComponents()
    {
        Scene s;
        const Entity a = s.createEntity("a");
        s.addComponent<PlainCounter>(a, PlainCounter{1});
        QVERIFY(s.destroyEntity(a).ok());
        int n = 0;
        s.each<PlainCounter>([&](Entity, const PlainCounter&) { ++n; });
        QCOMPARE(n, 0);
    }

    // ---- change tracking ---------------------------------------------------
    void changeSetsTrackLifecycle()
    {
        Scene s;
        s.commit();
        const Entity a = s.createEntity("a");
        const Entity b = s.createEntity("b");
        s.addComponent<PlainCounter>(a, PlainCounter{1});
        auto cs = s.commit();
        QCOMPARE(cs.created.size(), std::size_t{2});
        QVERIFY(cs.changed.empty()); // created entities are not also "changed"
        QVERIFY(cs.destroyed.empty());
        QVERIFY(cs.toVersion > cs.fromVersion);

        s.patchComponent<PlainCounter>(a, [](PlainCounter& c) { c.value = 2; });
        s.patchComponent<PlainCounter>(a, [](PlainCounter& c) { c.value = 3; }); // deduplicated
        QVERIFY(s.destroyEntity(b).ok());
        cs = s.commit();
        QVERIFY(cs.created.empty());
        QCOMPARE(cs.changed, std::vector<Entity>{a});
        QCOMPARE(cs.destroyed, std::vector<Entity>{b});

        QVERIFY(s.commit().empty());
    }
    void createdAndDestroyedWithinOneWindowCancelOut()
    {
        Scene s;
        s.commit();
        const Entity a = s.createEntity("a");
        QVERIFY(s.destroyEntity(a).ok());
        QVERIFY(s.commit().empty());
    }
    void mutationsAlwaysBumpVersion()
    {
        Scene s;
        const Entity a = s.createEntity("a");
        auto v = s.version();
        s.setLocalTransform(a, Transform::fromTranslation({1, 0, 0}));
        QVERIFY(s.version() > v);
        v = s.version();
        s.setLocalTransform(a, Transform::fromTranslation({1, 0, 0})); // identical -> no change
        QCOMPARE(s.version(), v);
        s.setVisible(a, false);
        QVERIFY(s.version() > v);
    }
    void sceneIsMovable()
    {
        Scene s;
        const Entity e = s.createEntity("e");
        const auto id = s.id();
        Scene t(std::move(s));
        QCOMPARE(t.id(), id);
        QVERIFY(t.isValid(e));
    }
};

QTEST_APPLESS_MAIN(TstScene)
#include "tst_scene.moc"
