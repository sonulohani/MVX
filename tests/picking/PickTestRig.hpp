// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// A validated engine with an orthographic camera looking down -Z: pixel (px, py) of a 200x200 view is the world
// point (px + 0.5 - 100, 100 - py - 0.5), so expected hit positions are exact.

#include <functional>

#include <GpuTestSupport.hpp>

#include <mvx/engine/EngineBuilder.hpp>
#include <mvx/rendering/MeshRenderer.hpp>

namespace mvx::test {

inline constexpr int kViewSize = 200;

struct PickRig {
    std::unique_ptr<Engine> engine;
    Scene scene;
    Entity camera;

    /// false: no usable Vulkan device.
    bool init(const std::function<void(EngineBuilder&)>& setup = {}, bool meshRenderer = true)
    {
        EngineConfig config;
        config.graphics = testGraphicsConfig();
        EngineBuilder builder;
        builder.setConfig(config).setLogger(testLog().logger());
        if (meshRenderer)
            builder.addRenderer<MeshRenderer>();
        if (setup)
            setup(builder);
        auto built = builder.build();
        if (!built)
            return false;
        engine = std::move(built).value();
        camera = scene.createEntity("camera");
        CameraComponent c;
        c.projection = CameraComponent::Projection::Orthographic;
        c.orthoHeight = kViewSize;
        c.nearPlane = 1;
        c.farPlane = 2000;
        scene.addComponent<CameraComponent>(camera, c);
        scene.setLocalTransform(camera, Transform::fromTranslation({0, 0, 500}));
        return true;
    }

    /// The pixel whose centre is nearest to the world point (x, y).
    static Point pixelAt(double x, double y)
    {
        return Point(int(std::floor(x + kViewSize / 2.0)), int(std::floor(kViewSize / 2.0 - y)));
    }
    /// The world x, y of a pixel's centre.
    static std::pair<double, double> worldAt(Point p)
    {
        return {p.x() + 0.5 - kViewSize / 2.0, kViewSize / 2.0 - p.y() - 0.5};
    }

    [[nodiscard]] PickOptions options(Point pixel, std::uint32_t maxHits = 1, PickTargets targets = PickTargets::All) const
    {
        PickOptions o;
        o.viewport = Size(kViewSize, kViewSize);
        o.pixel = pixel;
        o.query.targets = targets;
        o.query.maxHits = maxHits;
        return o;
    }

    std::vector<PickHit> pick(const PickOptions& o)
    {
        auto r = engine->pickHits(engine->extract(scene), camera, o);
        if (!r) {
            qWarning() << "pick failed:" << QString::fromStdString(r.error().message);
            return {};
        }
        return std::move(r).value();
    }
    std::vector<PickHit> pick(Point pixel, std::uint32_t maxHits = 1) { return pick(options(pixel, maxHits)); }

    Entity addMesh(const TriangleMesh& mesh, const Transform& transform = {}, Entity parent = {}, float opacity = 1.f)
    {
        auto handle = engine->meshLibrary()->add(mesh);
        if (!handle)
            return {};
        const Entity e = scene.createEntity("mesh", parent);
        scene.addComponent<MeshComponent>(e, MeshComponent{handle.value()});
        MaterialComponent m;
        m.opacity = opacity;
        scene.addComponent<MaterialComponent>(e, m);
        scene.setLocalTransform(e, transform);
        return e;
    }
};

/// Two triangles of the quad [-h, h]^2 at z = 0, facing +z. Triangle 0 is below the diagonal (-h,-h)-(h,h).
inline TriangleMesh quad(float h)
{
    TriangleMesh m;
    m.positions = {{-h, -h, 0}, {h, -h, 0}, {h, h, 0}, {-h, h, 0}};
    m.normals.assign(4, Vec3f{0, 0, 1});
    m.indices = {0, 1, 2, 0, 2, 3};
    return m;
}

inline bool close(const Vec3& a, const Vec3& b, double eps = 1e-3) { return length(a - b) <= eps; }

} // namespace mvx::test

#define MVX_RIG_OR_SKIP(rig, ...)                                                            \
    mvx::test::PickRig rig;                                                                  \
    if (!rig.init(__VA_ARGS__)) {                                                            \
        if (qEnvironmentVariableIsSet("MVX_REQUIRE_GPU"))                                    \
            QFAIL("GPU required but unavailable");                                           \
        QSKIP("no usable Vulkan device");                                                    \
    }

#define MVX_VERIFY_CLEAN(rig) MVX_VERIFY_NO_VALIDATION_MESSAGES(&(rig).engine->graphics())
