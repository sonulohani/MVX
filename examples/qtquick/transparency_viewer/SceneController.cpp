// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include "SceneController.hpp"

#include <algorithm>

#include <mvx/imaging/Phantom.hpp>
#include <mvx/scene/Components.hpp>
#include <mvx/volume/LineOverlay.hpp>
#include <mvx/volume/VolumeComponent.hpp>
#include <mvx/volume/VolumeItem.hpp>
#include <mvx/volume/VolumeRenderer.hpp>

using namespace mvx;

SceneController::SceneController(QObject* parent) : QObject(parent), m_library(std::make_shared<VolumeLibrary>()) {}

QStringList SceneController::modeNames() const
{
    return {QStringLiteral("Sorted"), QStringLiteral("Weighted blended (approximate)"),
            QStringLiteral("Depth peeling (exact)"), QStringLiteral("A-buffer (exact, per-pixel lists)")};
}

void SceneController::setSession(qtquick::Session* session)
{
    if (m_session == session)
        return;
    m_session = session;
    if (session) {
        // Every SceneWindow builds its engine from this recipe on its render thread. The session's engine
        // already contains the translucent passes of every mode, so the mode can change at runtime.
        auto library = m_library;
        session->setEngineSetup([library](EngineBuilder& builder) {
            builder.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor())
                .addExtractor<LineOverlayComponent, LineOverlayItem>(lineOverlayExtractor())
                .addRenderer(std::make_unique<VolumeRenderer>(library))
                .addRenderer(std::make_unique<LineOverlayRenderer>());
        });
        applyConfig();
        populate();
    }
    emit sessionChanged();
}

void SceneController::populate()
{
    auto phantom = makeCtPhantom(64, 2.0);   // 128 mm cube: soft-tissue body, bone sphere at +x, lung cavity at -x
    if (!phantom)
        return;
    auto handle = m_library->add(phantom.value());
    if (!handle)
        return;
    m_handle = handle.value();
    Scene& scene = m_session->scene();

    m_volume = scene.createEntity("Volume");
    VolumeComponent vc;
    vc.volume = m_handle;
    vc.window = {2000, 0};   // -1000 .. 1000 HU maps to 0..1
    vc.transferFunction = TransferFunction({{0.00, {0, 0, 0, 0.0f}},
                                            {0.10, {0, 0, 0, 0.0f}},
                                            {0.15, {0.45f, 0.65f, 1.0f, 0.02f}},   // lung
                                            {0.30, {0, 0, 0, 0.0f}},
                                            {0.50, {0.95f, 0.55f, 0.45f, 0.03f}},  // soft tissue
                                            {0.56, {0.95f, 0.55f, 0.45f, 0.03f}},
                                            {0.70, {1.0f, 0.92f, 0.8f, 0.12f}},
                                            {1.00, {1, 1, 1, 0.7f}}});               // bone
    vc.shaded = true;
    scene.addComponent<VolumeComponent>(m_volume, vc);

    m_outline = scene.createEntity("Outline");
    LineOverlayComponent lines;
    const double h = 64.0;
    const Vec4f yellow{1.0f, 0.85f, 0.2f, 1.0f};
    const Vec3 c[8] = {{-h, -h, -h}, {h, -h, -h}, {h, h, -h}, {-h, h, -h}, {-h, -h, h}, {h, -h, h}, {h, h, h}, {-h, h, h}};
    lines.addPolyline({c[0], c[1], c[2], c[3]}, yellow, true);
    lines.addPolyline({c[4], c[5], c[6], c[7]}, yellow, true);
    for (int i = 0; i < 4; ++i)
        lines.addPolyline({c[i], c[i + 4]}, yellow);
    scene.addComponent<LineOverlayComponent>(m_outline, lines);
    applyVolume();
}

void SceneController::applyConfig()
{
    if (!m_session)
        return;
    EngineConfig config = m_session->engineConfig();
    config.rendering.sampleCount = 1;   // weighted blended and depth peeling need a single-sampled target
    config.rendering.transparency = static_cast<TransparencyMode>(m_mode);   // the combo box follows the enum
    config.rendering.depthPeelLayers = m_layers;
    config.rendering.aBufferNodesPerPixel = m_nodes;
    m_session->setEngineConfig(config);   // running views switch with their next frame
    m_session->notifyChanged();
}

void SceneController::applyVolume()
{
    if (!m_session || m_volume.isNull())
        return;
    Scene& scene = m_session->scene();
    scene.patchComponent<VolumeComponent>(m_volume, [&](VolumeComponent& vc) { vc.opacityScale = float(m_opacity); });
    scene.setVisible(m_volume, m_visible);
    m_session->notifyChanged();
}

void SceneController::setMode(int mode)
{
    mode = std::clamp(mode, 0, 3);
    if (mode == m_mode)
        return;
    m_mode = mode;
    applyConfig();
    emit settingsChanged();
}

void SceneController::setPeelLayers(int layers)
{
    layers = std::clamp(layers, 1, 8);
    if (layers == m_layers)
        return;
    m_layers = layers;
    applyConfig();
    emit settingsChanged();
}

void SceneController::setABufferNodes(int nodes)
{
    nodes = std::clamp(nodes, 1, 64);
    if (nodes == m_nodes)
        return;
    m_nodes = nodes;
    applyConfig();
    emit settingsChanged();
}

void SceneController::setVolumeVisible(bool visible)
{
    if (visible == m_visible)
        return;
    m_visible = visible;
    applyVolume();
    emit settingsChanged();
}

void SceneController::setVolumeOpacity(double opacity)
{
    if (opacity == m_opacity)
        return;
    m_opacity = opacity;
    applyVolume();
    emit settingsChanged();
}
