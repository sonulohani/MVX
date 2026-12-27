// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// What is drawn, and that it agrees with what is picked.

#include "SegmentationRig.hpp"

#include <mvx/rendering/Passes.hpp>

using namespace mvx;
using namespace mvx::test;

namespace {

Image render(SegRig& rig, OffscreenTarget& target, const RenderOptions& base = {})
{
    Image out;
    RenderOptions options = base;
    options.readback = [&](Image img) { out = std::move(img); };
    const auto stats = rig.engine->render(rig.scene, rig.camera, RenderTargetInfo::fromOffscreen(target), options);
    if (!stats)
        qWarning() << QString::fromStdString(stats.error().message);
    return out;
}

std::unique_ptr<OffscreenTarget> target(SegRig& rig, int samples = 1)
{
    auto t = OffscreenTarget::create(rig.engine->graphics(), Size(kViewSize, kViewSize), rhi::Texture::RGBA8, samples);
    return t ? std::move(t).value() : nullptr;
}

/// Distinct saturated colours.
LabelTable palette(float opacity = 1.0f)
{
    LabelTable t;
    const Vec3f colors[]{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 1, 0}, {0, 1, 1}, {1, 0, 1}};
    for (std::uint32_t id = 1; id <= 6; ++id)
        t.set({id, "label", colors[id - 1], opacity});
    return t;
}

bool closeColor(const Color& a, const Color& b, int levels = 2)
{
    return std::abs(a.r - b.r) <= levels && std::abs(a.g - b.g) <= levels && std::abs(a.b - b.b) <= levels;
}

Color colorOf(const Vec3f& c) { return Color(int(c.x * 255 + 0.5f), int(c.y * 255 + 0.5f), int(c.z * 255 + 0.5f)); }

} // namespace

class SegmentationRenderTest : public QObject {
    Q_OBJECT
private slots:
    void theImageShowsWhatPickingReports_data()
    {
        QTest::addColumn<bool>("slice");
        QTest::addColumn<bool>("perspective");
        QTest::newRow("3D orthographic") << false << false;
        QTest::newRow("3D perspective") << false << true;
        QTest::newRow("oblique slice") << true << false;
    }
    void theImageShowsWhatPickingReports()
    {
        QFETCH(bool, slice);
        QFETCH(bool, perspective);
        MVX_SEG_OR_SKIP(rig);
        if (perspective) {
            CameraComponent c;
            c.fovY = radians(30);
            c.nearPlane = 10;
            rig.scene.addComponent<CameraComponent>(rig.camera, c);
        }
        const VolumeGeometry g = centred({83, 71, 59}, {1.2, 1.5, 1.9});
        const auto h = rig.addLabels(g, randomRegions(g.dims, 13, 9, {1, 2, 3, 4, 5, 6}), palette());
        SegmentationComponent c;
        c.labels = h;
        c.shaded = false;
        c.style = slice ? SegmentationStyle::Filled : SegmentationStyle::Boundary; // 3D: one opaque surface
        c.mode = slice ? SegmentationViewMode::Slice : SegmentationViewMode::Volume;
        c.slice = {{0, 0, 2}, normalized(Vec3{0.3, 0.2, 0.9})};
        Transform t;
        t.rotation = normalized(Quat{0.9, 0.2, -0.3, 0.1});
        rig.addSegmentation(c, t);
        const auto view = target(rig);
        QVERIFY(view);
        const Image image = render(rig, *view);
        const Color background = pixelColor(image, 0, 0);
        const LabelTable table = palette();

        std::mt19937 rng(4);
        int labelled = 0, different = 0;
        constexpr int kSamples = 400;
        for (int i = 0; i < kSamples; ++i) {
            const Point p(50 + int(rng() % 100), 50 + int(rng() % 100));
            const auto hits = rig.pickSeg(p);
            const Color expected =
                hits.empty() ? background : colorOf(table.find(hits[0].as<SegmentationPickDetail>()->labelId)->color);
            labelled += hits.empty() ? 0 : 1;
            different += closeColor(pixelColor(image, p.x(), p.y()), expected) ? 0 : 1;
        }
        QVERIFY(labelled > 100);
        // the same traversal from the same ray: only pixels whose ray grazes a voxel edge may differ
        QVERIFY2(different <= kSamples / 200, qPrintable(QString::number(different)));
        MVX_VERIFY_CLEAN(rig);
    }

    void overlayComposesOverTheImageInEveryTransparencyMode_data()
    {
        QTest::addColumn<int>("mode");
        QTest::addColumn<int>("samples");
        QTest::newRow("sorted") << int(TransparencyMode::Sorted) << 1;
        QTest::newRow("sorted, 4x MSAA") << int(TransparencyMode::Sorted) << 4;
        QTest::newRow("weighted blended") << int(TransparencyMode::WeightedBlended) << 1;
        QTest::newRow("depth peeling") << int(TransparencyMode::DepthPeeling) << 1;
        QTest::newRow("A-buffer") << int(TransparencyMode::ABuffer) << 1;
    }
    void overlayComposesOverTheImageInEveryTransparencyMode()
    {
        QFETCH(int, mode);
        QFETCH(int, samples);
        MVX_SEG_OR_SKIP(rig, [](EngineBuilder& b) {
            RenderGraph g;
            g.addPass<OpaquePass>(g.viewColor(), g.viewDepth());
            addTranslucentPassesForAllModes(g);
            b.setRenderGraph(std::move(g));
        });
        if (!supportsSamples(rig.engine->graphics().rhi(), samples))
            QSKIP("sample count not supported");
        rig.engine->setTransparency(TransparencyMode(mode), 4);

        const VolumeGeometry g = centred({8, 8, 8}, {10, 10, 10});
        const auto ct = rig.volumes->add(ImageVolume::create(g, std::vector<std::int16_t>(512, 40)).value()).value();
        std::vector<std::uint8_t> voxels(512, 0);
        for (int k = 0; k < 8; ++k)
            for (int j = 0; j < 8; ++j)
                for (int i = 4; i < 8; ++i)
                    voxels[std::size_t(i + 8 * (j + 8 * k))] = 1; // the +x half
        LabelTable table;
        table.set({1, "half", {1, 0, 0}, 0.5f});
        const auto h = rig.addLabels(g, voxels, table);

        VolumeComponent v;
        v.volume = ct;
        v.mode = VolumeRenderMode::Slice;
        v.window = WindowLevel::fromRange(-60, 140); // 40 HU is mid grey
        v.transferFunction = TransferFunction::opaqueGrayscale();
        rig.scene.addComponent<VolumeComponent>(rig.scene.createEntity("ct"), v);
        SegmentationComponent c;
        c.labels = h;
        c.sourceVolume = ct;
        c.mode = SegmentationViewMode::Slice;
        rig.addSegmentation(c);

        const auto view = target(rig, samples);
        QVERIFY(view);
        Image image = render(rig, *view);
        const Color plain = pixelColor(image, 80, 100);   // background label: the image only
        const Color tinted = pixelColor(image, 120, 100); // labelled half
        QVERIFY2(plain.r == plain.g && plain.g == plain.b && plain.r > 100 && plain.r < 155, qPrintable(plain.name()));
        QVERIFY2(tinted.r > tinted.g + 30 && tinted.r > tinted.b + 30, qPrintable(tinted.name()));
        if (mode != int(TransparencyMode::WeightedBlended)) { // weighted blending only approximates "over"
            const Color over((255 + plain.r) / 2, plain.g / 2, plain.b / 2);
            QVERIFY2(closeColor(tinted, over, 3), qPrintable(tinted.name()));
        }
        // picking does not depend on the mode
        const auto hits = rig.pickSeg(Point(120, 100));
        QCOMPARE(hits.size(), std::size_t{1});
        MVX_VERIFY_CLEAN(rig);
    }

    void boundaryHighlightVisibilityAndOpacity()
    {
        MVX_SEG_OR_SKIP(rig);
        const VolumeGeometry g = centred({8, 8, 1}, {10, 10, 10});
        std::vector<std::uint8_t> voxels(64, 0);
        for (int j = 2; j < 6; ++j)
            for (int i = 2; i < 6; ++i)
                voxels[std::size_t(i + 8 * j)] = 2; // a 40 mm square in the middle: pixels 80..119
        const auto h = rig.addLabels(g, voxels, palette(1.0f));
        SegmentationComponent c;
        c.labels = h;
        c.mode = SegmentationViewMode::Slice;
        c.boundaryWidthPixels = 2;
        const Entity e = rig.addSegmentation(c);
        const auto view = target(rig);
        QVERIFY(view);
        Image image = render(rig, *view);
        const Color background = pixelColor(image, 10, 10), green(0, 255, 0);
        QCOMPARE(pixelColor(image, 100, 100), green);
        QCOMPARE(pixelColor(image, 80, 100), green);
        QCOMPARE(pixelColor(image, 78, 100), background);

        rig.scene.patchComponent<SegmentationComponent>(e, [](SegmentationComponent& s) {
            s.style = SegmentationStyle::Boundary;
        });
        image = render(rig, *view);
        QCOMPARE(pixelColor(image, 80, 100), green);
        QCOMPARE(pixelColor(image, 119, 100), green);
        QCOMPARE(pixelColor(image, 100, 80), green);
        QCOMPARE(pixelColor(image, 84, 100), background);
        QCOMPARE(pixelColor(image, 100, 100), background);

        rig.scene.patchComponent<SegmentationComponent>(e, [](SegmentationComponent& s) {
            s.style = SegmentationStyle::Filled;
            s.highlightedLabel = 2;
        });
        image = render(rig, *view);
        QCOMPARE(pixelColor(image, 80, 100), Color(255, 255, 255)); // outline
        const Color inside = pixelColor(image, 100, 100);
        QVERIFY(inside.g == 255 && inside.r > 60); // brighter

        rig.scene.patchComponent<SegmentationComponent>(e, [](SegmentationComponent& s) { s.highlightedLabel = 0; });
        SegmentationLabel l = rig.labels->snapshot(h).table->resolve(2);
        l.opacity = 0.5f;
        QVERIFY(rig.labels->setLabel(h, l));
        image = render(rig, *view);
        const Color half(background.r / 2, (background.g + 255) / 2, background.b / 2);
        QVERIFY2(closeColor(pixelColor(image, 100, 100), half), qPrintable(pixelColor(image, 100, 100).name()));
        l.visible = false;
        QVERIFY(rig.labels->setLabel(h, l));
        image = render(rig, *view);
        QCOMPARE(pixelColor(image, 100, 100), background);
        QCOMPARE(rig.segmentation->textureUploads(), std::uint64_t{1});
        MVX_VERIFY_CLEAN(rig);
    }

    void meshesInFrontOccludeAndClipPlanesCut()
    {
        MVX_SEG_OR_SKIP(rig);
        const auto h = rig.addLabels(centred({4, 4, 4}, {10, 10, 10}), std::vector<std::uint8_t>(64, 2), palette());
        SegmentationComponent c;
        c.labels = h;
        c.shaded = false;
        rig.addSegmentation(c);
        const Entity box = rig.addMesh(quad(10), Transform::fromTranslation({0, 0, 50}));
        rig.scene.patchComponent<MaterialComponent>(box, [](MaterialComponent& m) {
            m.shading = ShadingModel::Unlit;
            m.baseColor = {1, 1, 1, 1};
        });
        const auto view = target(rig);
        QVERIFY(view);
        Image image = render(rig, *view);
        QCOMPARE(pixelColor(image, 100, 100), Color(255, 255, 255));
        QCOMPARE(pixelColor(image, 115, 100), Color(0, 255, 0));
        RenderOptions clipped;
        clipped.clipPlanes = {ClipPlane{{-1, 0, 0}, 0.0f}}; // keep x <= 0
        image = render(rig, *view, clipped);
        const Color background = pixelColor(image, 0, 0);
        QCOMPARE(pixelColor(image, 115, 100), background);
        QCOMPARE(pixelColor(image, 85, 100), Color(0, 255, 0));
        MVX_VERIFY_CLEAN(rig);
    }

    void repeatedFramesDoNotUploadAgain()
    {
        MVX_SEG_OR_SKIP(rig);
        const auto phantom = makeSegmentedPhantom().value();
        const auto h = rig.labels->add(phantom.labels, phantom.table).value();
        rig.addSegmentation(h);
        const auto view = target(rig);
        QVERIFY(view);
        for (int i = 0; i < 8; ++i)
            QVERIFY(!render(rig, *view).data.empty());
        QCOMPARE(rig.segmentation->textureUploads(), std::uint64_t{1});
        QVERIFY(rig.labels->update(h, phantom.labels));
        render(rig, *view);
        QCOMPARE(rig.segmentation->textureUploads(), std::uint64_t{2});
        MVX_VERIFY_CLEAN(rig);
    }
};

QTEST_GUILESS_MAIN(SegmentationRenderTest)
#include "tst_segmentation_render.moc"
