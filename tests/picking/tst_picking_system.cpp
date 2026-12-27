// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// The asynchronous request system: scheduling, completion, cancellation and resource lifetime.

#include <QtTest>

#include <map>

#include <HostRig.hpp>
#include <PickTestRig.hpp>

#include <mvx/picking/PickingSystem.hpp>

using namespace mvx;
using namespace mvx::test;

namespace {

PickRequest requestAt(PickRig& rig, Point pixel, Scene* scene = nullptr, Entity camera = {})
{
    PickRequest r;
    r.snapshot = rig.engine->extract(scene ? *scene : rig.scene);
    r.camera = scene ? camera : rig.camera;
    r.options.viewport = Size(kViewSize, kViewSize);
    r.options.pixel = pixel;
    return r;
}

struct Log_ {
    std::vector<PickResult> results;
    PickCallback callback()
    {
        return [this](const PickResult& r) { results.push_back(r); };
    }
    const PickResult* find(PickRequestId id) const
    {
        for (const auto& r : results)
            if (r.id == id)
                return &r;
        return nullptr;
    }
};

} // namespace

class TstPickingSystem final : public QObject {
    Q_OBJECT
private slots:
    void manyRequestsPerFrameAreAnsweredAsynchronously()
    {
        MVX_RIG_OR_SKIP(rig);
        std::vector<Entity> boxes;
        for (int i = 0; i < 10; ++i)
            boxes.push_back(rig.addMesh(quad(5), Transform::fromTranslation({double(i * 18 - 81), 0, 0})));
        PickingSystem picking(*rig.engine);
        Log_ log;
        std::vector<PickRequestId> ids;
        for (int i = 0; i < 10; ++i) {
            auto id = picking.request(requestAt(rig, PickRig::pixelAt(i * 18 - 81, 1)), log.callback());
            QVERIFY(id);
            ids.push_back(id.value());
        }
        QCOMPARE(picking.stats().pending, std::size_t(10));
        picking.update(); // records all ten into one frame and returns without waiting
        QCOMPARE(picking.stats().pending, std::size_t(0));
        for (int i = 0; i < 1000 && picking.busy(); ++i) {
            picking.update();
            QTest::qSleep(1);
        }
        QCOMPARE(log.results.size(), std::size_t(10));
        for (int i = 0; i < 10; ++i) {
            const PickResult* r = log.find(ids[std::size_t(i)]);
            QVERIFY(r);
            QCOMPARE(r->status, PickStatus::Completed);
            QVERIFY(r->nearest());
            QCOMPARE(r->nearest()->entity, boxes[std::size_t(i)]);
            QVERIFY(std::abs(r->nearest()->position.x - (i * 18 - 81 + 0.5)) < 1e-3);
            QCOMPARE(r->sceneId, rig.scene.id());
        }
        const PickingStats s = picking.stats();
        QCOMPARE(s.submitted, 10u);
        QCOMPARE(s.completed, 10u);
        QCOMPARE(s.inFlight, std::size_t(0));
        QVERIFY(s.memoryBytes > 0);
        if (rig.engine->graphics().capabilities().timestamps)
            QVERIFY(s.lastGpuMilliseconds >= 0.0);
        MVX_VERIFY_CLEAN(rig);
    }

    void perFrameAndInFlightLimits()
    {
        MVX_RIG_OR_SKIP(rig);
        rig.addMesh(quad(50));
        PickingConfig config;
        config.maxRequestsPerFrame = 2;
        config.maxPending = 5;
        PickingSystem picking(*rig.engine, config);
        Log_ log;
        for (int i = 0; i < 5; ++i)
            QVERIFY(picking.request(requestAt(rig, Point(100, 100)), log.callback()));
        QVERIFY(!picking.request(requestAt(rig, Point(100, 100)), log.callback()));
        picking.update();
        QCOMPARE(picking.stats().pending, std::size_t(3));
        QVERIFY(picking.flush());
        QCOMPARE(log.results.size(), std::size_t(5));
        QVERIFY(!picking.busy());
        MVX_VERIFY_CLEAN(rig);
    }

    void cancellationAndCoalescing()
    {
        MVX_RIG_OR_SKIP(rig);
        rig.addMesh(quad(50));
        PickingSystem picking(*rig.engine);
        Log_ log;

        // cancelled before it is recorded, and after
        auto first = picking.request(requestAt(rig, Point(100, 100)), log.callback());
        QVERIFY(picking.cancel(first.value()));
        QVERIFY(!picking.cancel(first.value()));
        auto second = picking.request(requestAt(rig, Point(100, 100)), log.callback());
        picking.update();
        QVERIFY(picking.cancel(second.value()));

        // hovering: only the newest of a key is recorded
        std::vector<PickRequestId> hover;
        for (int i = 0; i < 4; ++i) {
            PickRequest r = requestAt(rig, Point(100 + i, 100));
            r.coalesceKey = 7;
            hover.push_back(picking.request(std::move(r), log.callback()).value());
        }
        // a whole view goes away
        PickRequest v = requestAt(rig, Point(100, 100));
        v.view = 3;
        const auto viewRequest = picking.request(std::move(v), log.callback()).value();
        QCOMPARE(picking.cancelView(3), std::size_t(1));

        QVERIFY(picking.flush());
        QCOMPARE(log.results.size(), std::size_t(7));
        QCOMPARE(log.find(first.value())->status, PickStatus::Cancelled);
        QCOMPARE(log.find(second.value())->status, PickStatus::Cancelled);
        QCOMPARE(log.find(viewRequest)->status, PickStatus::Cancelled);
        for (int i = 0; i < 3; ++i)
            QCOMPARE(log.find(hover[std::size_t(i)])->status, PickStatus::Superseded);
        QCOMPARE(log.find(hover[3])->status, PickStatus::Completed);
        QVERIFY(std::abs(log.find(hover[3])->nearest()->position.x - 3.5) < 1e-3);
        const PickingStats s = picking.stats();
        QCOMPARE(s.cancelled, 3u);
        QCOMPARE(s.superseded, 3u);
        QCOMPARE(s.completed, 1u);
        MVX_VERIFY_CLEAN(rig);
    }

    void twoScenesAndCamerasInOneFrame()
    {
        MVX_RIG_OR_SKIP(rig);
        const Entity here = rig.addMesh(quad(20));
        Scene other;
        const Entity camera = other.createEntity("camera");
        CameraComponent ortho;
        ortho.projection = CameraComponent::Projection::Orthographic;
        ortho.orthoHeight = kViewSize;
        other.addComponent<CameraComponent>(camera, ortho);
        other.setLocalTransform(camera, Transform::fromTranslation({40, 0, 500}));
        const Entity there = other.createEntity("mesh");
        other.addComponent<MeshComponent>(there, MeshComponent{rig.engine->meshLibrary()->add(quad(20)).value()});
        other.setLocalTransform(there, Transform::fromTranslation({40, 0, 10}));

        PickingSystem picking(*rig.engine);
        Log_ log;
        const auto a = picking.request(requestAt(rig, Point(100, 100)), log.callback()).value();
        const auto b = picking.request(requestAt(rig, Point(100, 100), &other, camera), log.callback()).value();
        QVERIFY(picking.flush());
        QCOMPARE(log.find(a)->nearest()->entity, here);
        QCOMPARE(log.find(b)->nearest()->entity, there);
        QVERIFY(std::abs(log.find(b)->nearest()->position.x - 40.5) < 1e-3);
        QCOMPARE(log.find(b)->sceneId, other.id());
        MVX_VERIFY_CLEAN(rig);
    }

    void destroyedEntitiesAndSceneChanges()
    {
        MVX_RIG_OR_SKIP(rig);
        const Entity e = rig.addMesh(quad(20));
        PickingSystem picking(*rig.engine);
        Log_ log;
        QVERIFY(picking.request(requestAt(rig, Point(100, 100)), log.callback()));
        picking.update();
        QVERIFY(rig.scene.destroyEntity(e)); // while the pick is in flight
        QVERIFY(rig.engine->extract(rig.scene));
        QVERIFY(picking.flush());
        QCOMPARE(log.results.size(), std::size_t(1));
        PickResult r = log.results[0];
        QCOMPARE(r.hits.size(), std::size_t(1)); // the answer is about the picked snapshot
        QVERIFY(r.isStale(rig.scene));
        QCOMPARE(r.removeDestroyed(rig.scene), std::size_t(1));
        QVERIFY(r.hits.empty());
        MVX_VERIFY_CLEAN(rig);
    }

    void callbacksMayRequestAgain()
    {
        MVX_RIG_OR_SKIP(rig);
        rig.addMesh(quad(50));
        PickingSystem picking(*rig.engine);
        int answers = 0;
        std::function<void(const PickResult&)> again = [&](const PickResult&) {
            if (++answers < 5)
                QVERIFY(picking.request(requestAt(rig, Point(100, 100)), again));
        };
        QVERIFY(picking.request(requestAt(rig, Point(100, 100)), again));
        QVERIFY(picking.flush());
        QCOMPARE(answers, 5);
        MVX_VERIFY_CLEAN(rig);
    }

    void destructionCancelsAndTheEngineMayGoFirst()
    {
        MVX_RIG_OR_SKIP(rig);
        rig.addMesh(quad(50));
        Log_ log;
        {
            PickingSystem picking(*rig.engine);
            QVERIFY(picking.request(requestAt(rig, Point(100, 100)), log.callback()));
            picking.update(); // in flight
            QVERIFY(picking.request(requestAt(rig, Point(100, 100)), log.callback()));
        }
        QCOMPARE(log.results.size(), std::size_t(2));
        for (const auto& r : log.results)
            QCOMPARE(r.status, PickStatus::Cancelled);
        // the GPU answer of the cancelled request arrives later and must be ignored
        QVERIFY(rig.engine->pickPoint(rig.engine->extract(rig.scene), rig.camera, rig.options(Point(100, 100))));
        rig.engine->graphics().rhi()->finish();
        rig.engine->graphics().rhi()->pollReadbacks();
        QCOMPARE(log.results.size(), std::size_t(2));

        PickingSystem picking(*rig.engine);
        QVERIFY(picking.request(requestAt(rig, Point(100, 100)), log.callback()));
        picking.update();
        QVERIFY(picking.request(requestAt(rig, Point(100, 100)), log.callback()));
        rig.engine.reset();
        picking.update();
        QCOMPARE(log.results.size(), std::size_t(4)); // both fail: in flight during teardown, and queued
        QCOMPARE(log.results[2].status, PickStatus::Failed);
        QCOMPARE(log.results[3].status, PickStatus::Failed);
    }

    void recordsIntoHostFrames()
    {
        MVX_CONTEXT_OR_SKIP(owner);
        PickRig rig;
        QVERIFY(rig.init([&](EngineBuilder& b) { b.useExternalContext(nativeHandles(*owner)); }));
        const Entity e = rig.addMesh(quad(50));
        {
            HostRig host(rig.engine->graphics(), rhi::nativeDevice(*owner->rhi()));
            QVERIFY(host.ok());
            PickingSystem picking(*rig.engine);
            Log_ log;
            for (int i = 0; i < 3; ++i)
                QVERIFY(picking.request(requestAt(rig, Point(90 + i, 100)), log.callback()));
            QVERIFY(host.frame([&](rhi::CommandBuffer* cb) { QCOMPARE(picking.record(cb), std::size_t(3)); }));
            for (int i = 0; i < 12 && picking.busy(); ++i)
                QVERIFY(host.frame([&](rhi::CommandBuffer* cb) { picking.record(cb); }));
            host.waitIdle();
            QCOMPARE(log.results.size(), std::size_t(3));
            for (const auto& r : log.results) {
                QCOMPARE(r.status, PickStatus::Completed);
                QCOMPARE(r.nearest()->entity, e);
                QVERIFY(r.latencyFrames >= 1);
            }
        }
        QCOMPARE(owner->validationMessageCount(), 0u);
        QCOMPARE(rig.engine->graphics().validationMessageCount(), 0u);
    }

    void pickResourcesAreReused()
    {
        MVX_RIG_OR_SKIP(rig);
        rig.addMesh(quad(50));
        PickingSystem picking(*rig.engine);
        Log_ log;
        auto run = [&] {
            for (int i = 0; i < 8; ++i)
                QVERIFY(picking.request(requestAt(rig, Point(100 + i, 100)), log.callback()));
            QVERIFY(picking.flush());
        };
        for (int i = 0; i < 4; ++i)
            run();
        rig.engine->graphics().rhi()->finish();
        const auto warm = rig.engine->graphics().rhi()->resourceStats().liveResources;
        const auto bytes = picking.stats().memoryBytes;
        for (int i = 0; i < 20; ++i)
            run();
        QCOMPARE(rig.engine->graphics().rhi()->resourceStats().liveResources, warm);
        QCOMPARE(picking.stats().memoryBytes, bytes);
        MVX_VERIFY_CLEAN(rig);
    }
};

QTEST_GUILESS_MAIN(TstPickingSystem)
#include "tst_picking_system.moc"
