// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <string>

#include <mvx/core/Result.hpp>
#include <mvx/geometry/Export.hpp>
#include <mvx/geometry/TriangleMesh.hpp>

namespace mvx {

/// How per-vertex normals are derived for a mesh.
enum class NormalMode {
    Vertex,     ///< one smooth normal per shared (welded) vertex
    Face,       ///< flat: every triangle has its own vertices carrying the face normal
    FaceVertex  ///< per triangle corner: smooth across edges below the crease angle, sharp above it
};

/// Reads a binary or ASCII STL file. The result is an unindexed triangle soup
/// (3 vertices per triangle, no normals): call `withNormals` to shade it.
[[nodiscard]] MVX_GEOMETRY_EXPORT Result<TriangleMesh> loadStl(const std::string& utf8Path);

/// Merges vertices with identical positions (the result keeps its normals empty).
[[nodiscard]] MVX_GEOMETRY_EXPORT TriangleMesh weldVertices(const TriangleMesh& mesh);

/// Returns a copy of `mesh` with normals generated according to `mode`.
/// The input may be welded or a triangle soup; positions are welded internally
/// where adjacency matters. `creaseAngleDegrees` only affects FaceVertex.
[[nodiscard]] MVX_GEOMETRY_EXPORT TriangleMesh withNormals(const TriangleMesh& mesh, NormalMode mode,
                                                           double creaseAngleDegrees = 40.0);

} // namespace mvx
