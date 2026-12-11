// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/qtquick/CsgVisualizer.hpp>

#include <algorithm>

#include <mvx/csg/CsgComponent.hpp>
#include <mvx/qtquick/SceneWindow.hpp>

namespace mvx::qtquick {

CsgVisualizer::CsgVisualizer(QObject* parent) : QObject(parent) {}

CsgVisualizer::~CsgVisualizer()
{
    detach();
}

void CsgVisualizer::setMaxLayers(int layers)
{
    layers = std::clamp(layers, csg::kMinLayers, csg::kMaxLayers);
    if (layers == m_maxLayers)
        return;
    m_maxLayers = layers;
    write();
    emit maxLayersChanged();
}

void CsgVisualizer::setFragmentsPerPixel(int fragments)
{
    fragments = std::clamp(fragments, csg::kMinFragmentsPerPixel, csg::kMaxFragmentsPerPixel);
    if (fragments == m_fragments)
        return;
    m_fragments = fragments;
    write();
    emit fragmentsPerPixelChanged();
}

void CsgVisualizer::componentComplete()
{
    bind(qobject_cast<SceneWindow*>(parent()));
}

void CsgVisualizer::bind(SceneWindow* window)
{
    m_window = window;
    if (!window)
        return;
    connect(window, &SceneWindow::sessionChanged, this, [this] {
        detach();
        attach();
    });
    attach();
}

void CsgVisualizer::attach()
{
    m_session = m_window ? m_window->session() : nullptr;
    if (!m_session)
        return;
    m_entity = m_session->scene().createEntity("CSGVisualizer");
    write();
}

void CsgVisualizer::detach()
{
    if (m_session && !m_entity.isNull()) {
        (void)m_session->scene().destroyEntity(m_entity);
        m_session->notifyChanged();
    }
    m_entity = {};
    m_session = nullptr;
}

void CsgVisualizer::write()
{
    if (!m_session || m_entity.isNull())
        return;
    m_session->scene().addComponent<CsgSettingsComponent>(m_entity, CsgSettingsComponent{m_maxLayers, m_fragments});
    m_session->notifyChanged();
}

} // namespace mvx::qtquick
