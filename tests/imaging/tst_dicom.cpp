// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <QtTest>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

#include <mvx/imaging/DicomIo.hpp>

using namespace mvx;

namespace {

enum class Syntax { ExplicitLE, ImplicitLE, ExplicitBE, Jpeg };

struct Writer {
    Syntax syntax = Syntax::ExplicitLE;
    bool ex() const { return syntax != Syntax::ImplicitLE; }
    bool be() const { return syntax == Syntax::ExplicitBE; }

    QByteArray u16(quint16 v) const
    {
        QByteArray b(2, '\0');
        b[be() ? 0 : 1] = static_cast<char>(v >> 8);
        b[be() ? 1 : 0] = static_cast<char>(v & 0xFF);
        return b;
    }
    QByteArray u32(quint32 v) const
    {
        QByteArray b;
        if (be())
            for (int s = 24; s >= 0; s -= 8)
                b.append(static_cast<char>((v >> s) & 0xFF));
        else
            for (int s = 0; s <= 24; s += 8)
                b.append(static_cast<char>((v >> s) & 0xFF));
        return b;
    }

    static bool longVr(const char* vr)
    {
        for (const char* l : {"OB", "OW", "SQ", "UN", "UT"})
            if (!std::strncmp(vr, l, 2))
                return true;
        return false;
    }

    QByteArray element(quint16 g, quint16 e, const char* vr, QByteArray value, char pad = ' ') const
    {
        if (value.size() % 2)
            value.append(pad);
        QByteArray out = u16(g) + u16(e);
        if (!ex()) {
            out += u32(static_cast<quint32>(value.size()));
        } else if (longVr(vr)) {
            out += QByteArray(vr, 2) + QByteArray(2, '\0') + u32(static_cast<quint32>(value.size()));
        } else {
            out += QByteArray(vr, 2) + u16(static_cast<quint16>(value.size()));
        }
        return out + value;
    }
    QByteArray str(quint16 g, quint16 e, const char* vr, const QString& s) const
    {
        return element(g, e, vr, s.toLatin1(), !std::strcmp(vr, "UI") ? '\0' : ' ');
    }
    QByteArray us(quint16 g, quint16 e, int v) const { return element(g, e, "US", u16(static_cast<quint16>(v))); }

    /// Sequence with undefined length holding one undefined-length item with one nested element.
    QByteArray sequence(quint16 g, quint16 e) const
    {
        QByteArray out = u16(g) + u16(e);
        if (ex())
            out += QByteArray("SQ\0\0", 4);
        out += u32(0xFFFFFFFFu);
        out += u16(0xFFFE) + u16(0xE000) + u32(0xFFFFFFFFu);
        out += str(0x0008, 0x1150, "UI", "1.2.840.10008.5.1.4.1.1.2");
        out += u16(0xFFFE) + u16(0xE00D) + u32(0);
        out += u16(0xFFFE) + u16(0xE0DD) + u32(0);
        return out;
    }
};

struct Image {
    QString series = "1.2.3.4";
    QString study = "1.2.3";
    int seriesNumber = 1;
    int instance = 1;
    double position[3]{0, 0, 0};
    double orientation[6]{1, 0, 0, 0, 1, 0};
    QString pixelSpacing = "0.75\\0.5"; // row spacing, column spacing
    QString sliceThickness = "2.5";
    int rows = 3, cols = 4;
    int bitsAllocated = 16, bitsStored = 16, pixelRepresentation = 1;
    QString slope = "1", intercept = "-1024";
    QString photometric = "MONOCHROME2";
    QString modality = "CT";
    int frames = 0;
    bool withSequence = false;
    Syntax syntax = Syntax::ExplicitLE;
    QVector<int> pixels;
    bool noPositionTags = false;

    QByteArray build() const
    {
        Writer w;
        w.syntax = syntax;
        Writer meta; // group 0002 is always explicit VR little endian
        const char* ts = "1.2.840.10008.1.2.1";
        switch (syntax) {
        case Syntax::ImplicitLE: ts = "1.2.840.10008.1.2"; break;
        case Syntax::ExplicitBE: ts = "1.2.840.10008.1.2.2"; break;
        case Syntax::Jpeg: ts = "1.2.840.10008.1.2.4.50"; break;
        case Syntax::ExplicitLE: break;
        }
        QByteArray file(128, '\0');
        file += "DICM";
        file += meta.str(0x0002, 0x0010, "UI", ts);

        file += w.str(0x0008, 0x0060, "CS", modality);
        file += w.str(0x0008, 0x103E, "LO", "Test series");
        if (withSequence)
            file += w.sequence(0x0008, 0x1140);
        file += w.str(0x0018, 0x0050, "DS", sliceThickness);
        file += w.str(0x0020, 0x000D, "UI", study);
        file += w.str(0x0020, 0x000E, "UI", series);
        file += w.str(0x0020, 0x0011, "IS", QString::number(seriesNumber));
        file += w.str(0x0020, 0x0013, "IS", QString::number(instance));
        if (!noPositionTags) {
            file += w.str(0x0020, 0x0032, "DS",
                          QString("%1\\%2\\%3").arg(position[0], 0, 'f', 6).arg(position[1], 0, 'f', 6).arg(position[2], 0, 'f', 6));
            file += w.str(0x0020, 0x0037, "DS",
                          QString("%1\\%2\\%3\\%4\\%5\\%6").arg(orientation[0], 0, 'f', 6).arg(orientation[1], 0, 'f', 6)
                              .arg(orientation[2], 0, 'f', 6).arg(orientation[3], 0, 'f', 6)
                              .arg(orientation[4], 0, 'f', 6).arg(orientation[5], 0, 'f', 6));
        }
        file += w.us(0x0028, 0x0002, 1);
        file += w.str(0x0028, 0x0004, "CS", photometric);
        if (frames > 0)
            file += w.str(0x0028, 0x0008, "IS", QString::number(frames));
        file += w.us(0x0028, 0x0010, rows);
        file += w.us(0x0028, 0x0011, cols);
        file += w.str(0x0028, 0x0030, "DS", pixelSpacing);
        file += w.us(0x0028, 0x0100, bitsAllocated);
        file += w.us(0x0028, 0x0101, bitsStored);
        file += w.us(0x0028, 0x0102, bitsStored - 1);
        file += w.us(0x0028, 0x0103, pixelRepresentation);
        file += w.str(0x0028, 0x1052, "DS", intercept);
        file += w.str(0x0028, 0x1053, "DS", slope);

        if (syntax == Syntax::Jpeg) {
            file += w.u16(0x7FE0) + w.u16(0x0010) + QByteArray("OB\0\0", 4) + w.u32(0xFFFFFFFFu);
            file += w.u16(0xFFFE) + w.u16(0xE000) + w.u32(0) + w.u16(0xFFFE) + w.u16(0xE0DD) + w.u32(0);
            return file;
        }
        QByteArray data;
        for (int v : pixels) {
            if (bitsAllocated == 8) {
                data.append(static_cast<char>(v));
            } else {
                data += w.u16(static_cast<quint16>(v));
            }
        }
        file += w.element(0x7FE0, 0x0010, bitsAllocated == 8 ? "OB" : "OW", data, '\0');
        return file;
    }

    void write(const QString& path) const
    {
        QFile f(path);
        QVERIFY2(f.open(QIODevice::WriteOnly), "cannot create a test file");
        f.write(build());
    }
};

bool near(const Vec3& a, const Vec3& b, double tol = 1e-6) { return length(a - b) < tol; }

QVector<int> ramp(int count, int base)
{
    QVector<int> v;
    for (int i = 0; i < count; ++i)
        v.push_back(base + i);
    return v;
}

/// Four 4x3 slices 2.5 mm apart. File names and instance numbers deliberately disagree with the position order.
void writeSeries(const QString& dir, Syntax syntax = Syntax::ExplicitLE, const QString& series = "1.2.3.4")
{
    const int order[4] = {2, 0, 3, 1}; // slice index stored in file n
    for (int n = 0; n < 4; ++n) {
        Image im;
        im.series = series;
        im.syntax = syntax;
        im.instance = 10 - n;
        im.position[0] = -100;
        im.position[1] = -50;
        im.position[2] = 2.5 * order[n];
        im.pixels = ramp(12, 100 * order[n]);
        im.write(QDir(dir).filePath(QString("f%1.dcm").arg(n)));
    }
}

#define VERIFY_OK(r) QVERIFY2((r).ok(), (r).ok() ? "" : (r).error().message.c_str())
} // namespace

class TstDicom : public QObject {
    Q_OBJECT
private slots:
    void seriesIsOrderedByPositionAndPlacedInLps_data()
    {
        QTest::addColumn<int>("syntax");
        QTest::newRow("explicit little endian") << int(Syntax::ExplicitLE);
        QTest::newRow("implicit little endian") << int(Syntax::ImplicitLE);
        QTest::newRow("explicit big endian") << int(Syntax::ExplicitBE);
    }
    void seriesIsOrderedByPositionAndPlacedInLps()
    {
        QFETCH(int, syntax);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        writeSeries(dir.path(), static_cast<Syntax>(syntax));
        QFile notes(dir.filePath("notes.txt")); // other files are ignored
        QVERIFY(notes.open(QIODevice::WriteOnly));
        notes.write("not a DICOM file");
        notes.close();

        auto r = loadDicomSeries(dir.path().toStdString());
        VERIFY_OK(r);
        const ImageVolume& v = *r.value().volume;
        const VolumeGeometry& g = v.geometry();
        QCOMPARE(g.dims[0], 4);
        QCOMPARE(g.dims[1], 3);
        QCOMPARE(g.dims[2], 4);
        QVERIFY(g.frame == PatientFrame::LPS);
        QVERIFY(near(g.spacing, {0.5, 0.75, 2.5})); // columns are 0.5 apart, rows 0.75
        QVERIFY(near(g.origin, {-100, -50, 0}));
        QVERIFY(near(g.direction[2], {0, 0, 1}));
        QCOMPARE(v.type(), VoxelType::Int16);
        QCOMPARE(v.rescaleIntercept(), -1024.0);
        // slice k holds 100*k + pixel index
        QCOMPARE(v.stored(0, 0, 0), 0.0);
        QCOMPARE(v.stored(3, 2, 0), 11.0);
        QCOMPARE(v.stored(1, 1, 2), 205.0);
        QCOMPARE(v.stored(0, 0, 3), 300.0);
        QCOMPARE(v.value(0, 0, 3), 300.0 - 1024.0);

        const DicomSeriesInfo& info = r.value().info;
        QCOMPARE(info.imageCount, 4);
        QCOMPARE(QString::fromStdString(info.modality), QString("CT"));
        QCOMPARE(QString::fromStdString(info.seriesDescription), QString("Test series"));
        QCOMPARE(info.rows, 3);
        QCOMPARE(info.columns, 4);
    }

    void descendingPositionsAndObliqueOrientationWork()
    {
        // slices listed from high z to low z, plane rotated 90 degrees about z
        QTemporaryDir dir;
        for (int n = 0; n < 3; ++n) {
            Image im;
            im.instance = n;
            const double o[6] = {0, 1, 0, -1, 0, 0}; // row -> +y, column -> -x
            std::copy(o, o + 6, im.orientation);
            im.position[0] = 10; im.position[1] = 20; im.position[2] = 100 - 3.0 * n;
            im.pixels = ramp(12, 10 * n);
            im.write(dir.filePath(QString("s%1").arg(n)));
        }
        auto r = loadDicomSeries(dir.path().toStdString());
        VERIFY_OK(r);
        const VolumeGeometry& g = r.value().volume->geometry();
        QVERIFY(near(g.direction[0], {0, 1, 0}));
        QVERIFY(near(g.direction[1], {-1, 0, 0}));
        QVERIFY(near(g.direction[2], {0, 0, 1})); // row x column = +z
        QVERIFY(near(g.origin, {10, 20, 94}));    // the first slice along the normal is the lowest z
        QVERIFY(near(g.spacing, {0.5, 0.75, 3.0}));
        QCOMPARE(r.value().volume->stored(0, 0, 0), 20.0); // the z = 94 slice is file index 2
    }

    void singleSliceUsesSliceThickness()
    {
        QTemporaryDir dir;
        Image im;
        im.noPositionTags = true;
        im.sliceThickness = "5";
        im.pixels = ramp(12, 0);
        im.write(dir.filePath("only.dcm"));
        auto r = loadDicomSeries(dir.path().toStdString());
        VERIFY_OK(r);
        QCOMPARE(r.value().volume->geometry().dims[2], 1);
        QCOMPARE(r.value().volume->geometry().spacing.z, 5.0);
    }

    void unsignedAndPartialBitDepths()
    {
        QTemporaryDir dir;
        Image im;
        im.pixelRepresentation = 0;
        im.bitsStored = 12;
        im.intercept = "0";
        im.pixels = {0x0FFF, 0xF123, 5, 0, 1, 2, 3, 4, 5, 6, 7, 8}; // 0xF123 has garbage above bit 12
        im.write(dir.filePath("a.dcm"));
        auto r = loadDicomSeries(dir.path().toStdString());
        VERIFY_OK(r);
        QCOMPARE(r.value().volume->type(), VoxelType::UInt16);
        QCOMPARE(r.value().volume->stored(0, 0, 0), 4095.0);
        QCOMPARE(r.value().volume->stored(1, 0, 0), double(0x0123));

        QTemporaryDir dir2;
        Image s;
        s.pixelRepresentation = 1;
        s.bitsStored = 12;
        s.intercept = "0";
        s.pixels = {0x0FFF, 0x0800, 5, 0, 1, 2, 3, 4, 5, 6, 7, 8}; // -1 and -2048 in 12 bits
        s.write(dir2.filePath("a.dcm"));
        auto q = loadDicomSeries(dir2.path().toStdString());
        VERIFY_OK(q);
        QCOMPARE(q.value().volume->type(), VoxelType::Int16);
        QCOMPARE(q.value().volume->stored(0, 0, 0), -1.0);
        QCOMPARE(q.value().volume->stored(1, 0, 0), -2048.0);

        QTemporaryDir dir3;
        Image b;
        b.bitsAllocated = 8; b.bitsStored = 8; b.pixelRepresentation = 0;
        b.intercept = "0";
        b.pixels = {0, 255, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
        b.write(dir3.filePath("a.dcm"));
        auto u8 = loadDicomSeries(dir3.path().toStdString());
        VERIFY_OK(u8);
        QCOMPARE(u8.value().volume->type(), VoxelType::UInt8);
        QCOMPARE(u8.value().volume->stored(1, 0, 0), 255.0);
    }

    void sequencesInTheHeaderAreSkipped_data()
    {
        QTest::addColumn<int>("syntax");
        QTest::newRow("explicit") << int(Syntax::ExplicitLE);
        QTest::newRow("implicit") << int(Syntax::ImplicitLE);
    }
    void sequencesInTheHeaderAreSkipped()
    {
        QFETCH(int, syntax);
        QTemporaryDir dir;
        Image im;
        im.syntax = static_cast<Syntax>(syntax);
        im.withSequence = true;
        im.pixels = ramp(12, 0);
        im.write(dir.filePath("a.dcm"));
        auto r = loadDicomSeries(dir.path().toStdString());
        VERIFY_OK(r);
        QCOMPARE(r.value().volume->stored(3, 2, 0), 11.0);
        QCOMPARE(r.value().volume->geometry().dims[0], 4); // elements after the sequence were read
    }

    void differingRescaleBecomesFloatPhysicalValues()
    {
        QTemporaryDir dir;
        for (int n = 0; n < 2; ++n) {
            Image im;
            im.instance = n;
            im.position[2] = 2.5 * n;
            im.slope = n == 0 ? "1" : "2";
            im.intercept = "-10";
            im.pixels = ramp(12, 100);
            im.write(dir.filePath(QString("s%1").arg(n)));
        }
        auto r = loadDicomSeries(dir.path().toStdString());
        VERIFY_OK(r);
        QCOMPARE(r.value().volume->type(), VoxelType::Float32);
        QCOMPARE(r.value().volume->value(0, 0, 0), 90.0);
        QCOMPARE(r.value().volume->value(0, 0, 1), 190.0);
        QCOMPARE(r.value().volume->rescaleSlope(), 1.0);
    }

    void severalSeriesNeedAChoice()
    {
        QTemporaryDir dir;
        writeSeries(dir.path(), Syntax::ExplicitLE, "1.2.3.4");
        for (int n = 0; n < 2; ++n) {
            Image im;
            im.series = "9.9.9";
            im.seriesNumber = 0;
            im.instance = n;
            im.modality = "MR";
            im.position[2] = 1.0 * n;
            im.pixels = ramp(12, 7);
            im.write(dir.filePath(QString("other%1.dcm").arg(n)));
        }
        auto list = listDicomSeries(dir.path().toStdString());
        VERIFY_OK(list);
        QCOMPARE(int(list.value().size()), 2);
        QCOMPARE(QString::fromStdString(list.value()[0].seriesInstanceUid), QString("9.9.9")); // series number 0 first
        QCOMPARE(list.value()[1].imageCount, 4);

        auto ambiguous = loadDicomSeries(dir.path().toStdString());
        QVERIFY(!ambiguous.ok());
        QVERIFY(QString::fromStdString(ambiguous.error().message).contains("seriesInstanceUid"));

        DicomLoadOptions opt;
        opt.seriesInstanceUid = "9.9.9";
        auto mr = loadDicomSeries(dir.path().toStdString(), opt);
        VERIFY_OK(mr);
        QCOMPARE(mr.value().volume->geometry().dims[2], 2);
        QCOMPARE(QString::fromStdString(mr.value().info.modality), QString("MR"));

        opt.seriesInstanceUid = "nope";
        QVERIFY(!loadDicomSeries(dir.path().toStdString(), opt).ok());
    }

    void recursiveOption()
    {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("a/b"));
        writeSeries(dir.filePath("a/b"));
        QVERIFY(!loadDicomSeries(dir.path().toStdString()).ok());
        DicomLoadOptions opt;
        opt.recursive = true;
        auto r = loadDicomSeries(dir.path().toStdString(), opt);
        VERIFY_OK(r);
        QCOMPARE(r.value().volume->geometry().dims[2], 4);
    }

    void explicitFileListIsStrict()
    {
        QTemporaryDir dir;
        writeSeries(dir.path());
        std::vector<std::string> files;
        for (int n = 0; n < 4; ++n)
            files.push_back(dir.filePath(QString("f%1.dcm").arg(n)).toStdString());
        auto r = loadDicomFiles(files);
        VERIFY_OK(r);
        QCOMPARE(r.value().volume->geometry().dims[2], 4);

        QFile junk(dir.filePath("junk.bin"));
        QVERIFY(junk.open(QIODevice::WriteOnly));
        junk.write(QByteArray(500, 'x'));
        junk.close();
        files.push_back(dir.filePath("junk.bin").toStdString());
        QVERIFY(!loadDicomFiles(files).ok());
        QVERIFY(!loadDicomFiles({}).ok());
    }

    void irregularStacksAreRejectedWithAReason()
    {
        auto series = [](std::initializer_list<double> zs, double xShiftPerSlice = 0.0) {
            auto dir = std::make_unique<QTemporaryDir>();
            int n = 0;
            for (double z : zs) {
                Image im;
                im.instance = n;
                im.position[0] = xShiftPerSlice * n;
                im.position[2] = z;
                im.pixels = ramp(12, n);
                im.write(dir->filePath(QString("s%1").arg(n)));
                ++n;
            }
            return dir;
        };
        auto message = [](const QTemporaryDir& d) {
            auto r = loadDicomSeries(d.path().toStdString());
            return r.ok() ? QString() : QString::fromStdString(r.error().message);
        };

        QVERIFY(message(*series({0, 2.5, 5, 7.5})).isEmpty()); // control
        QVERIFY(message(*series({0, 2.5, 5, 10})).contains("not uniform"));
        QVERIFY(message(*series({0, 2.5, 2.5, 5})).contains("same position"));
        QVERIFY(message(*series({0, 2.5, 5, 7.5}, 1.0)).contains("gantry tilt"));
    }

    void unsupportedImagesAreRejectedNotMisread()
    {
        auto load = [](const Image& im) {
            QTemporaryDir dir;
            im.write(dir.filePath("a.dcm"));
            auto r = loadDicomSeries(dir.path().toStdString());
            return r.ok() ? QString() : QString::fromStdString(r.error().message);
        };
        Image base;
        base.pixels = ramp(12, 0);

        Image jpeg = base;
        jpeg.syntax = Syntax::Jpeg;
        QVERIFY(load(jpeg).contains("compressed"));

        Image mono1 = base;
        mono1.photometric = "MONOCHROME1";
        QVERIFY(load(mono1).contains("MONOCHROME2"));

        Image rgb = base;
        rgb.photometric = "RGB";
        QVERIFY(!load(rgb).isEmpty());

        Image multi = base;
        multi.frames = 5;
        QVERIFY(load(multi).contains("multi-frame"));

        Image short32 = base;
        short32.pixels = ramp(5, 0); // less pixel data than rows x columns
        QVERIFY(load(short32).contains("shorter"));

        QVERIFY(load(base).isEmpty()); // control
    }

    void emptyAndMissingDirectories()
    {
        QTemporaryDir dir;
        QVERIFY(!loadDicomSeries(dir.path().toStdString()).ok());
        auto list = listDicomSeries(dir.path().toStdString());
        VERIFY_OK(list);
        QVERIFY(list.value().empty());
        QVERIFY(!loadDicomSeries(dir.filePath("missing").toStdString()).ok());
        QVERIFY(!listDicomSeries(dir.filePath("missing").toStdString()).ok());
    }
};

QTEST_GUILESS_MAIN(TstDicom)
#include "tst_dicom.moc"
