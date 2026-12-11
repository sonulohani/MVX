// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/rendering/RenderView.hpp>

namespace mvx {

Result<RenderView> RenderView::fromSnapshot(const SceneRenderData& snapshot, Entity camera, int width, int height,
                                            const Mat4& clipCorrection)
{
    if (width <= 0 || height <= 0)
        return makeError(ErrorCode::InvalidArgument, "render view size must be positive");
    const CameraItem* item = snapshot.findCamera(camera);
    if (!item)
        return makeError(ErrorCode::InvalidEntity, "the camera entity is not in the snapshot (no CameraComponent?)");

    RenderView v;
    v.camera = camera;
    v.width = width;
    v.height = height;
    v.nearPlane = item->camera.nearPlane;
    v.farPlane = item->camera.farPlane;
    if (!(v.nearPlane > 0) || !(v.farPlane > v.nearPlane))
        return makeError(ErrorCode::InvalidArgument, "camera near/far planes are invalid");

    const auto invWorld = inverse(item->world);
    if (!invWorld)
        return makeError(ErrorCode::InvalidArgument, "camera world transform is not invertible");
    v.viewMatrix = *invWorld;
    v.cameraPosition = transformPoint(item->world, {0, 0, 0});

    const double aspect = static_cast<double>(width) / static_cast<double>(height);
    if (item->camera.projection == CameraComponent::Projection::Perspective) {
        v.projection = perspective(item->camera.fovY, aspect, v.nearPlane, v.farPlane);
    } else {
        const double h = item->camera.orthoHeight * 0.5, w = h * aspect;
        v.projection = orthographic(-w, w, -h, h, v.nearPlane, v.farPlane);
    }
    v.viewProjection = toFloat(clipCorrection * v.projection * v.viewMatrix);

    // Lighting: first enabled directional light, otherwise a headlight.
    for (const auto& l : snapshot.lights)
        if (l.type == LightComponent::Type::Directional) {
            v.lighting = {l.directionToLight, l.color, true};
            break;
        }
    if (!v.lighting.fromScene) {
        const Vec3 toCamera = normalized(transformVector(item->world, {0, 0, 1}));
        v.lighting = {toFloat(toCamera), {1, 1, 1}, false};
    }
    return v;
}

double RenderView::normalizedDepth(const Vec3& p) const
{
    const Vec3 c = transformPoint(viewMatrix, p);
    const double d = -c.z; // distance in front of the camera
    return (d - nearPlane) / (farPlane - nearPlane);
}

} // namespace mvx
