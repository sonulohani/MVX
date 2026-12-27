// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// GPU mesh picking: ids, triangle, coordinates and normals against analytically known geometry.

#include <QtTest>

#include <PickTestRig.hpp>

#include <mvx/rendering/PickCoordinates.hpp>

using namespace mvx;
using namespace mvx::test;

class TstMeshPicking final : public QObject {
    Q_OBJECT
private slots:
    void reportsTriangleBarycentricsVertexAndNormals()
    {
        MVX_RIG_OR_SKIP(rig);
        const Entity e = rig.addMesh(quad(50));
        // A pixel well inside triangle 0 (below the diagonal).
        const Point pixel = PickRig::pixelAt(30, -20);
        const auto [x, y] = PickRig::worldAt(pixel);
        const auto hits = rig.pick(pixel);
        QCOMPARE(hits.size(), std::size_t(1));
        const PickHit& h = hits[0];
        QCOMPARE(h.entity, e);
        QCOMPARE(h.surface, PickSurface::Mesh);
        QVERIFY(close(h.position, {x, y, 0}, 1e-3));
        QVERIFY(h.hasNormal && close(h.normal, {0, 0, 1}));
        QVERIFY(std::abs(h.distance - 500.0) < 1e-2);

        const auto* d = h.as<MeshPickDetail>();
        QVERIFY(d);
        QCOMPARE(d->primitive, 0u);
        // triangle 0 = (-50,-50), (50,-50), (50,50): P = a + u (b - a) + v (c - b)
        const double u = (x + 50) / 100.0, v = (y + 50) / 100.0;
        QVERIFY(close(d->barycentric, {1 - u, u - v, v}, 1e-4));
        QCOMPARE(d->vertex, 1u); // (50,-50) is the corner nearest to (30,-20)
        QVERIFY(close(d->localPosition, {x, y, 0}, 1e-3));
        QVERIFY(close(d->localNormal, {0, 0, 1}));
        QVERIFY(close(d->faceNormal, {0, 0, 1}, 1e-3));

        const auto upper = rig.pick(PickRig::pixelAt(-30, 20));
        QCOMPARE(upper.size(), std::size_t(1));
        QCOMPARE(upper[0].as<MeshPickDetail>()->primitive, 1u);
        MVX_VERIFY_CLEAN(rig);
    }

    void triangleSoupWithTrivialIndices()
    {
        MVX_RIG_OR_SKIP(rig);
        // 100 separate 1.8 mm triangles in a row: the primitive id must name the one under the pixel.
        TriangleMesh soup;
        for (int i = 0; i < 100; ++i) {
            const float x = float(i - 50);
            soup.positions.insert(soup.positions.end(), {{x - 0.4f, -5, 0}, {x + 1.4f, -5, 0}, {x + 0.5f, 5, 0}});
            const std::uint32_t base = std::uint32_t(3 * i);
            soup.indices.insert(soup.indices.end(), {base, base + 1, base + 2});
        }
        soup.normals.assign(soup.positions.size(), Vec3f{0, 0, 1});
        rig.addMesh(soup);
        for (const int i : {0, 17, 63, 99}) {
            const auto hits = rig.pick(PickRig::pixelAt(i - 50 + 0.5, 0));
            QCOMPARE(hits.size(), std::size_t(1));
            QCOMPARE(hits[0].as<MeshPickDetail>()->primitive, std::uint32_t(i));
        }
        MVX_VERIFY_CLEAN(rig);
    }

    void hierarchyAndNonUniformScaleTransformPositionsAndNormals()
    {
        MVX_RIG_OR_SKIP(rig);
        const Entity parent = rig.scene.createEntity("parent");
        rig.scene.setLocalTransform(parent, Transform::fromTranslation({10, 5, 0}));
        // A quad tilted by 45 degrees about y after a (2, 1, 1) scale.
        TriangleMesh tilted = quad(20);
        for (std::size_t i = 0; i < 4; ++i)
            tilted.positions[i].z = tilted.positions[i].x; // plane z = x
        const Vec3f n{-0.70710678f, 0, 0.70710678f};
        tilted.normals.assign(4, n);
        Transform t;
        t.scale = {2, 1, 1};
        const Entity e = rig.addMesh(tilted, t, parent);
        const Point pixel = PickRig::pixelAt(20, 10);
        const auto [x, y] = PickRig::worldAt(pixel);
        const auto hits = rig.pick(pixel);
        QCOMPARE(hits.size(), std::size_t(1));
        QCOMPARE(hits[0].entity, e);
        const double localX = (x - 10) / 2.0;
        QVERIFY(close(hits[0].position, {x, y, localX}, 1e-3));
        // world plane z = x_world / 2 - 5: normal (-1, 0, 2) / sqrt(5) (the inverse transpose, not the matrix)
        QVERIFY(close(hits[0].normal, normalized(Vec3{-1, 0, 2}), 1e-4));
        const auto* d = hits[0].as<MeshPickDetail>();
        QVERIFY(close(d->localPosition, {localX, y - 5, localX}, 1e-3));
        QVERIFY(close(d->localNormal, {-0.70710678, 0, 0.70710678}, 1e-4));
        QVERIFY(close(d->faceNormal, normalized(Vec3{-1, 0, 2}), 1e-3));
        MVX_VERIFY_CLEAN(rig);
    }

    void perspectiveBarycentricsArePerspectiveCorrect()
    {
        MVX_RIG_OR_SKIP(rig);
        CameraComponent c;
        c.fovY = 1.0;
        c.nearPlane = 1;
        c.farPlane = 1000;
        rig.scene.addComponent<CameraComponent>(rig.camera, c);
        rig.scene.setLocalTransform(rig.camera, Transform::fromTranslation({0, 0, 100}));
        TriangleMesh slanted = quad(40);
        for (std::size_t i = 0; i < 4; ++i)
            slanted.positions[i].z = slanted.positions[i].x;
        slanted.normals.clear();
        slanted.computeNormals();
        rig.addMesh(slanted);
        const auto hits = rig.pick(Point(130, 90));
        QCOMPARE(hits.size(), std::size_t(1));
        const auto* d = hits[0].as<MeshPickDetail>();
        // The barycentrics reconstruct the 3D hit point, which lies on the plane z = x.
        const auto at = [&](std::uint32_t i) {
            const Vec3f p = slanted.positions[slanted.indices[3 * d->primitive + i]];
            return Vec3{p.x, p.y, p.z};
        };
        const Vec3 rebuilt = at(0) * d->barycentric.x + at(1) * d->barycentric.y + at(2) * d->barycentric.z;
        QVERIFY(close(rebuilt, hits[0].position, 1e-3));
        QVERIFY(std::abs(hits[0].position.z - hits[0].position.x) < 1e-3);
        QVERIFY(std::abs(hits[0].distance - length(hits[0].position - Vec3{0, 0, 100})) < 1e-6);
        MVX_VERIFY_CLEAN(rig);
    }

    void respectsVisibilityLayersAndClipPlanes()
    {
        MVX_RIG_OR_SKIP(rig);
        const Entity back = rig.addMesh(quad(30));
        const Entity front = rig.addMesh(quad(30), Transform::fromTranslation({0, 0, 50}));
        rig.scene.addComponent<RenderLayerComponent>(front, RenderLayerComponent{2u});
        const Point centre = PickRig::pixelAt(5, 3);
        QCOMPARE(rig.pick(centre)[0].entity, front);

        PickOptions layers = rig.options(centre);
        layers.layerMask = 1u;
        QCOMPARE(rig.pick(layers)[0].entity, back);

        PickOptions clip = rig.options(centre);
        clip.clipPlanes = {{{0, 0, -1}, 10}}; // keeps z <= 10
        QCOMPARE(rig.pick(clip)[0].entity, back);

        rig.scene.addComponent<VisibilityComponent>(front, VisibilityComponent{false});
        QCOMPARE(rig.pick(centre)[0].entity, back);
        QVERIFY(rig.pick(Point(2, 2)).empty());
        QVERIFY(rig.pick(Point(-1, 5)).empty());
        MVX_VERIFY_CLEAN(rig);
    }

    void multipleHitsAreOrderedNearestFirst()
    {
        MVX_RIG_OR_SKIP(rig);
        std::vector<Entity> stack;
        for (int i = 0; i < 5; ++i)
            stack.push_back(rig.addMesh(quad(30), Transform::fromTranslation({0, 0, double(i * 10)})));
        const Point p = PickRig::pixelAt(3, 4);
        auto hits = rig.pick(p, 16);
        QCOMPARE(hits.size(), std::size_t(5));
        for (int i = 0; i < 5; ++i) {
            QCOMPARE(hits[std::size_t(i)].entity, stack[std::size_t(4 - i)]);
            QVERIFY(std::abs(hits[std::size_t(i)].position.z - (4 - i) * 10) < 1e-3);
        }
        hits = rig.pick(p, 2);
        QCOMPARE(hits.size(), std::size_t(2));
        QCOMPARE(hits[0].entity, stack[4]);
        QCOMPARE(hits[1].entity, stack[3]);
        MVX_VERIFY_CLEAN(rig);
    }

    void transparencyPolicies()
    {
        MVX_RIG_OR_SKIP(rig);
        const Entity opaque = rig.addMesh(quad(30));
        const Entity glass = rig.addMesh(quad(30), Transform::fromTranslation({0, 0, 50}), {}, 0.3f);
        rig.addMesh(quad(30), Transform::fromTranslation({0, 0, 90}), {}, 0.0f); // invisible: never picked
        const Point p = PickRig::pixelAt(3, 4);

        PickOptions o = rig.options(p);
        QCOMPARE(rig.pick(o)[0].entity, glass);
        o.query.transparency = PickTransparency::SkipTranslucent;
        QCOMPARE(rig.pick(o)[0].entity, opaque);
        o.query.transparency = PickTransparency::PreferOpaque;
        QCOMPARE(rig.pick(o)[0].entity, opaque);
        o.query.opaqueThreshold = 0.25f; // the glass now counts as opaque
        QCOMPARE(rig.pick(o)[0].entity, glass);

        // PreferOpaque falls back to the translucent surface when there is nothing else.
        QVERIFY(rig.scene.destroyEntity(opaque));
        o.query.opaqueThreshold = 1.0f;
        QCOMPARE(rig.pick(o)[0].entity, glass);
        MVX_VERIFY_CLEAN(rig);
    }

    void meshesWithoutDepthTestAreOverlays()
    {
        MVX_RIG_OR_SKIP(rig);
        rig.addMesh(quad(30), Transform::fromTranslation({0, 0, 50}));
        const Entity overlay = rig.addMesh(quad(10));
        MaterialComponent noDepth;
        noDepth.depthTest = false;
        rig.scene.addComponent<MaterialComponent>(overlay, noDepth);
        const auto hits = rig.pick(PickRig::pixelAt(1, 1));
        QCOMPARE(hits.size(), std::size_t(1));
        QCOMPARE(hits[0].entity, overlay);
        QCOMPARE(hits[0].layer, PickPriority::Overlay);
        MVX_VERIFY_CLEAN(rig);
    }

    void surfaceCoordinatesUseTheHitTriangle()
    {
        MVX_RIG_OR_SKIP(rig);
        const TriangleMesh sphere = primitives::makeSphere(40, 64, 32);
        rig.addMesh(sphere);
        const Point p = PickRig::pixelAt(11, -7);
        const auto snapshot = rig.engine->extract(rig.scene);
        const auto hits = rig.pick(p);
        QCOMPARE(hits.size(), std::size_t(1));
        const auto* d = hits[0].as<MeshPickDetail>();
        const auto fast = pickSurfaceCoordinates(hits[0], *snapshot, &rig.engine->meshProvider());
        PickHit withoutDetail = hits[0];
        withoutDetail.detail = {};
        const auto slow = pickSurfaceCoordinates(withoutDetail, *snapshot, &rig.engine->meshProvider());
        QVERIFY(fast && slow);
        QCOMPARE(fast->triangle, d->primitive);
        QCOMPARE(slow->triangle, d->primitive);
        QVERIFY(close(fast->barycentric, d->barycentric, 1e-3));
        QCOMPARE(fast->nearestVertex, d->vertex);
        MVX_VERIFY_CLEAN(rig);
    }

    void meshEditsAndEvictionKeepBindingsValid()
    {
        MVX_RIG_OR_SKIP(rig);
        auto handle = rig.engine->meshLibrary()->add(quad(30));
        QVERIFY(handle);
        const Entity e = rig.scene.createEntity("edited");
        rig.scene.addComponent<MeshComponent>(e, MeshComponent{handle.value()});
        const Point p = PickRig::pixelAt(20, 20);
        QCOMPARE(rig.pick(p).size(), std::size_t(1));
        for (int i = 0; i < 6; ++i) { // new GPU buffers every time
            QVERIFY(rig.engine->meshLibrary()->update(handle.value(), std::make_shared<const TriangleMesh>(quad(float(i % 2 ? 30 : 10)))));
            QCOMPARE(rig.pick(p).size(), std::size_t(i % 2 ? 1 : 0));
        }
        MVX_VERIFY_CLEAN(rig);
    }
};

QTEST_GUILESS_MAIN(TstMeshPicking)
#include "tst_mesh_picking.moc"
