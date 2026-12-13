// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>

#include <mvx/annotation/Export.hpp>
#include <mvx/annotation/ViewProjector.hpp>
#include <mvx/annotation/Views.hpp>
#include <mvx/scene/Scene.hpp>

namespace mvx {

enum class GizmoSpace : std::uint8_t {
    World,   ///< handles follow the world axes (translate, rotate)
    Local,   ///< handles follow the target's own axes
};

/// Interactive translate / rotate / scale handles for one entity: the implant positioning tool.
///
/// The controller owns a visual entity carrying a TransformGizmoComponent (drawn by the AnnotationRenderer at a
/// constant pixel size) and turns mouse input into changes of the target's local transform:
///
///   TransformGizmo gizmo(scene, implantEntity);
///   // mouse move:   gizmo.hover(proj, x, y);
///   // mouse press:  if (gizmo.beginDrag(proj, x, y)) { /* the gizmo took the click: do not orbit */ }
///   // mouse drag:   gizmo.drag(proj, x, y);
///   // release:      gizmo.endDrag();
///
/// `proj` is a ViewProjector of the view the mouse is in. All calls happen on the thread that owns the scene.
/// The target's transform is written with Scene::setLocalTransform, translation in the parent's frame.
class MVX_ANNOTATION_EXPORT TransformGizmo {
public:
    TransformGizmo(Scene& scene, Entity target);
    ~TransformGizmo();
    TransformGizmo(const TransformGizmo&) = delete;
    TransformGizmo& operator=(const TransformGizmo&) = delete;

    [[nodiscard]] Entity visual() const noexcept { return m_visual; }
    [[nodiscard]] Entity target() const noexcept { return m_target; }
    void setTarget(Entity target);

    void setMode(GizmoMode mode);
    [[nodiscard]] GizmoMode mode() const noexcept { return m_mode; }
    /// Rotate and translate handles in world or local orientation; scale always uses the local axes.
    void setSpace(GizmoSpace space);
    [[nodiscard]] GizmoSpace space() const noexcept { return m_space; }
    void setSizePixels(float pixels);
    void setVisible(bool visible);
    /// Layers the handles are drawn on (see RenderLayerComponent).
    void setLayerMask(std::uint32_t mask);
    /// Snapping while dragging; 0 disables a kind. Rotation in degrees, scale as a step of the factor.
    void setSnap(double translateMm, double rotateDegrees, double scaleStep);

    /// Called after every change the gizmo made to the target (the new local transform).
    void setChangedCallback(std::function<void(const Transform&)> callback) { m_changed = std::move(callback); }

    /// The handle under the pixel without changing any state.
    [[nodiscard]] GizmoHandle pick(const ViewProjector& view, double px, double py) const;
    /// Highlights the handle under the pixel and returns it (ignored while dragging).
    GizmoHandle hover(const ViewProjector& view, double px, double py);
    /// Starts dragging the handle under the pixel; false when there is none (the click is not the gizmo's).
    bool beginDrag(const ViewProjector& view, double px, double py);
    /// Continues a drag; returns true when the target changed.
    bool drag(const ViewProjector& view, double px, double py);
    void endDrag();
    [[nodiscard]] bool dragging() const noexcept { return m_active != GizmoHandle::None; }
    [[nodiscard]] GizmoHandle activeHandle() const noexcept { return m_active; }
    [[nodiscard]] GizmoHandle hoveredHandle() const noexcept { return m_hovered; }

    /// Re-reads the target's transform into the visual: call after changing the target by other means.
    void refresh();

private:
    struct Frame;
    [[nodiscard]] Frame frame(const ViewProjector& view) const;
    void updateVisual();

    Scene& m_scene;
    Entity m_target, m_visual;
    GizmoMode m_mode = GizmoMode::Translate;
    GizmoSpace m_space = GizmoSpace::World;
    float m_sizePixels = 110.f;
    double m_snapTranslate = 0, m_snapRotate = 0, m_snapScale = 0;
    GizmoHandle m_hovered = GizmoHandle::None, m_active = GizmoHandle::None;
    std::function<void(const Transform&)> m_changed;

    struct DragState;
    std::unique_ptr<DragState> m_drag;
};

} // namespace mvx
