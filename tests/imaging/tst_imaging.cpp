// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <QtTest>

#include <mvx/imaging/Phantom.hpp>
#include <mvx/imaging/VolumeLibrary.hpp>
#include <mvx/imaging/WindowLevel.hpp>

using namespace mvx;

namespace {
bool near(const Vec3& a, const Vec3& b, double tol = 1e-9) { return length(a - b) < tol; }
} // namespace

class TstImaging : public QObject {
    Q_OBJECT
private slots:
    void downsamplingBoxAveragesAndKeepsTheGeometryInPlace()
    {
        VolumeGeometry g;
        g.dims = {5, 4, 3};
        g.spacing = {1, 2, 3};
        g.origin = {10, 20, 30};
        std::vector<std::uint16_t> v(60);
        for (std::size_t i = 0; i < v.size(); ++i)
            v[i] = static_cast<std::uint16_t>(i);
        auto vol = ImageVolume::create<std::uint16_t>(g, v);
        QVERIFY(vol.ok());
        auto ds = vol.value()->downsampled(2);
        QVERIFY(ds.ok());
        const auto& d = *ds.value();
        QCOMPARE(d.geometry().dims[0], 3);
        QCOMPARE(d.geometry().dims[1], 2);
        QCOMPARE(d.geometry().dims[2], 2);
        QVERIFY(near(d.geometry().spacing, {2, 4, 6}));
        // new voxel 0 sits at the centre of the first 2x2x2 block: original index (0.5, 0.5, 0.5)
        QVERIFY(near(d.geometry().voxelToPatient({0, 0, 0}), vol.value()->geometry().voxelToPatient({0.5, 0.5, 0.5})));
        // mean of original indices i in {0,1}, j in {0,1}, k in {0,1}: 5*j + 20*k + i -> 0.5 + 5*0.5 + 20*0.5 = 13
        QCOMPARE(d.stored(0, 0, 0), 13.0);
        // the edge block along i has a single column (i = 4): 4 + 5*0.5 + 20*0.5 = 16.5 -> rounds to 17 (lround)
        QCOMPARE(d.stored(2, 0, 0), 17.0);
        QVERIFY(vol.value()->downsampled(0).ok() == false);
        QCOMPARE(vol.value()->downsampled(1).value()->geometry().dims[0], 5);
    }

    void lpsRasConversionIsAProperRotation()
    {
        const Vec3 p{10, 20, 30};
        QVERIFY(near(convert(p, PatientFrame::LPS, PatientFrame::RAS), {-10, -20, 30}));
        QVERIFY(near(convert(convert(p, PatientFrame::LPS, PatientFrame::RAS), PatientFrame::RAS, PatientFrame::LPS), p));
        QVERIFY(near(convert(p, PatientFrame::LPS, PatientFrame::LPS), p));
        const Mat4 m = frameConversion(PatientFrame::LPS, PatientFrame::RAS);
        QVERIFY(near(transformPoint(m, p), {-10, -20, 30}));
        QCOMPARE(m.at(0, 0) * m.at(1, 1) * m.at(2, 2), 1.0); // det +1: handedness preserved
    }

    void geometryMapsVoxelsToPatientAndBack()
    {
        VolumeGeometry g;
        g.dims = {10, 20, 30};
        g.spacing = {0.5, 1.0, 2.0};
        g.origin = {-100, 50, 7};
        // axes: i -> +y, j -> -x, k -> +z (a proper rotation)
        g.direction = {Vec3{0, 1, 0}, Vec3{-1, 0, 0}, Vec3{0, 0, 1}};
        QVERIFY(g.validate().ok());
        QVERIFY(near(g.voxelToPatient({0, 0, 0}), g.origin));
        // one step along i = spacing.x along +y
        QVERIFY(near(g.voxelToPatient({2, 0, 0}), {-100, 51, 7}));
        QVERIFY(near(g.voxelToPatient({0, 3, 0}), {-103, 50, 7}));
        QVERIFY(near(g.voxelToPatient({0, 0, 4}), {-100, 50, 15}));
        const Vec3 ijk{3.25, 7.5, 11.75};
        QVERIFY(near(g.patientToVoxel(g.voxelToPatient(ijk)), ijk, 1e-9));
        // texture coordinates: voxel centres at (i + 0.5) / n
        const Vec3 tex = transformPoint(g.patientToTextureMatrix(), g.voxelToPatient({0, 0, 0}));
        QVERIFY(near(tex, {0.5 / 10, 0.5 / 20, 0.5 / 30}));
        QVERIFY(near(g.extentMm(), {5, 20, 60}));
        QVERIFY(g.containsIndex({-0.5, 0, 0}));
        QVERIFY(!g.containsIndex({-0.6, 0, 0}));

        const VolumeGeometry ras = g.convertedTo(PatientFrame::RAS);
        QCOMPARE(int(ras.frame), int(PatientFrame::RAS));
        // the same voxel lands at the converted position
        QVERIFY(near(ras.voxelToPatient(ijk), convert(g.voxelToPatient(ijk), PatientFrame::LPS, PatientFrame::RAS)));
        QVERIFY(ras.validate().ok());
    }

    void invalidGeometryIsRejected()
    {
        VolumeGeometry g;
        g.dims = {0, 1, 1};
        QVERIFY(!g.validate().ok());
        g = {};
        g.spacing = {1, -1, 1};
        QVERIFY(!g.validate().ok());
        g = {};
        g.direction = {Vec3{1, 0, 0}, Vec3{1, 0, 0}, Vec3{0, 0, 1}};
        QVERIFY(!g.validate().ok()); // not orthogonal
        g = {};
        g.direction = {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, -1}};
        QVERIFY(!g.validate().ok()); // left-handed
        g = {};
        g.direction = {Vec3{2, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}};
        QVERIFY(!g.validate().ok()); // not unit
    }

    void imageVolumeValidatesAndSamples()
    {
        VolumeGeometry g;
        g.dims = {2, 2, 2};
        g.spacing = {2, 2, 2};
        // value = i + 10 j + 100 k, stored as int16, HU = stored * 2 - 1000
        std::vector<std::int16_t> v;
        for (int k = 0; k < 2; ++k)
            for (int j = 0; j < 2; ++j)
                for (int i = 0; i < 2; ++i)
                    v.push_back(static_cast<std::int16_t>(i + 10 * j + 100 * k));
        QVERIFY(!ImageVolume::create(g, std::vector<std::int16_t>(7)).ok()); // wrong size
        QVERIFY(!ImageVolume::create(g, v, 0.0, 0.0).ok());                   // zero slope
        auto r = ImageVolume::create(g, v, 2.0, -1000.0);
        QVERIFY(r.ok());
        const auto& img = *r.value();
        QCOMPARE(img.value(1, 1, 1), 111 * 2.0 - 1000.0);
        QCOMPARE(img.minValue(), -1000.0);
        QCOMPARE(img.maxValue(), 111 * 2.0 - 1000.0);
        // halfway between voxels along i: mean of 0 and 1
        QCOMPARE(*img.sample({1, 0, 0}), 0.5 * 2.0 - 1000.0);
        // box centre: mean of all eight
        const double mean = (0 + 1 + 10 + 11 + 100 + 101 + 110 + 111) / 8.0;
        QVERIFY(std::abs(*img.sample({1, 1, 1}) - (mean * 2.0 - 1000.0)) < 1e-9);
        QVERIFY(!img.sample({-1.5, 0, 0}).has_value());   // outside the box
        QVERIFY(img.sample({-0.9, 0, 0}).has_value());    // in the half-voxel margin: clamped
        QCOMPARE(*img.sample({-0.9, 0, 0}), img.value(0, 0, 0));
        QCOMPARE(int(img.type()), int(VoxelType::Int16));
        QCOMPARE(img.textureEncoding().scale, 65535.0);
        QCOMPARE(img.textureEncoding().offset, -32768.0);
    }

    void nonFiniteDataIsRejected()
    {
        VolumeGeometry g;
        g.dims = {2, 1, 1};
        QVERIFY(!ImageVolume::create(g, std::vector<float>{1.0f, std::nanf("")}).ok());
        QVERIFY(ImageVolume::create(g, std::vector<float>{1.0f, 2.0f}).ok());
    }

    void windowLevelMapsRanges()
    {
        const WindowLevel w = WindowLevel::softTissue();
        QCOMPARE(w.low(), -160.0);
        QCOMPARE(w.high(), 240.0);
        QCOMPARE(w.apply(-160.0), 0.0);
        QCOMPARE(w.apply(240.0), 1.0);
        QCOMPARE(w.apply(40.0), 0.5);
        QCOMPARE(w.apply(-5000.0), 0.0);
        QCOMPARE(w.apply(5000.0), 1.0);
        QCOMPARE(WindowLevel::fromRange(0, 100).level, 50.0);
        QCOMPARE((WindowLevel{0, 10}).apply(9.0), 0.0); // hard threshold
        QCOMPARE((WindowLevel{0, 10}).apply(11.0), 1.0);
    }

    void phantomsHaveTheDocumentedStructure()
    {
        auto ct = makeCtPhantom(32, 4.0);
        QVERIFY(ct.ok());
        const auto& v = *ct.value();
        QCOMPARE(v.minValue(), -1000.0);
        QCOMPARE(v.maxValue(), 1000.0);
        QVERIFY(near(v.geometry().centerPatient(), {0, 0, 0}, 1e-9));
        QCOMPARE(*v.sample({0, 0, 0}), 40.0);                              // soft tissue at the centre
        QVERIFY(*v.sample({0.3 * 64, 0, 0}) > 900.0);                      // bone towards +x
        QVERIFY(*v.sample({-0.3 * 64, 0, 0}) < -600.0);                    // cavity towards -x
        QCOMPARE(*v.sample({v.geometry().extentMm().x * 0.49, v.geometry().extentMm().y * 0.49, 0}), -1000.0);

        auto sphere = makeSpherePhantom({16, 16, 16}, {1, 1, 1}, 4.0, 500, 0);
        QVERIFY(sphere.ok());
        QCOMPARE(*sphere.value()->sample({0, 0, 0}), 500.0);
        QCOMPARE(sphere.value()->value(0, 0, 0), 0.0);
        QVERIFY(!makeSpherePhantom({0, 16, 16}, {1, 1, 1}, 4.0, 1, 0).ok());
    }

    void libraryHandlesAreGenerational()
    {
        VolumeLibrary lib, other;
        auto vol = makeSpherePhantom({4, 4, 4}, {1, 1, 1}, 1.0, 1, 0).value();
        auto h = lib.add(vol);
        QVERIFY(h.ok());
        QVERIFY(lib.contains(h.value()));
        QCOMPARE(lib.revision(h.value()), 1ull);
        QVERIFY(lib.update(h.value(), vol).ok());
        QCOMPARE(lib.revision(h.value()), 2ull);
        QVERIFY(!other.contains(h.value())); // handles are bound to their library
        QVERIFY(lib.remove(h.value()));
        QVERIFY(!lib.contains(h.value()));
        QVERIFY(lib.volume(h.value()) == nullptr);
        QVERIFY(!lib.update(h.value(), vol).ok());
        auto h2 = lib.add(vol); // slot reused with a new generation: the old handle stays stale
        QVERIFY(h2.ok() && !lib.contains(h.value()) && lib.contains(h2.value()));
        QVERIFY(!lib.add(nullptr).ok());
    }
};

QTEST_MAIN(TstImaging)
#include "tst_imaging.moc"
