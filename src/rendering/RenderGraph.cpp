// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/rendering/RenderGraph.hpp>

#include <algorithm>
#include <set>

namespace mvx {

void RenderGraphBuilder::read(ResourceId id) { m_access.reads.push_back(id); }
void RenderGraphBuilder::readPrevious(ResourceId id) { m_access.readsPrevious.push_back(id); }
void RenderGraphBuilder::write(ResourceId id) { m_access.writes.push_back(id); }
void RenderGraphBuilder::readWrite(ResourceId id)
{
    m_access.reads.push_back(id);
    m_access.writes.push_back(id);
}
void RenderGraphBuilder::after(PassId other) { m_access.after.push_back(other); }

RenderGraph::RenderGraph()
{
    m_viewColor = importTexture("view.color");
    m_viewDepth = importTexture("view.depth");
}

ResourceId RenderGraph::importTexture(std::string name)
{
    m_resources.push_back({std::move(name), ResourceKind::Imported, {}});
    return ResourceId{static_cast<std::uint32_t>(m_resources.size() - 1)};
}

ResourceId RenderGraph::createTexture(std::string name, TextureDesc desc)
{
    m_resources.push_back({std::move(name), ResourceKind::Transient, desc});
    return ResourceId{static_cast<std::uint32_t>(m_resources.size() - 1)};
}

PassId RenderGraph::addPass(std::shared_ptr<IRenderPass> pass)
{
    m_passes.push_back(std::move(pass));
    return PassId{static_cast<std::uint32_t>(m_passes.size() - 1)};
}

void RenderGraph::addOrderConstraint(PassId before, PassId after) { m_constraints.emplace_back(before, after); }

Result<CompiledRenderGraph> RenderGraph::compile() const
{
    const auto passCount = static_cast<std::uint32_t>(m_passes.size());
    const auto resCount = static_cast<std::uint32_t>(m_resources.size());

    // 1. collect declared accesses
    std::vector<RenderGraphBuilder::Access> access(passCount);
    for (std::uint32_t i = 0; i < passCount; ++i) {
        RenderGraphBuilder b;
        m_passes[i]->setup(b);
        access[i] = std::move(b.m_access);
        auto check = [&](const std::vector<ResourceId>& v) -> Result<void> {
            for (auto r : v)
                if (!r.isValid() || r.value >= resCount)
                    return makeError(ErrorCode::UnresolvedResource,
                                     "pass '" + std::string(m_passes[i]->name()) + "' uses an invalid resource id");
            return {};
        };
        for (const auto* v : {&access[i].reads, &access[i].readsPrevious, &access[i].writes})
            if (auto r = check(*v); !r)
                return r.error();
        for (auto p : access[i].after)
            if (!p.isValid() || p.value >= passCount || p.value == i)
                return makeError(ErrorCode::InvalidArgument,
                                 "pass '" + std::string(m_passes[i]->name()) + "' has an invalid after() constraint");
    }

    CompiledRenderGraph out;
    out.m_passes = m_passes;
    out.m_viewColor = m_viewColor;
    out.m_viewDepth = m_viewDepth;
    for (const auto& r : m_resources) {
        out.m_resourceNames.push_back(r.name);
        out.m_resourceKinds.push_back(r.kind);
    }

    // 2. dependency edges (deduplicated)
    std::set<std::pair<std::uint32_t, std::uint32_t>> seen;
    auto addEdge = [&](std::uint32_t from, std::uint32_t to, std::string reason) {
        if (from == to || !seen.insert({from, to}).second)
            return;
        out.m_edges.push_back({PassId{from}, PassId{to}, std::move(reason)});
    };

    for (std::uint32_t r = 0; r < resCount; ++r) {
        std::vector<std::uint32_t> writers, readers, previousReaders;
        for (std::uint32_t p = 0; p < passCount; ++p) {
            const auto has = [&](const std::vector<ResourceId>& v) {
                return std::any_of(v.begin(), v.end(), [&](ResourceId id) { return id.value == r; });
            };
            if (has(access[p].writes))
                writers.push_back(p);
            else if (has(access[p].reads))
                readers.push_back(p);
            if (has(access[p].readsPrevious))
                previousReaders.push_back(p);
        }
        const std::string& rn = m_resources[r].name;
        for (std::size_t k = 1; k < writers.size(); ++k)
            addEdge(writers[k - 1], writers[k], "write order of " + rn);
        if (!writers.empty()) {
            for (auto p : readers)
                addEdge(writers.back(), p, "reads " + rn);
            for (auto p : previousReaders)
                if (std::find(writers.begin(), writers.end(), p) == writers.end())
                    addEdge(p, writers.front(), "reads previous " + rn);
        } else if (!readers.empty() && m_resources[r].kind == ResourceKind::Transient) {
            return makeError(ErrorCode::UnresolvedResource,
                             "transient resource '" + rn + "' is read by pass '" +
                                 std::string(m_passes[readers.front()]->name()) + "' but no pass writes it");
        }
        if (writers.empty() && readers.empty() && previousReaders.empty() &&
            m_resources[r].kind == ResourceKind::Transient)
            out.m_warnings.push_back("transient resource '" + rn + "' is declared but never used");
    }
    for (std::uint32_t p = 0; p < passCount; ++p)
        for (auto a : access[p].after)
            addEdge(a.value, p, "explicit after()");
    for (auto [b, a] : m_constraints) {
        if (!b.isValid() || !a.isValid() || b.value >= passCount || a.value >= passCount)
            return makeError(ErrorCode::InvalidArgument, "invalid order constraint");
        addEdge(b.value, a.value, "order constraint");
    }

    // 3. Kahn, smallest registration index first => deterministic
    std::vector<int> indegree(passCount, 0);
    for (const auto& e : out.m_edges)
        ++indegree[e.to.value];
    std::set<std::uint32_t> ready;
    for (std::uint32_t p = 0; p < passCount; ++p)
        if (indegree[p] == 0)
            ready.insert(p);
    while (!ready.empty()) {
        const std::uint32_t p = *ready.begin();
        ready.erase(ready.begin());
        out.m_order.push_back(PassId{p});
        for (const auto& e : out.m_edges)
            if (e.from.value == p && --indegree[e.to.value] == 0)
                ready.insert(e.to.value);
    }
    if (out.m_order.size() != passCount) {
        std::string names;
        for (std::uint32_t p = 0; p < passCount; ++p)
            if (indegree[p] > 0)
                names += (names.empty() ? "" : ", ") + std::string(m_passes[p]->name());
        return makeError(ErrorCode::GraphCycle, "render graph has a dependency cycle involving: " + names);
    }

    // 4. lifetimes
    out.m_lifetimes.resize(resCount);
    for (std::uint32_t r = 0; r < resCount; ++r)
        out.m_lifetimes[r].resource = ResourceId{r};
    for (std::size_t pos = 0; pos < out.m_order.size(); ++pos) {
        const auto& a = access[out.m_order[pos].value];
        auto touch = [&](const std::vector<ResourceId>& v) {
            for (auto id : v) {
                auto& lt = out.m_lifetimes[id.value];
                if (lt.firstUse < 0)
                    lt.firstUse = static_cast<int>(pos);
                lt.lastUse = static_cast<int>(pos);
            }
        };
        touch(a.reads);
        touch(a.readsPrevious);
        touch(a.writes);
    }
    return out;
}

std::string CompiledRenderGraph::toMermaid() const
{
    std::string s = "flowchart LR\n";
    for (std::size_t i = 0; i < m_order.size(); ++i)
        s += "    p" + std::to_string(m_order[i].value) + "[\"" + std::to_string(i + 1) + ". " +
             std::string(m_passes[m_order[i].value]->name()) + "\"]\n";
    for (const auto& e : m_edges)
        s += "    p" + std::to_string(e.from.value) + " -->|\"" + e.reason + "\"| p" + std::to_string(e.to.value) + "\n";
    return s;
}

} // namespace mvx
