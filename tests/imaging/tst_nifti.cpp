// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <QtTest>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#include <mvx/imaging/NiftiIo.hpp>

using namespace mvx;

namespace {

template<class T>
void put(QByteArray& b, int offset, T v, bool bigEndian)
{
    char bytes[sizeof(T)];
    std::memcpy(bytes, &v, sizeof(T));
    if (bigEndian)
        std::reverse(bytes, bytes + sizeof(T));
    b.replace(offset, sizeof(T), bytes, sizeof(T));
}

struct Nifti1 {
    int datatype = 4, bitpix = 16;
    std::array<int, 3> dims{3, 2, 2};
    int ndim = 3;
    int fourthDim = 0;       // > 0: a 4D file with this many volumes
    float pixdim[4]{1, 1, 1, 1}; // qfac, dx, dy, dz
    float sclSlope = 0, sclInter = 0;
    int sformCode = 1, qformCode = 0;
    float srow[3][4]{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
    float quat[3]{0, 0, 0};
    float qoffset[3]{0, 0, 0};
    int units = 2;           // millimetre
    bool bigEndian = false;
    const char* magic = "n+1";
    QByteArray data;

    QByteArray build() const
    {
        QByteArray b(352, '\0');
        put<std::int32_t>(b, 0, 348, bigEndian);
        put<std::int16_t>(b, 40, static_cast<std::int16_t>(fourthDim > 0 ? 4 : ndim), bigEndian);
        for (int a = 0; a < 3; ++a)
            put<std::int16_t>(b, 42 + 2 * a, static_cast<std::int16_t>(dims[static_cast<std::size_t>(a)]), bigEndian);
        if (fourthDim > 0)
            put<std::int16_t>(b, 48, static_cast<std::int16_t>(fourthDim), bigEndian);
        put<std::int16_t>(b, 70, static_cast<std::int16_t>(datatype), bigEndian);
        put<std::int16_t>(b, 72, static_cast<std::int16_t>(bitpix), bigEndian);
        for (int a = 0; a < 4; ++a)
            put<float>(b, 76 + 4 * a, pixdim[a], bigEndian);
        put<float>(b, 108, 352.0f, bigEndian);
        put<float>(b, 112, sclSlope, bigEndian);
        put<float>(b, 116, sclInter, bigEndian);
        b[123] = static_cast<char>(units);
        put<std::int16_t>(b, 252, static_cast<std::int16_t>(qformCode), bigEndian);
        put<std::int16_t>(b, 254, static_cast<std::int16_t>(sformCode), bigEndian);
        for (int a = 0; a < 3; ++a) {
            put<float>(b, 256 + 4 * a, quat[a], bigEndian);
            put<float>(b, 268 + 4 * a, qoffset[a], bigEndian);
        }
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c)
                put<float>(b, 280 + 16 * r + 4 * c, srow[r][c], bigEndian);
        std::memcpy(b.data() + 344, magic, 4);
        return b + data;
    }
};

template<class T>
QByteArray bytesOf(std::initializer_list<T> values, bool bigEndian = false)
{
    QByteArray out(static_cast<qsizetype>(values.size() * sizeof(T)), '\0');
    int at = 0;
    for (T v : values) {
        put<T>(out, at, v, bigEndian);
        at += static_cast<int>(sizeof(T));
    }
    return out;
}

std::uint32_t crc32(const QByteArray& d)
{
    std::uint32_t c = 0xFFFFFFFFu;
    for (char ch : d) {
        c ^= static_cast<std::uint8_t>(ch);
        for (int k = 0; k < 8; ++k)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

/// gzip container around Qt's zlib deflate stream.
QByteArray gzip(const QByteArray& data)
{
    const QByteArray z = qCompress(data, 6); // 4 byte length, 2 byte zlib header, deflate, 4 byte adler32
    QByteArray out("\x1f\x8b\x08\x00\x00\x00\x00\x00\x00\xff", 10);
    out += z.mid(6, z.size() - 10);
    QByteArray trailer(8, '\0');
    put<std::uint32_t>(trailer, 0, crc32(data), false);
    put<std::uint32_t>(trailer, 4, static_cast<std::uint32_t>(data.size()), false);
    return out + trailer;
}

Result<std::shared_ptr<const ImageVolume>> parse(const QByteArray& file)
{
    return readNifti(std::as_bytes(std::span(reinterpret_cast<const unsigned char*>(file.constData()),
                                             static_cast<std::size_t>(file.size()))));
}

bool near(const Vec3& a, const Vec3& b, double tol = 1e-6) { return length(a - b) < tol; }

#define VERIFY_OK(r) QVERIFY2((r).ok(), (r).ok() ? "" : (r).error().message.c_str())
} // namespace

class TstNifti : public QObject {
    Q_OBJECT
private slots:
    void sformGivesRasGeometrySpacingAndOrigin()
    {
        Nifti1 n;
        n.srow[0][0] = 2; n.srow[1][1] = 3; n.srow[2][2] = 4;
        n.srow[0][3] = 10; n.srow[1][3] = 20; n.srow[2][3] = 30;
        n.data = bytesOf<std::int16_t>({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, -12});
        auto r = parse(n.build());
        VERIFY_OK(r);
        const ImageVolume& v = *r.value();
        QCOMPARE(v.type(), VoxelType::Int16);
        QVERIFY(v.geometry().frame == PatientFrame::RAS);
        QCOMPARE(v.geometry().dims[0], 3);
        QCOMPARE(v.geometry().dims[1], 2);
        QCOMPARE(v.geometry().dims[2], 2);
        QVERIFY(near(v.geometry().spacing, {2, 3, 4}));
        QVERIFY(near(v.geometry().origin, {10, 20, 30}));
        QCOMPARE(v.value(0, 0, 0), 1.0);
        QCOMPARE(v.value(2, 0, 0), 3.0);
        QCOMPARE(v.value(0, 1, 0), 4.0);
        QCOMPARE(v.value(2, 1, 1), -12.0);
        QVERIFY(near(v.geometry().voxelToPatient({1, 1, 1}), {12, 23, 34}));
    }

    void leftHandedStorageIsFlippedWithoutMovingVoxels()
    {
        // i runs towards -x (the common LAS storage): det < 0. Voxel 0 sits at x = 5, voxel 2 at x = 3.
        Nifti1 n;
        n.dims = {3, 1, 1};
        n.srow[0][0] = -1;
        n.srow[0][3] = 5;
        n.data = bytesOf<std::int16_t>({100, 200, 300});
        auto r = parse(n.build());
        VERIFY_OK(r);
        const ImageVolume& v = *r.value();
        QVERIFY(near(v.geometry().direction[0], {1, 0, 0}));
        QVERIFY(near(v.geometry().origin, {3, 0, 0}));
        QCOMPARE(v.value(0, 0, 0), 300.0); // the voxel that was at x = 3
        QCOMPARE(v.value(2, 0, 0), 100.0); // the voxel that was at x = 5
        QCOMPARE(*v.sample({5, 0, 0}), 100.0);
        QCOMPARE(*v.sample({3, 0, 0}), 300.0);
    }

    void qformIsUsedWhenThereIsNoSform()
    {
        // 90 degrees about z: i -> +y, j -> -x
        Nifti1 n;
        n.sformCode = 0;
        n.qformCode = 1;
        n.quat[2] = static_cast<float>(std::sqrt(0.5));
        n.pixdim[1] = 2; n.pixdim[2] = 3; n.pixdim[3] = 4;
        n.qoffset[0] = 1; n.qoffset[1] = 2; n.qoffset[2] = 3;
        n.data = bytesOf<std::int16_t>({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12});
        auto r = parse(n.build());
        VERIFY_OK(r);
        const VolumeGeometry& g = r.value()->geometry();
        QVERIFY(near(g.direction[0], {0, 1, 0}, 1e-5));
        QVERIFY(near(g.direction[1], {-1, 0, 0}, 1e-5));
        QVERIFY(near(g.direction[2], {0, 0, 1}, 1e-5));
        QVERIFY(near(g.spacing, {2, 3, 4}, 1e-5));
        QVERIFY(near(g.origin, {1, 2, 3}, 1e-5));
    }

    void pixdimOnlyAndUnits()
    {
        Nifti1 n;
        n.sformCode = 0;
        n.units = 1; // metres
        n.pixdim[1] = 0.001f; n.pixdim[2] = 0.002f; n.pixdim[3] = 0.003f;
        n.data = bytesOf<std::int16_t>({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12});
        auto r = parse(n.build());
        VERIFY_OK(r);
        QVERIFY(near(r.value()->geometry().spacing, {1, 2, 3}, 1e-4));
    }

    void bigEndianFloatKeepsItsTypeAndCarriesTheRescale()
    {
        Nifti1 n;
        n.bigEndian = true;
        n.datatype = 16; n.bitpix = 32;
        n.dims = {2, 2, 1};
        n.sclSlope = 2.0f; n.sclInter = -10.0f;
        n.data = bytesOf<float>({1.5f, -2.0f, 0.25f, 100.0f}, true);
        auto r = parse(n.build());
        VERIFY_OK(r);
        const ImageVolume& v = *r.value();
        QCOMPARE(v.type(), VoxelType::Float32);
        QCOMPARE(v.rescaleSlope(), 2.0);
        QCOMPARE(v.rescaleIntercept(), -10.0);
        QCOMPARE(v.stored(1, 1, 0), 100.0);
        QCOMPARE(v.value(1, 1, 0), 190.0);
    }

    void unsignedAndSignedByteHandling()
    {
        Nifti1 n;
        n.datatype = 2; n.bitpix = 8;
        n.dims = {2, 1, 1};
        n.data = QByteArray("\x01\xff", 2);
        auto u = parse(n.build());
        VERIFY_OK(u);
        QCOMPARE(u.value()->type(), VoxelType::UInt8);
        QCOMPARE(u.value()->value(1, 0, 0), 255.0);

        n.datatype = 256; // int8
        auto s = parse(n.build());
        VERIFY_OK(s);
        QCOMPARE(s.value()->type(), VoxelType::Int16);
        QCOMPARE(s.value()->value(1, 0, 0), -1.0);
    }

    void otherTypesAreNarrowedLosslessly()
    {
        Nifti1 n;
        n.dims = {4, 1, 1};
        n.datatype = 8; n.bitpix = 32; // int32
        n.data = bytesOf<std::int32_t>({-1000, 0, 5, 3000});
        auto a = parse(n.build());
        VERIFY_OK(a);
        QCOMPARE(a.value()->type(), VoxelType::Int16);
        QCOMPARE(a.value()->value(0, 0, 0), -1000.0);

        n.datatype = 768; // uint32 beyond int16 but within uint16
        n.data = bytesOf<std::uint32_t>({0, 40000, 65535, 7});
        auto b = parse(n.build());
        VERIFY_OK(b);
        QCOMPARE(b.value()->type(), VoxelType::UInt16);
        QCOMPARE(b.value()->value(1, 0, 0), 40000.0);

        n.datatype = 64; n.bitpix = 64; // float64 with a fraction
        n.data = bytesOf<double>({0.5, -1.0, 2.0, 3.0});
        auto c = parse(n.build());
        VERIFY_OK(c);
        QCOMPARE(c.value()->type(), VoxelType::Float32);
        QCOMPARE(c.value()->value(0, 0, 0), 0.5);

        n.datatype = 64; // float64 holding integers (a CT in HU)
        n.data = bytesOf<double>({-1024.0, 0.0, 40.0, 1500.0});
        auto d = parse(n.build());
        VERIFY_OK(d);
        QCOMPARE(d.value()->type(), VoxelType::Int16);
        QCOMPARE(d.value()->value(0, 0, 0), -1024.0);

        n.datatype = 1024; n.bitpix = 64; // int64 beyond 16 bits
        n.data = bytesOf<std::int64_t>({1, 2, 3, 100000});
        auto e = parse(n.build());
        VERIFY_OK(e);
        QCOMPARE(e.value()->type(), VoxelType::Float32);
        QCOMPARE(e.value()->value(3, 0, 0), 100000.0);
    }

    void fourDimensionalDataLoadsTheFirstVolume()
    {
        Nifti1 n;
        n.dims = {2, 1, 1};
        n.fourthDim = 3;
        n.data = bytesOf<std::int16_t>({1, 2, 10, 20, 100, 200});
        auto r = parse(n.build());
        VERIFY_OK(r);
        QCOMPARE(r.value()->geometry().dims[2], 1);
        QCOMPARE(r.value()->value(1, 0, 0), 2.0);
    }

    void twoDimensionalDataIsOneSlice()
    {
        Nifti1 n;
        n.ndim = 2;
        n.dims = {3, 2, 1};
        n.data = bytesOf<std::int16_t>({1, 2, 3, 4, 5, 6});
        auto r = parse(n.build());
        VERIFY_OK(r);
        QCOMPARE(r.value()->geometry().dims[2], 1);
        QCOMPARE(r.value()->value(2, 1, 0), 6.0);
    }

    void gzipCompressedFilesLoad()
    {
        Nifti1 n;
        n.dims = {8, 8, 4};
        QVector<std::int16_t> v;
        for (int i = 0; i < 8 * 8 * 4; ++i)
            v.push_back(static_cast<std::int16_t>(i % 97 - 40));
        n.data = QByteArray(reinterpret_cast<const char*>(v.constData()), static_cast<qsizetype>(v.size() * 2));
        const QByteArray plain = n.build();
        auto r = parse(gzip(plain));
        VERIFY_OK(r);
        QCOMPARE(r.value()->value(3, 2, 1), static_cast<double>(v[3 + 8 * 2 + 64 * 1]));

        QByteArray corrupt = gzip(plain);
        corrupt[corrupt.size() - 6] = static_cast<char>(corrupt[corrupt.size() - 6] ^ 0x55); // CRC
        QVERIFY(!parse(corrupt).ok());
        QVERIFY(!parse(gzip(plain).left(gzip(plain).size() / 2)).ok());
    }

    void nifti2Loads()
    {
        QByteArray b(544, '\0');
        put<std::int32_t>(b, 0, 540, false);
        std::memcpy(b.data() + 4, "n+2\0\r\n\x1a\n", 8);
        put<std::int16_t>(b, 12, 4, false);
        put<std::int16_t>(b, 14, 16, false);
        put<std::int64_t>(b, 16, 3, false); // dim[0]
        put<std::int64_t>(b, 24, 3, false);
        put<std::int64_t>(b, 32, 2, false);
        put<std::int64_t>(b, 40, 1, false);
        for (int a = 0; a < 4; ++a)
            put<double>(b, 104 + 8 * a, a == 0 ? 1.0 : 0.5 * a, false);
        put<std::int64_t>(b, 168, 544, false);
        put<std::int32_t>(b, 348, 1, false); // sform code
        put<double>(b, 400, 0.5, false);
        put<double>(b, 400 + 24, 7.0, false);
        put<double>(b, 432 + 8, 1.0, false);
        put<double>(b, 464 + 16, 1.5, false);
        put<std::int32_t>(b, 500, 2, false);
        b += bytesOf<std::int16_t>({1, 2, 3, 4, 5, 6});
        auto r = parse(b);
        VERIFY_OK(r);
        const VolumeGeometry& g = r.value()->geometry();
        QVERIFY(near(g.spacing, {0.5, 1.0, 1.5}));
        QVERIFY(near(g.origin, {7, 0, 0}));
        QCOMPARE(r.value()->value(2, 1, 0), 6.0);
    }

    void badInputIsRejected()
    {
        QVERIFY(!parse("definitely not a NIfTI file, just some text that is long enough to have a header " + QByteArray(300, 'x')).ok());
        QVERIFY(!parse(QByteArray()).ok());

        Nifti1 n;
        n.data = bytesOf<std::int16_t>({1, 2, 3}); // 12 voxels announced
        QVERIFY(!parse(n.build()).ok());

        n = Nifti1{};
        n.datatype = 32; // complex64
        n.data = QByteArray(200, '\0');
        QVERIFY(!parse(n.build()).ok());

        n = Nifti1{};
        n.magic = "ni1"; // .hdr/.img pair
        n.data = QByteArray(200, '\0');
        QVERIFY(!parse(n.build()).ok());

        n = Nifti1{};
        n.srow[0][1] = 0.5f; // sheared
        n.data = QByteArray(200, '\0');
        auto sheared = parse(n.build());
        QVERIFY(!sheared.ok());
        QVERIFY(QString::fromStdString(sheared.error().message).contains("sheared"));
    }

    void nanDataIsRejectedByTheVolume()
    {
        Nifti1 n;
        n.datatype = 16; n.bitpix = 32;
        n.dims = {2, 1, 1};
        n.data = bytesOf<float>({1.0f, std::nanf("")});
        QVERIFY(!parse(n.build()).ok());
    }

    void loadsFromAFile()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Nifti1 n;
        n.dims = {2, 2, 1};
        n.data = bytesOf<std::int16_t>({4, 3, 2, 1});
        const QString path = dir.filePath("ünïcode.nii.gz");
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(gzip(n.build()));
        f.close();
        auto r = loadNifti(path.toStdString());
        VERIFY_OK(r);
        QCOMPARE(r.value()->value(1, 1, 0), 1.0);
        QVERIFY(!loadNifti(dir.filePath("missing.nii").toStdString()).ok());
    }
};

QTEST_GUILESS_MAIN(TstNifti)
#include "tst_nifti.moc"
