// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/annotation/TransformGizmo.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace mvx {

namespace {
constexpr double kPickPixels = 9.0;
constexpr double kRingRadius = 0.85;   // in units of the gizmo size, as drawn by the extractor
constexpr double kScaleTip = 0.93;

Vec3 axisVector(int i)
{
    return i == 0 ? Vec3{1, 0, 0} : (i == 1 ? Vec3{0, 1, 0} : Vec3{0, 0, 1});
}
GizmoHandle axisHandle(int i) { return i == 0 ? GizmoHandle::X : (i == 1 ? GizmoHandle::Y : GizmoHandle::Z); }
int axisIndex(GizmoHandle h)
{
    return h == GizmoHandle::X ? 0 : (h == GizmoHandle::Y ? 1 : (h == GizmoHandle::Z ? 2 : -1));
}
/// The plane handles are named after the two axes they span; this is the axis normal to them.
int planeNormalAxis(GizmoHandle h)
{
    return h == GizmoHandle::XY ? 2 : (h == GizmoHandle::XZ ? 1 : (h == GizmoHandle::YZ ? 0 : -1));
}
double snapTo(double v, double step) { return step > 0 ? std::round(v / step) * step : v; }
} // namespace

struct TransformGizmo::Frame {
    Vec3 origin;          ///< world position of the target
    Vec3 axes[3];         ///< handle axes (world space, unit)
    double unit = 1;      ///< world length of one gizmo unit (= size in pixels)
    Quat orientation;
};

struct TransformGizmo::DragState {
    GizmoHandle handle = GizmoHandle::None;
    Transform startLocal;
    Vec3 startWorldPos;
    Quat startWorldRot;
    Mat4 parentWorld;
    Quat parentRot;
    Frame frame;
    GizmoMode mode = GizmoMode::Translate;
    double startParam = 0;   // axis parameter / distance from the centre
    Vec3 startHit;           // plane hit
};

TransformGizmo::TransformGizmo(Scene& scene, Entity target) : m_scene(scene), m_target(target)
{
    m_visual = scene.createEntity("TransformGizmo");
    scene.addComponent<TransformGizmoComponent>(m_visual, TransformGizmoComponent{});
    updateVisual();
}

TransformGizmo::~TransformGizmo()
{
    if (m_scene.isValid(m_visual))
        (void)m_scene.destroyEntity(m_visual);
}

void TransformGizmo::setTarget(Entity target)
{
    m_target = target;
    endDrag();
    updateVisual();
}

void TransformGizmo::setMode(GizmoMode mode)
{
    if (mode == m_mode)
        return;
    endDrag();
    m_mode = mode;
    updateVisual();
}

void TransformGizmo::setSpace(GizmoSpace space)
{
    m_space = space;
    updateVisual();
}

void TransformGizmo::setSizePixels(float pixels)
{
    m_sizePixels = std::max(20.f, pixels);
    updateVisual();
}

void TransformGizmo::setVisible(bool visible)
{
    m_scene.setVisible(m_visual, visible);
}

void TransformGizmo::setLayerMask(std::uint32_t mask)
{
    m_scene.addComponent<RenderLayerComponent>(m_visual, RenderLayerComponent{mask});
}

void TransformGizmo::setSnap(double translateMm, double rotateDegrees, double scaleStep)
{
    m_snapTranslate = std::max(0.0, translateMm);
    m_snapRotate = std::max(0.0, rotateDegrees);
    m_snapScale = std::max(0.0, scaleStep);
}

void TransformGizmo::refresh()
{
    updateVisual();
}

void TransformGizmo::updateVisual()
{
    if (!m_scene.isValid(m_visual))
        return;
    TransformGizmoComponent c;
    if (m_scene.isValid(m_target)) {
        const Mat4 world = m_scene.getWorldTransform(m_target);
        c.position = transformPoint(world, {0, 0, 0});
        if (m_space == GizmoSpace::Local || m_mode == GizmoMode::Scale) {
            if (const auto d = decompose(world, 1e-6))
                c.orientation = d->rotation;
            else {
                // sheared/odd parents: take the rotation of the normalised axes
                c.orientation = Quat{};
            }
        }
    }
    c.mode = m_mode;
    c.sizePixels = m_sizePixels;
    c.hovered = m_hovered;
    c.active = m_active;
    const auto* old = m_scene.tryGetComponent<TransformGizmoComponent>(m_visual);
    if (old && old->position == c.position && old->orientation == c.orientation && old->mode == c.mode &&
        old->sizePixels == c.sizePixels && old->hovered == c.hovered && old->active == c.active)
        return;
    m_scene.addComponent<TransformGizmoComponent>(m_visual, c);
}

TransformGizmo::Frame TransformGizmo::frame(const ViewProjector& view) const
{
    Frame f;
    const Mat4 world = m_scene.getWorldTransform(m_target);
    f.origin = transformPoint(world, {0, 0, 0});
    if (m_space == GizmoSpace::Local || m_mode == GizmoMode::Scale) {
        if (const auto d = decompose(world, 1e-6))
            f.orientation = d->rotation;
    }
    for (int i = 0; i < 3; ++i)
        f.axes[i] = normalized(rotate(f.orientation, axisVector(i)));
    f.unit = view.worldUnitsPerPixel(f.origin) * m_sizePixels;
    return f;
}

GizmoHandle TransformGizmo::pick(const ViewProjector& view, double px, double py) const
{
    if (!m_scene.isValid(m_target) || !m_scene.isEffectivelyVisible(m_visual))
        return GizmoHandle::None;
    const Frame f = frame(view);
    const Ray ray = view.ray(px, py);
    GizmoHandle best = GizmoHandle::None;
    double bestScore = kPickPixels;
    auto consider = [&](GizmoHandle h, double score) {
        if (score < bestScore) {
            bestScore = score;
            best = h;
        }
    };
    const auto origin2d = view.project(f.origin);
    if (!origin2d)
        return GizmoHandle::None;

    auto segmentScore = [&](const Vec3& a, const Vec3& b) {
        const auto pa = view.project(a), pb = view.project(b);
        return pa && pb ? distancePointSegment2D(px, py, *pa, *pb) : 1e9;
    };

    switch (m_mode) {
    case GizmoMode::Translate:
        for (int i = 0; i < 3; ++i) {
            consider(axisHandle(i), segmentScore(f.origin, f.origin + f.axes[i] * f.unit));
            // plane handle: the square 0.25..0.55 along the other two axes
            const int j = (i + 1) % 3, k = (i + 2) % 3;
            if (const auto hit = intersectRayPlane(ray, f.origin, f.axes[i])) {
                const double u = dot(*hit - f.origin, f.axes[j]) / f.unit, v = dot(*hit - f.origin, f.axes[k]) / f.unit;
                if (u >= 0.25 && u <= 0.55 && v >= 0.25 && v <= 0.55) {
                    const int lo = std::min(j, k), hi = std::max(j, k);
                    consider(lo == 0 && hi == 1 ? GizmoHandle::XY : (lo == 0 && hi == 2 ? GizmoHandle::XZ : GizmoHandle::YZ),
                             3.0);
                }
            }
        }
        consider(GizmoHandle::Center, std::hypot(px - (*origin2d)[0], py - (*origin2d)[1]) - 4.0);
        break;
    case GizmoMode::Scale:
        for (int i = 0; i < 3; ++i)
            consider(axisHandle(i), segmentScore(f.origin, f.origin + f.axes[i] * (f.unit * kScaleTip)));
        consider(GizmoHandle::Center, std::hypot(px - (*origin2d)[0], py - (*origin2d)[1]) - 5.0);
        break;
    case GizmoMode::Rotate:
        for (int i = 0; i < 3; ++i) {
            const Vec3 u = f.axes[(i + 1) % 3], v = f.axes[(i + 2) % 3];
            constexpr int n = 64;
            std::optional<std::array<double, 2>> prev;
            double d = 1e9;
            for (int s = 0; s <= n; ++s) {
                const double t = 2.0 * kPi * s / n;
                const auto p = view.project(f.origin + (u * std::cos(t) + v * std::sin(t)) * (f.unit * kRingRadius));
                if (p && prev)
                    d = std::min(d, distancePointSegment2D(px, py, *prev, *p));
                prev = p;
            }
            consider(axisHandle(i), d);
        }
        break;
    }
    return best;
}

GizmoHandle TransformGizmo::hover(const ViewProjector& view, double px, double py)
{
    if (dragging())
        return m_hovered;
    const GizmoHandle h = pick(view, px, py);
    if (h != m_hovered) {
        m_hovered = h;
        updateVisual();
    }
    return h;
}

bool TransformGizmo::beginDrag(const ViewProjector& view, double px, double py)
{
    const GizmoHandle h = pick(view, px, py);
    if (h == GizmoHandle::None)
        return false;
    auto st = std::make_unique<DragState>();
    st->handle = h;
    st->mode = m_mode;
    st->frame = frame(view);
    st->startLocal = m_scene.getLocalTransform(m_target);
    const Mat4 world = m_scene.getWorldTransform(m_target);
    st->startWorldPos = transformPoint(world, {0, 0, 0});
    st->startWorldRot = decompose(world, 1e-6).value_or(Transform{}).rotation;
    const Entity parent = m_scene.getParent(m_target);
    st->parentWorld = m_scene.isValid(parent) ? m_scene.getWorldTransform(parent) : Mat4{};
    st->parentRot = decompose(st->parentWorld, 1e-6).value_or(Transform{}).rotation;
    const Frame& f = st->frame;
    const Ray ray = view.ray(px, py);

    const int axis = axisIndex(h);
    const int normalAxis = planeNormalAxis(h);
    if (axis >= 0 && m_mode != GizmoMode::Rotate) {
        const auto s = closestParamOnLine({f.origin, f.axes[axis]}, ray);
        if (!s)
            return false;
        st->startParam = *s;
    } else if (axis >= 0) {   // rotate
        const auto hit = intersectRayPlane(ray, f.origin, f.axes[axis]);
        if (!hit)
            return false;
        st->startHit = *hit;
    } else {
        const Vec3 n = normalAxis >= 0 ? f.axes[normalAxis] : view.forward();
        const auto hit = intersectRayPlane(ray, f.origin, n);
        if (!hit)
            return false;
        st->startHit = *hit;
        st->startParam = length(*hit - f.origin);
    }
    m_drag = std::move(st);
    m_active = h;
    m_hovered = h;
    updateVisual();
    return true;
}

bool TransformGizmo::drag(const ViewProjector& view, double px, double py)
{
    if (!m_drag || !m_scene.isValid(m_target))
        return false;
    const DragState& s = *m_drag;
    const Frame& f = s.frame;
    const Ray ray = view.ray(px, py);
    const int axis = axisIndex(s.handle);
    const int normalAxis = planeNormalAxis(s.handle);
    Transform t = s.startLocal;
    auto setWorldPosition = [&](const Vec3& worldPos) {
        const auto inv = inverse(s.parentWorld);
        t.translation = inv ? transformPoint(*inv, worldPos) : worldPos;
    };

    switch (s.mode) {
    case GizmoMode::Translate: {
        Vec3 delta;
        if (axis >= 0) {
            const auto p = closestParamOnLine({f.origin, f.axes[axis]}, ray);
            if (!p)
                return false;
            delta = f.axes[axis] * snapTo(*p - s.startParam, m_snapTranslate);
        } else {
            const Vec3 n = normalAxis >= 0 ? f.axes[normalAxis] : view.forward();
            const auto hit = intersectRayPlane(ray, f.origin, n);
            if (!hit)
                return false;
            delta = *hit - s.startHit;
            if (normalAxis >= 0 && m_snapTranslate > 0) {
                const int j = (normalAxis + 1) % 3, k = (normalAxis + 2) % 3;
                delta = f.axes[j] * snapTo(dot(delta, f.axes[j]), m_snapTranslate) +
                        f.axes[k] * snapTo(dot(delta, f.axes[k]), m_snapTranslate);
            }
        }
        setWorldPosition(s.startWorldPos + delta);
        break;
    }
    case GizmoMode::Rotate: {
        const auto hit = intersectRayPlane(ray, f.origin, f.axes[axis]);
        if (!hit)
            return false;
        const Vec3 v0 = s.startHit - f.origin, v1 = *hit - f.origin;
        if (length(v0) < 1e-9 || length(v1) < 1e-9)
            return false;
        double angle = std::atan2(dot(cross(v0, v1), f.axes[axis]), dot(v0, v1));
        if (m_snapRotate > 0)
            angle = snapTo(angle, radians(m_snapRotate));
        const Quat q = quatFromAxisAngle(f.axes[axis], angle);
        t.rotation = normalized(conjugate(s.parentRot) * (q * s.startWorldRot));
        break;
    }
    case GizmoMode::Scale: {
        double factor = 1.0;
        if (axis >= 0) {
            const auto p = closestParamOnLine({f.origin, f.axes[axis]}, ray);
            if (!p || std::abs(s.startParam) < 1e-9)
                return false;
            factor = *p / s.startParam;
        } else {
            const auto hit = intersectRayPlane(ray, f.origin, view.forward());
            if (!hit || s.startParam < 1e-9)
                return false;
            factor = length(*hit - f.origin) / s.startParam;
        }
        factor = std::clamp(m_snapScale > 0 ? snapTo(factor, m_snapScale) : factor, 0.01, 100.0);
        if (axis == 0)
            t.scale.x = s.startLocal.scale.x * factor;
        else if (axis == 1)
            t.scale.y = s.startLocal.scale.y * factor;
        else if (axis == 2)
            t.scale.z = s.startLocal.scale.z * factor;
        else
            t.scale = s.startLocal.scale * factor;
        break;
    }
    }
    if (t == m_scene.getLocalTransform(m_target))
        return false;
    m_scene.setLocalTransform(m_target, t);
    updateVisual();
    if (m_changed)
        m_changed(t);
    return true;
}

void TransformGizmo::endDrag()
{
    if (!m_drag && m_active == GizmoHandle::None)
        return;
    m_drag.reset();
    m_active = GizmoHandle::None;
    updateVisual();
}

} // namespace mvx
