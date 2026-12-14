// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include "ABufferController.hpp"

#include <algorithm>

using namespace mvx;

namespace {
int g_startupSamples = 1;
int g_startupMode = 3;
} // namespace

ABufferController::ABufferController(QObject* parent)
    : QObject(parent), m_mode(g_startupMode), m_samples(g_startupSamples)
{
}

void ABufferController::setStartupSampleCount(int samples) { g_startupSamples = std::clamp(samples, 1, 8); }
void ABufferController::setStartupMode(int mode) { g_startupMode = std::clamp(mode, 0, 3); }

QStringList ABufferController::modeNames() const
{
    return {QStringLiteral("Sorted (per object)"), QStringLiteral("Weighted blended (approximate)"),
            QStringLiteral("Depth peeling (4 layers)"), QStringLiteral("A-buffer (per-pixel lists)")};
}

void ABufferController::setSession(qtquick::Session* session)
{
    if (m_session == session)
        return;
    m_session = session;
    applyConfig();
    emit sessionChanged();
}

void ABufferController::applyConfig()
{
    if (!m_session)
        return;
    EngineConfig config = m_session->engineConfig();
    // The A-buffer works with MSAA; weighted blended and depth peeling fall back to sorted on multisampled views.
    config.rendering.sampleCount = m_samples;
    config.rendering.transparency = static_cast<TransparencyMode>(m_mode);   // the combo box follows the enum
    config.rendering.depthPeelLayers = 4;
    config.rendering.aBufferNodesPerPixel = m_nodes;
    config.rendering.clearColor = {0.06f, 0.07f, 0.09f, 1.0f};
    m_session->setEngineConfig(config);   // running views switch mode and pool size with their next frame
    m_session->notifyChanged();
}

void ABufferController::setMode(int mode)
{
    mode = std::clamp(mode, 0, 3);
    if (mode == m_mode)
        return;
    m_mode = mode;
    applyConfig();
    emit settingsChanged();
}

void ABufferController::setNodesPerPixel(int nodes)
{
    nodes = std::clamp(nodes, 1, 64);
    if (nodes == m_nodes)
        return;
    m_nodes = nodes;
    applyConfig();
    emit settingsChanged();
}
