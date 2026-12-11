// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// CPU-only tests of render graph compilation, queues and the renderer registry.
// No graphics device is created.

#include <QtTest>

#include <mvx/rendering/RenderGraph.hpp>
#include <mvx/rendering/RenderQueue.hpp>
#include <mvx/rendering/Renderer.hpp>

using namespace mvx;

namespace {

/// A pass that only declares accesses.
class TestPass final : public IRenderPass {
public:
    TestPass(std::string n, std::vector<ResourceId> r, std::vector<ResourceId> w, std::vector<ResourceId> rw = {})
        : m_name(std::move(n)), m_reads(std::move(r)), m_writes(std::move(w)), m_rw(std::move(rw))
    {
    }
    std::string_view name() const override { return m_name; }
    void setup(RenderGraphBuilder& b) override
    {
        for (auto r : m_reads) b.read(r);
        for (auto r : m_writes) b.write(r);
        for (auto r : m_rw) b.readWrite(r);
        for (auto r : m_prev) b.readPrevious(r);
        for (auto p : m_after) b.after(p);
    }
    void execute(RenderPassContext&) override {}
    bool isEnabled(const FrameInfo& f) const override { return !m_disableOddFrames || (f.frameIndex % 2 == 0); }

    std::vector<ResourceId> m_prev;
    std::vector<PassId> m_after;
    bool m_disableOddFrames = false;

private:
    std::string m_name;
    std::vector<ResourceId> m_reads, m_writes, m_rw;
};

std::vector<std::string> orderNames(const CompiledRenderGraph& c)
{
    std::vector<std::string> out;
    for (auto id : c.order())
        out.emplace_back(c.passName(id));
    return out;
}

using Names = std::vector<std::string>;

} // namespace

class TstRenderGraph : public QObject {
    Q_OBJECT
private slots:
    void emptyGraphCompiles()
    {
        RenderGraph g;
        auto c = g.compile();
        QVERIFY(c.ok());
        QVERIFY(c.value().order().empty());
    }
    void dependenciesOverrideRegistrationOrder()
    {
        RenderGraph g;
        const auto tex = g.createTexture("t", {});
        // consumer registered BEFORE producer: resources decide the order
        g.addPass<TestPass>("consumer", std::vector<ResourceId>{tex}, std::vector<ResourceId>{});
        g.addPass<TestPass>("producer", std::vector<ResourceId>{}, std::vector<ResourceId>{tex});
        auto c = g.compile();
        QVERIFY(c.ok());
        QCOMPARE(orderNames(c.value()), (Names{"producer", "consumer"}));
    }
    void writersKeepRegistrationOrderAndReadersComeLast()
    {
        RenderGraph g;
        const auto color = g.viewColor(), depth = g.viewDepth();
        g.addPass<TestPass>("composition", std::vector<ResourceId>{color}, std::vector<ResourceId>{});
        g.addPass<TestPass>("opaque", std::vector<ResourceId>{}, std::vector<ResourceId>{color, depth});
        g.addPass<TestPass>("overlay", std::vector<ResourceId>{depth}, std::vector<ResourceId>{},
                            std::vector<ResourceId>{color});
        auto c = g.compile();
        QVERIFY(c.ok());
        QCOMPARE(orderNames(c.value()), (Names{"opaque", "overlay", "composition"}));
    }
    void independentPassesKeepRegistrationOrder()
    {
        RenderGraph g;
        const auto a = g.createTexture("a", {}), b = g.createTexture("b", {});
        g.addPass<TestPass>("p0", std::vector<ResourceId>{}, std::vector<ResourceId>{a});
        g.addPass<TestPass>("p1", std::vector<ResourceId>{}, std::vector<ResourceId>{b});
        g.addPass<TestPass>("p2", std::vector<ResourceId>{a, b}, std::vector<ResourceId>{});
        auto c = g.compile();
        QVERIFY(c.ok());
        QCOMPARE(orderNames(c.value()), (Names{"p0", "p1", "p2"}));
        // deterministic across compiles
        QCOMPARE(orderNames(g.compile().value()), orderNames(c.value()));
    }
    void cycleIsDetectedAndNamed()
    {
        RenderGraph g;
        const auto a = g.createTexture("a", {}), b = g.createTexture("b", {});
        g.addPass<TestPass>("x", std::vector<ResourceId>{b}, std::vector<ResourceId>{a});
        g.addPass<TestPass>("y", std::vector<ResourceId>{a}, std::vector<ResourceId>{b});
        auto c = g.compile();
        QVERIFY(!c.ok());
        QCOMPARE(c.error().code, ErrorCode::GraphCycle);
        QVERIFY(QString::fromStdString(c.error().message).contains("x"));
        QVERIFY(QString::fromStdString(c.error().message).contains("y"));
    }
    void explicitConstraintsOrderUnrelatedPasses()
    {
        RenderGraph g;
        g.addPass<TestPass>("first", std::vector<ResourceId>{}, std::vector<ResourceId>{});
        g.addPass<TestPass>("second", std::vector<ResourceId>{}, std::vector<ResourceId>{});
        g.addOrderConstraint(PassId{1}, PassId{0}); // second must precede first
        auto c = g.compile();
        QVERIFY(c.ok());
        QCOMPARE(orderNames(c.value()), (Names{"second", "first"}));
    }
    void afterInSetupOrdersPasses()
    {
        RenderGraph g;
        auto& late = g.addPass<TestPass>("late", std::vector<ResourceId>{}, std::vector<ResourceId>{});
        late.m_after.push_back(PassId{1});
        g.addPass<TestPass>("early", std::vector<ResourceId>{}, std::vector<ResourceId>{});
        QCOMPARE(orderNames(g.compile().value()), (Names{"early", "late"}));
    }
    void constraintCycleDetected()
    {
        RenderGraph g;
        g.addPass<TestPass>("a", std::vector<ResourceId>{}, std::vector<ResourceId>{});
        g.addPass<TestPass>("b", std::vector<ResourceId>{}, std::vector<ResourceId>{});
        g.addOrderConstraint(PassId{0}, PassId{1});
        g.addOrderConstraint(PassId{1}, PassId{0});
        QCOMPARE(g.compile().error().code, ErrorCode::GraphCycle);
    }
    void transientReadWithoutProducerIsRejected()
    {
        RenderGraph g;
        const auto t = g.createTexture("orphan", {});
        g.addPass<TestPass>("reader", std::vector<ResourceId>{t}, std::vector<ResourceId>{});
        auto c = g.compile();
        QVERIFY(!c.ok());
        QCOMPARE(c.error().code, ErrorCode::UnresolvedResource);
        QVERIFY(QString::fromStdString(c.error().message).contains("orphan"));
    }
    void importedReadWithoutProducerIsFine()
    {
        RenderGraph g;
        const auto hist = g.importTexture("history");
        g.addPass<TestPass>("reader", std::vector<ResourceId>{hist}, std::vector<ResourceId>{});
        QVERIFY(g.compile().ok());
    }
    void invalidResourceIdRejected()
    {
        RenderGraph g;
        g.addPass<TestPass>("bad", std::vector<ResourceId>{ResourceId{999}}, std::vector<ResourceId>{});
        QCOMPARE(g.compile().error().code, ErrorCode::UnresolvedResource);
    }
    void unusedTransientProducesWarning()
    {
        RenderGraph g;
        (void)g.createTexture("unused", {});
        auto c = g.compile();
        QVERIFY(c.ok());
        QCOMPARE(c.value().warnings().size(), std::size_t{1});
    }
    void readPreviousRunsBeforeWriters()
    {
        RenderGraph g;
        const auto hist = g.importTexture("history");
        g.addPass<TestPass>("update", std::vector<ResourceId>{}, std::vector<ResourceId>{hist});
        auto& use = g.addPass<TestPass>("useOld", std::vector<ResourceId>{}, std::vector<ResourceId>{});
        use.m_prev.push_back(hist);
        QCOMPARE(orderNames(g.compile().value()), (Names{"useOld", "update"}));
    }
    void lifetimesAreComputed()
    {
        RenderGraph g;
        const auto t = g.createTexture("t", {});
        g.addPass<TestPass>("p0", std::vector<ResourceId>{}, std::vector<ResourceId>{t});
        g.addPass<TestPass>("p1", std::vector<ResourceId>{}, std::vector<ResourceId>{});
        g.addPass<TestPass>("p2", std::vector<ResourceId>{t}, std::vector<ResourceId>{});
        auto c = g.compile();
        QVERIFY(c.ok());
        const auto& lt = c.value().lifetimes()[t.value];
        QCOMPARE(lt.firstUse, 0);
        QCOMPARE(lt.lastUse, 2);
    }
    void compiledGraphSharesPassOwnership()
    {
        CompiledRenderGraph compiled;
        {
            RenderGraph g;
            g.addPass<TestPass>("p", std::vector<ResourceId>{}, std::vector<ResourceId>{});
            compiled = g.compile().value();
        } // graph destroyed; compiled keeps the passes alive
        QCOMPARE(std::string(compiled.passName(compiled.order()[0])), std::string("p"));
    }
    void conditionalPassReportsEnabledState()
    {
        RenderGraph g;
        auto& p = g.addPass<TestPass>("cond", std::vector<ResourceId>{}, std::vector<ResourceId>{});
        p.m_disableOddFrames = true;
        auto c = g.compile().value();
        QVERIFY(c.pass(c.order()[0])->isEnabled(FrameInfo{0}));
        QVERIFY(!c.pass(c.order()[0])->isEnabled(FrameInfo{1}));
    }
    void mermaidContainsPassesAndEdges()
    {
        RenderGraph g;
        const auto t = g.createTexture("t", {});
        g.addPass<TestPass>("producer", std::vector<ResourceId>{}, std::vector<ResourceId>{t});
        g.addPass<TestPass>("consumer", std::vector<ResourceId>{t}, std::vector<ResourceId>{});
        const QString m = QString::fromStdString(g.compile().value().toMermaid());
        QVERIFY(m.startsWith("flowchart"));
        QVERIFY(m.contains("producer"));
        QVERIFY(m.contains("-->"));
    }

    // ---- queues ----------------------------------------------------------
    void queueSortsStablyByKey()
    {
        RenderQueue q;
        q.add({5, 0, 0});
        q.add({1, 0, 1});
        q.add({5, 0, 2});
        q.add({0, 0, 3});
        q.sort();
        std::vector<std::uint32_t> payloads;
        for (auto& e : q.entries())
            payloads.push_back(e.payload);
        QCOMPARE(payloads, (std::vector<std::uint32_t>{3, 1, 0, 2})); // ties keep submission order
    }
    void queueSliceForRenderer()
    {
        RenderQueue q;
        q.add({2, 0, 10});
        q.add({1, 1, 20});
        q.add({3, 0, 11});
        q.sort();
        const auto r0 = q.forRenderer(0);
        QCOMPARE(r0.size(), std::size_t{2});
        QCOMPARE(r0.entries()[0].payload, 10u);
        QCOMPARE(q.forRenderer(1).size(), std::size_t{1});
        QVERIFY(q.forRenderer(7).empty());
    }
    void opaqueSortKeyOrdersByLayerPriorityPipelineMaterialDepth()
    {
        using namespace sortkey;
        QVERIFY(opaque(0, 0, 0, 0, 0.5) < opaque(1, 0, 0, 0, 0.5));          // layer first
        QVERIFY(opaque(0, -1, 9, 9, 1.0) < opaque(0, 0, 0, 0, 0.0));         // then priority
        QVERIFY(opaque(0, 0, 1, 9, 1.0) < opaque(0, 0, 2, 0, 0.0));          // then pipeline
        QVERIFY(opaque(0, 0, 1, 1, 1.0) < opaque(0, 0, 1, 2, 0.0));          // then material
        QVERIFY(opaque(0, 0, 1, 1, 0.1) < opaque(0, 0, 1, 1, 0.9));          // front to back
        QVERIFY(transparent(0, 0, 0.9) < transparent(0, 0, 0.1));            // back to front
        QVERIFY(opaque(0, 500, 0, 0, 0) == opaque(0, 127, 0, 0, 0));         // clamped
    }
    void queueSetIsPerCategory()
    {
        RenderQueueSet s;
        s.queue(categories::Opaque).add({1, 0, 0});
        s.queue(RenderCategory::custom(3)).add({1, 0, 1});
        QCOMPARE(s.queue(categories::Opaque).size(), std::size_t{1});
        QCOMPARE(s.queue(categories::Overlay).size(), std::size_t{0});
        QCOMPARE(s.queue(RenderCategory::custom(3)).size(), std::size_t{1});
        s.clear();
        QVERIFY(s.queue(categories::Opaque).empty());
    }

    // ---- renderer registry ---------------------------------------------
    void registryRejectsDuplicatesAndInvalidIds()
    {
        struct R : IRenderer {
            R(const char* n, int order) : name(n), order(order) {}
            RendererTraits traits() const override { return {RendererId::fromName(name), name, order}; }
            void render(RenderContext&, const RenderQueue&) override {}
            const char* name;
            int order;
        };
        struct Bad : IRenderer {
            RendererTraits traits() const override { return {RendererId{}, "bad", 0}; }
            void render(RenderContext&, const RenderQueue&) override {}
        };
        RendererRegistry reg;
        QVERIFY(reg.emplace<R>("a", 5).ok());
        QVERIFY(reg.emplace<R>("b", 1).ok());
        QVERIFY(reg.emplace<R>("c", 5).ok());
        auto dup = reg.emplace<R>("a", 0);
        QVERIFY(!dup.ok());
        QCOMPARE(dup.error().code, ErrorCode::Duplicate);
        QCOMPARE(reg.emplace<Bad>().error().code, ErrorCode::InvalidArgument);
        QCOMPARE(reg.size(), std::size_t{3});
        // draw order: ascending drawOrder, ties by registration order => b, a, c
        QCOMPARE(reg.drawOrder(), (std::vector<std::uint32_t>{1, 0, 2}));
        QVERIFY(reg.find(RendererId::fromName("b")) != nullptr);
        QVERIFY(reg.find(RendererId::fromName("zzz")) == nullptr);
    }
};

QTEST_APPLESS_MAIN(TstRenderGraph)
#include "tst_render_graph.moc"
