// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/csg/CsgPicking.hpp>

#include <mvx/csg/CsgModel.hpp>

namespace mvx {

std::optional<PickSurfaceCoordinates> csgSurfaceCoordinates(const PickHit& hit, const SceneRenderData& snapshot,
                                                            const IMeshProvider* meshes)
{
    for (const CsgSnapshot& snap : snapshot.items<CsgSnapshot>()) {
        for (const CsgBaseItem& b : snap.bases) {
            if (b.base.entity != hit.entity)
                continue;
            const std::shared_ptr<const TriangleMesh> data = meshes ? meshes->mesh(b.base.mesh) : nullptr;
            return surfaceCoordinates(b.base.worldDouble, data.get(), hit.position);
        }
    }
    return pickSurfaceCoordinates(hit, snapshot, meshes);
}

} // namespace mvx
