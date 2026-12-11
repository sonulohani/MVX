// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <QtTest>

#include <thread>

#include <fstream>

#include <mvx/geometry/MeshIo.hpp>
#include <mvx/geometry/MeshProvider.hpp>

using namespace mvx;

class TstGeometry : public QObject {
    Q_OBJECT
private slots:
    void primitivesAreWoundCounterClockwiseFromOutside()
    {
        // Back-face culling relies on it: the geometric normal of every triangle must
        // agree with the vertex normals (skipping degenerate pole triangles).
        const TriangleMesh meshes[] = {primitives::makeBox({2, 4, 6}), primitives::makeSphere(5),
                                       primitives::makeCylinder(3, 8)};
        for (const TriangleMesh& m : meshes) {
            QVERIFY(m.validate().ok());
            int checked = 0;
            for (std::size_t i = 0; i + 2 < m.indices.size(); i += 3) {
                const Vec3f &a = m.positions[m.indices[i]], &b = m.positions[m.indices[i + 1]],
                            &c = m.positions[m.indices[i + 2]];
                const Vec3 e1{double(b.x - a.x), double(b.y - a.y), double(b.z - a.z)};
                const Vec3 e2{double(c.x - a.x), double(c.y - a.y), double(c.z - a.z)};
                const Vec3 n = cross(e1, e2);
                if (length(n) < 1e-9)
                    continue; // degenerate
                const Vec3f& vn = m.normals[m.indices[i]];
                QVERIFY(dot(normalized(n), Vec3{vn.x, vn.y, vn.z}) > 0.0);
                ++checked;
            }
            QVERIFY(checked > 8);
        }
    }

    void boxIsValidAndBoundsMatch()
    {
        const TriangleMesh box = primitives::makeBox({2, 4, 6});
        QVERIFY(box.validate().ok());
        QCOMPARE(box.triangleCount(), std::size_t{12});
        const Aabb b = box.bounds();
        QCOMPARE(b.min.x, -1.0);
        QCOMPARE(b.max.y, 2.0);
        QCOMPARE(b.max.z, 3.0);
    }
    void boxWindingIsCounterClockwiseOutward()
    {
        const TriangleMesh box = primitives::makeBox({2, 2, 2});
        for (std::size_t t = 0; t < box.indices.size(); t += 3) {
            const auto a = box.positions[box.indices[t]], b = box.positions[box.indices[t + 1]],
                       c = box.positions[box.indices[t + 2]];
            const Vec3 n = cross(Vec3{b.x - a.x, b.y - a.y, b.z - a.z}, Vec3{c.x - a.x, c.y - a.y, c.z - a.z});
            const Vec3 centroid{(a.x + b.x + c.x) / 3.0, (a.y + b.y + c.y) / 3.0, (a.z + b.z + c.z) / 3.0};
            QVERIFY(dot(n, centroid) > 0); // normal points away from the origin
        }
    }
    void sphereBoundingSphere()
    {
        const TriangleMesh s = primitives::makeSphere(5.0);
        QVERIFY(s.validate().ok());
        QVERIFY(std::abs(s.boundingSphere().radius - 5.0) < 1e-4);
    }
    void cylinderIsValid() { QVERIFY(primitives::makeCylinder(1, 3).validate().ok()); }
    void validationRejectsBadMeshes()
    {
        TriangleMesh m;
        m.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
        m.indices = {0, 1, 5};
        QVERIFY(!m.validate().ok());
        m.indices = {0, 1};
        QVERIFY(!m.validate().ok());
        m.indices = {0, 1, 2};
        m.normals = {{0, 0, 1}};
        QVERIFY(!m.validate().ok());
        m.normals.clear();
        m.positions[0].x = std::numeric_limits<float>::quiet_NaN();
        QVERIFY(!m.validate().ok());
    }
    void computeNormalsMatchesFaceNormal()
    {
        TriangleMesh m;
        m.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
        m.indices = {0, 1, 2};
        m.computeNormals();
        QCOMPARE(m.normals[0].z, 1.0f);
    }
    void libraryHandlesAndRevisions()
    {
        MeshLibrary lib;
        auto h = lib.add(primitives::makeBox({1, 1, 1}));
        QVERIFY(h.ok());
        QVERIFY(lib.contains(h.value()));
        QCOMPARE(lib.revision(h.value()), std::uint64_t{1});
        QVERIFY(lib.update(h.value(), std::make_shared<const TriangleMesh>(primitives::makeBox({2, 2, 2}))).ok());
        QCOMPARE(lib.revision(h.value()), std::uint64_t{2});

        const MeshHandle old = h.value();
        QVERIFY(lib.remove(old));
        QVERIFY(!lib.contains(old));
        QVERIFY(lib.mesh(old) == nullptr);
        QCOMPARE(lib.revision(old), std::uint64_t{0});
        // Slot reuse must not resurrect the stale handle.
        auto h2 = lib.add(primitives::makeBox({1, 1, 1}));
        QCOMPARE(h2.value().index, old.index);
        QVERIFY(h2.value() != old);
        QVERIFY(!lib.contains(old));
    }
    void handlesAreOwnedByTheirLibrary()
    {
        MeshLibrary a, b;
        auto h = a.add(primitives::makeBox({1, 1, 1}));
        QVERIFY(!b.contains(h.value()));
        QVERIFY(b.mesh(h.value()) == nullptr);
    }
    void rejectsInvalidMesh()
    {
        MeshLibrary lib;
        TriangleMesh bad;
        bad.indices = {0, 1, 2};
        auto r = lib.add(std::move(bad));
        QVERIFY(!r.ok());
        QCOMPARE(r.error().code, ErrorCode::InvalidArgument);
        QVERIFY(!lib.add(std::shared_ptr<const TriangleMesh>{}).ok());
    }
    void concurrentReadsDuringUpdate()
    {
        MeshLibrary lib;
        auto h = lib.add(primitives::makeBox({1, 1, 1})).value();
        std::atomic<bool> stop{false};
        std::thread reader([&] {
            while (!stop) {
                auto m = lib.mesh(h);
                QVERIFY(m != nullptr);
                QVERIFY(m->validate().ok());
            }
        });
        for (int i = 0; i < 200; ++i)
            QVERIFY(lib.update(h, std::make_shared<const TriangleMesh>(primitives::makeBox({1.0 + i, 1, 1}))).ok());
        stop = true;
        reader.join();
    }

    void normalModesOnABox()
    {
        // A box soup: 12 triangles, 36 unwelded vertices, 8 distinct corners.
        TriangleMesh soup = primitives::makeBox({2, 2, 2});
        TriangleMesh unindexed;
        for (auto i : soup.indices) {
            unindexed.positions.push_back(soup.positions[i]);
            unindexed.indices.push_back(std::uint32_t(unindexed.indices.size()));
        }
        QCOMPARE(weldVertices(unindexed).positions.size(), std::size_t(8));

        const TriangleMesh vertex = withNormals(unindexed, NormalMode::Vertex);
        QCOMPARE(vertex.positions.size(), std::size_t(8));
        QVERIFY(vertex.validate().ok());
        // A corner normal is shared by three faces, so no component is zero.
        for (const auto& n : vertex.normals)
            QVERIFY(std::abs(n.x) > 0.1f && std::abs(n.y) > 0.1f && std::abs(n.z) > 0.1f);

        const TriangleMesh face = withNormals(unindexed, NormalMode::Face);
        QCOMPARE(face.positions.size(), std::size_t(36));
        for (const auto& n : face.normals) {
            const float m = std::max({std::abs(n.x), std::abs(n.y), std::abs(n.z)});
            QVERIFY(qFuzzyCompare(m, 1.0f)); // axis aligned
        }

        // 90 degree edges are sharper than the 40 degree crease: same as Face.
        const TriangleMesh sharp = withNormals(unindexed, NormalMode::FaceVertex, 40.0);
        QCOMPARE(sharp.normals, face.normals);
        // With a crease above 90 degrees the edges smooth out like Vertex normals.
        const TriangleMesh smooth = withNormals(unindexed, NormalMode::FaceVertex, 100.0);
        QCOMPARE(smooth.positions.size(), std::size_t(36));
        for (const auto& n : smooth.normals)
            QVERIFY(std::abs(n.x) > 0.1f && std::abs(n.y) > 0.1f && std::abs(n.z) > 0.1f);
    }

    void loadsBinaryAndAsciiStl()
    {
        const QString dir = QDir::tempPath();
        const std::string bin = (dir + "/mvx_test_bin.stl").toStdString();
        const std::string txt = (dir + "/mvx_test_ascii.stl").toStdString();
        {
            std::ofstream f(bin, std::ios::binary);
            const char header[80] = {};
            f.write(header, 80);
            const std::uint32_t count = 1;
            f.write(reinterpret_cast<const char*>(&count), 4);
            const float tri[12] = {0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0};
            f.write(reinterpret_cast<const char*>(tri), sizeof tri);
            const std::uint16_t attr = 0;
            f.write(reinterpret_cast<const char*>(&attr), 2);
        }
        {
            std::ofstream f(txt);
            f << "solid t\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\nvertex 1 0 0\nvertex 0 1 0\n"
                 "endloop\nendfacet\nendsolid t\n";
        }
        const auto b = loadStl(bin);
        QVERIFY(b.ok());
        QCOMPARE(b->triangleCount(), std::size_t(1));
        QCOMPARE(b->positions[1].x, 1.0f);
        const auto a = loadStl(txt);
        QVERIFY(a.ok());
        QCOMPARE(a->triangleCount(), std::size_t(1));
        QCOMPARE(a->positions[2].y, 1.0f);
        QVERIFY(!loadStl((dir + "/mvx_does_not_exist.stl").toStdString()).ok());
    }
};

QTEST_APPLESS_MAIN(TstGeometry)
#include "tst_geometry.moc"
