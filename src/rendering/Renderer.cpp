// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/rendering/Renderer.hpp>

#include <algorithm>
#include <string>

namespace mvx {

Result<IRenderer*> RendererRegistry::add(std::unique_ptr<IRenderer> renderer)
{
    if (!renderer)
        return makeError(ErrorCode::InvalidArgument, "null renderer");
    const RendererTraits t = renderer->traits();
    if (!t.id.isValid())
        return makeError(ErrorCode::InvalidArgument,
                         "renderer '" + std::string(t.name) + "' has an invalid RendererId");
    if (find(t.id))
        return makeError(ErrorCode::Duplicate,
                         "a renderer with the id of '" + std::string(t.name) + "' is already registered");
    m_renderers.push_back(std::move(renderer));
    m_order.resize(m_renderers.size());
    for (std::uint32_t i = 0; i < m_order.size(); ++i)
        m_order[i] = i;
    std::stable_sort(m_order.begin(), m_order.end(), [&](std::uint32_t a, std::uint32_t b) {
        return m_renderers[a]->traits().drawOrder < m_renderers[b]->traits().drawOrder;
    });
    return m_renderers.back().get();
}

IRenderer* RendererRegistry::find(RendererId id) const
{
    for (const auto& r : m_renderers)
        if (r->traits().id == id)
            return r.get();
    return nullptr;
}

void RendererRegistry::initializeAll(GraphicsContext& graphics)
{
    for (auto& r : m_renderers)
        r->initialize(graphics);
    m_initialized = true;
}

void RendererRegistry::releaseAll(GraphicsContext& graphics)
{
    if (!m_initialized)
        return;
    for (auto& r : m_renderers)
        r->releaseResources(graphics);
    m_initialized = false;
}

} // namespace mvx
