// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// CSG picking through the unified system: classification of the visible surface and aggregation with meshes.

#include <QtTest>

#include <PickTestRig.hpp>

#include <mvx/csg/CsgRenderer.hpp>
#include <mvx/picking/PickingSystem.hpp>

using namespace mvx;
using namespace mvx::test;

namespace {

struct CsgRig {
    std::shared_ptr<MeshLibrary> library = std::make_shared<MeshLibrary>();

    auto setup()
    {
        return [this](EngineBuilder& b) {
            b.setMeshProvider(library);
            b.addSceneExtractor(csgSceneExtractor(library));
            b.addRenderer<CsgRenderer>();
            b.setRenderGraph(makeCsgRenderGraph());
        };
    }

    Entity add(PickRig& rig, CsgRole role, std::uint32_t id, const TriangleMesh& mesh, Vec3 at, float opacity = 1.0f,
               bool flag = false)
    {
        const Entity e = rig.scene.createEntity("operand");
        rig.scene.addComponent<MeshComponent>(e, MeshComponent{library->add(mesh).value()});
        CsgComponent c;
        c.role = role;
        (role == CsgRole::Base ? c.instanceId : c.targetId) = id;
        c.colorCutFaces = role == CsgRole::Subtract && flag;
        c.paintInside = role == CsgRole::Paint && flag;
        rig.scene.addComponent<CsgComponent>(e, c);
        MaterialComponent m;
        m.opacity = opacity;
        rig.scene.addComponent<MaterialComponent>(e, m);
        rig.scene.setLocalTransform(e, Transform::fromTranslation(at));
        return e;
    }
};

const CsgPickDetail* detailOf(const std::vector<PickHit>& hits)
{
    return hits.empty() ? nullptr : hits.front().as<CsgPickDetail>();
}

} // namespace

class TstCsgPicking final : public QObject {
    Q_OBJECT
private slots:
    void classifiesOriginalCutAndPaintedSurfaces()
    {
        CsgRig csg;
        MVX_RIG_OR_SKIP(rig, csg.setup(), false);
        const Entity base = csg.add(rig, CsgRole::Base, 1, primitives::makeBox({80, 80, 40}), {});
        const Entity cut = csg.add(rig, CsgRole::Subtract, 1, primitives::makeBox({20, 20, 20}), {-20, 0, 20}, 1, true);
        const Entity paint = csg.add(rig, CsgRole::Paint, 1, primitives::makeBox({20, 20, 20}), {20, 0, 20});

        auto hits = rig.pick(PickRig::pixelAt(0, 30));
        QCOMPARE(hits.size(), std::size_t(1));
        const CsgPickDetail* d = detailOf(hits);
        QVERIFY(d);
        QCOMPARE(d->surfaceClass, CsgSurfaceClass::Original);
        QCOMPARE(d->base, base);
        QCOMPARE(d->surfaceOwner, base);
        QVERIFY(d->tool.isNull());
        QCOMPARE(hits[0].surface, PickSurface::CsgBase);
        QVERIFY(std::abs(hits[0].position.z - 20) < 1e-2);
        QVERIFY(std::abs(hits[0].distance - 480) < 1e-2);

        hits = rig.pick(PickRig::pixelAt(-20, 0)); // the floor of the pocket
        d = detailOf(hits);
        QVERIFY(d);
        QCOMPARE(d->surfaceClass, CsgSurfaceClass::Cut);
        QCOMPARE(d->base, base);
        QCOMPARE(d->tool, cut);
        QCOMPARE(d->surfaceOwner, cut);
        QCOMPARE(hits[0].entity, base);
        QVERIFY(std::abs(hits[0].position.z - 10) < 1e-2);
        QVERIFY(close(hits[0].normal, {0, 0, 1}, 1e-2));

        hits = rig.pick(PickRig::pixelAt(20, 0));
        d = detailOf(hits);
        QVERIFY(d);
        QCOMPARE(d->surfaceClass, CsgSurfaceClass::Painted);
        QCOMPARE(d->tool, paint);
        QCOMPARE(d->surfaceOwner, base);
        MVX_VERIFY_CLEAN(rig);
    }

    void severalBasesTransparencyAndMeshes()
    {
        CsgRig csg;
        MVX_RIG_OR_SKIP(rig, csg.setup());
        const Entity front = csg.add(rig, CsgRole::Base, 1, primitives::makeBox({40, 40, 10}), {0, 0, 40}, 0.4f);
        const Entity back = csg.add(rig, CsgRole::Base, 2, primitives::makeBox({40, 40, 10}), {0, 0, -40});
        const Entity mesh = rig.scene.createEntity("plain");
        rig.scene.addComponent<MeshComponent>(mesh, MeshComponent{csg.library->add(quad(20)).value()});

        auto hits = rig.pick(Point(103, 97), 8);
        QCOMPARE(hits.size(), std::size_t(3));
        QCOMPARE(hits[0].entity, front);
        QCOMPARE(hits[1].entity, mesh);
        QCOMPARE(hits[2].entity, back);
        QCOMPARE(rig.pick(Point(103, 97)).at(0).entity, front);

        PickOptions o = rig.options(Point(103, 97), 8, PickTargets::Csg);
        o.query.transparency = PickTransparency::SkipTranslucent;
        hits = rig.pick(o);
        QCOMPARE(hits.size(), std::size_t(1));
        QCOMPARE(hits[0].entity, back);
        MVX_VERIFY_CLEAN(rig);
    }

    void manyAsynchronousPicksInOneFrame()
    {
        CsgRig csg;
        MVX_RIG_OR_SKIP(rig, csg.setup(), false);
        const Entity left = csg.add(rig, CsgRole::Base, 1, primitives::makeBox({30, 30, 10}), {-40, 0, 0});
        const Entity right = csg.add(rig, CsgRole::Base, 2, primitives::makeBox({30, 30, 10}), {40, 0, 0});
        PickingSystem picking(*rig.engine);
        std::vector<Entity> answers(6);
        for (int i = 0; i < 6; ++i) {
            PickRequest r;
            r.snapshot = rig.engine->extract(rig.scene);
            r.camera = rig.camera;
            r.options.viewport = Size(kViewSize, kViewSize);
            r.options.pixel = PickRig::pixelAt(i % 2 ? 40 : -40, i);
            QVERIFY(picking.request(std::move(r), [&answers, i](const PickResult& result) {
                if (const PickHit* h = result.nearest())
                    answers[std::size_t(i)] = h->entity;
            }));
        }
        QVERIFY(picking.flush());
        for (int i = 0; i < 6; ++i)
            QCOMPARE(answers[std::size_t(i)], i % 2 ? right : left);
        MVX_VERIFY_CLEAN(rig);
    }
};

QTEST_GUILESS_MAIN(TstCsgPicking)
#include "tst_csg_picking.moc"
