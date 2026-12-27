// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// A consuming application's renderer (examples/custom_extension) picked through MVX's public contract only.

#include <QtTest>

#include <Consumer.hpp>
#include <PickTestRig.hpp>

#include <mvx/picking/PickingSystem.hpp>

using namespace mvx;
using namespace mvx::test;

class TstCustomPicking final : public QObject {
    Q_OBJECT
private slots:
    void theApplicationsRendererTakesPart()
    {
        MVX_RIG_OR_SKIP(rig, [](EngineBuilder& b) { consumer::install(b); });
        auto landmark = [&](Vec3 at, float radius) {
            const Entity e = rig.scene.createEntity("landmark");
            rig.scene.addComponent<consumer::LandmarkComponent>(e, consumer::LandmarkComponent{radius, {1, 1, 0, 1}});
            rig.scene.setLocalTransform(e, Transform::fromTranslation(at));
            return e;
        };
        const Entity first = landmark({0, 0, 20}, 5.0f);
        const Entity second = landmark({1, 0, -20}, 4.0f);
        const Entity mesh = rig.addMesh(quad(30));

        auto hits = rig.pick(Point(101, 99), 8);
        QCOMPARE(hits.size(), std::size_t(3));
        QCOMPARE(hits[0].entity, first);
        QCOMPARE(hits[1].entity, mesh);
        QCOMPARE(hits[2].entity, second);
        QCOMPARE(hits[0].surface, PickSurface::Custom);
        QVERIFY(std::abs(hits[0].position.z - 20) < 1e-3);
        const auto* d = hits[0].as<CustomPickDetail>();
        QVERIFY(d);
        QVERIFY(d->element < 2); // index in the snapshot's items
        QCOMPARE(std::any_cast<float>(d->data), 5.0f);

        QVERIFY(rig.pick(rig.options(Point(101, 99), 8, PickTargets::Custom)).size() == 2);
        QVERIFY(rig.pick(Point(150, 150)).empty());

        PickingSystem picking(*rig.engine);
        int answered = 0;
        for (int i = 0; i < 3; ++i) {
            PickRequest r;
            r.snapshot = rig.engine->extract(rig.scene);
            r.camera = rig.camera;
            r.options.viewport = Size(kViewSize, kViewSize);
            r.options.pixel = Point(101 + i, 99);
            QVERIFY(picking.request(std::move(r), [&](const PickResult& result) {
                answered += result.nearest() && result.nearest()->entity == first;
            }));
        }
        QVERIFY(picking.flush());
        QCOMPARE(answered, 3);
        QVERIFY(picking.stats().memoryBytes > 0);
        MVX_VERIFY_CLEAN(rig);
    }
};

QTEST_GUILESS_MAIN(TstCustomPicking)
#include "tst_custom_picking.moc"
