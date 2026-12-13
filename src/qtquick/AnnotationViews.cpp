// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/qtquick/AnnotationViews.hpp>

#include <cmath>
#include <limits>

#include <QUrl>

#include <mvx/annotation/SurfaceDistance.hpp>
#include <mvx/annotation/TransformGizmo.hpp>
#include <mvx/annotation/ViewProjector.hpp>
#include <mvx/geometry/MeshIo.hpp>
#include <mvx/qtquick/MeshView.hpp>
#include <mvx/qtquick/SceneWindow.hpp>
#include <mvx/scene/Components.hpp>

namespace mvx::qtquick {

namespace {
std::string utf8(const QString& s) { return s.toStdString(); }
Colormap colormapOf(AnnotationView::Palette p) { return static_cast<Colormap>(p); }
ViewCorner cornerOf(AnnotationView::Corner c) { return static_cast<ViewCorner>(c); }
} // namespace

// ------------------------------------------------------------------------------------------ base ---------

AnnotationView::AnnotationView(QObject* parent) : QObject(parent)
{
    connect(this, &AnnotationView::changed, this, &AnnotationView::refresh);
}

AnnotationView::~AnnotationView()
{
    detach();
}

void AnnotationView::setSession(Session* session)
{
    if (session == m_session.data())
        return;
    detach();
    m_session = session;
    attach();
    emit sessionChanged();
}

void AnnotationView::attach()
{
    if (!m_session)
        return;
    m_entity = m_session->scene().createEntity(metaObject()->className());
    refresh();
}

void AnnotationView::detach()
{
    if (!m_session || m_entity.isNull())
        return;
    (void)m_session->scene().destroyEntity(m_entity);
    m_entity = {};
    m_session->notifyChanged();
}

void AnnotationView::refresh()
{
    if (!m_session || m_entity.isNull())
        return;
    Scene& scene = m_session->scene();
    write(scene, m_entity);
    RenderPropertiesComponent props;
    props.renderPriority = m_priority;
    scene.addComponent<RenderPropertiesComponent>(m_entity, props);
    scene.setVisible(m_entity, m_visible);
    m_session->notifyChanged();
}

std::vector<Vec3> AnnotationView::vecs(const QVariantList& list)
{
    std::vector<Vec3> out;
    out.reserve(std::size_t(list.size()));
    for (const QVariant& v : list)
        if (v.canConvert<QVector3D>())
            out.push_back(vec(v.value<QVector3D>()));
    return out;
}

// ------------------------------------------------------------------------------------------ views --------

void PointView::write(Scene& scene, Entity e)
{
    PointViewComponent c;
    const auto pts = vecs(m_points);
    for (std::size_t i = 0; i < pts.size(); ++i)
        c.add(pts[i], i < std::size_t(m_labels.size()) ? utf8(m_labels[qsizetype(i)]) : std::string{});
    c.color = rgba(m_color);
    c.sizePixels = float(m_size);
    c.style = static_cast<PointStyle>(m_style);
    c.showLabels = m_showLabels;
    c.labelSizePixels = float(m_labelSize);
    c.depth = depthMode(m_depth);
    scene.addComponent<PointViewComponent>(e, std::move(c));
}

void LineView::write(Scene& scene, Entity e)
{
    LineViewComponent c;
    c.start = vec(m_start);
    c.end = vec(m_end);
    c.color = rgba(m_color);
    c.widthPixels = float(m_width);
    c.dashPixels = float(m_dash);
    c.extendStartMm = m_extendStart;
    c.extendEndMm = m_extendEnd;
    c.showEndpoints = m_endpoints;
    c.label = utf8(m_label);
    c.depth = depthMode(m_depth);
    scene.addComponent<LineViewComponent>(e, std::move(c));
}

void PolylineView::write(Scene& scene, Entity e)
{
    PolylineViewComponent c;
    c.points = vecs(m_points);
    c.closed = m_closed;
    c.color = rgba(m_color);
    c.widthPixels = float(m_width);
    c.dashPixels = float(m_dash);
    c.showVertices = m_vertices;
    c.showDirection = m_direction;
    c.depth = depthMode(m_depth);
    scene.addComponent<PolylineViewComponent>(e, std::move(c));
}

void PlaneView::write(Scene& scene, Entity e)
{
    PlaneViewComponent c;
    c.center = vec(m_center);
    c.normal = vec(m_normal);
    c.up = vec(m_up);
    c.width = m_widthMm;
    c.height = m_heightMm;
    c.fillColor = rgba(m_fill);
    c.borderColor = rgba(m_border);
    c.gridLines = m_grid;
    c.showNormal = m_showNormal;
    c.depth = depthMode(m_depth);
    scene.addComponent<PlaneViewComponent>(e, std::move(c));
}

void ArrowView::write(Scene& scene, Entity e)
{
    ArrowViewComponent c;
    c.start = vec(m_start);
    c.end = vec(m_end);
    c.color = rgba(m_color);
    c.shaftWidthPixels = float(m_width);
    c.doubleEnded = m_double;
    c.label = utf8(m_label);
    c.depth = depthMode(m_depth);
    scene.addComponent<ArrowViewComponent>(e, std::move(c));
}

void TextView::write(Scene& scene, Entity e)
{
    TextViewComponent c;
    c.text = utf8(m_text);
    c.position = vec(m_position);
    c.color = rgba(m_color);
    c.sizePixels = float(m_size);
    c.hAlign = static_cast<mvx::HAlign>(m_h);
    c.vAlign = static_cast<mvx::VAlign>(m_v);
    c.offsetX = float(m_offsetX);
    c.offsetY = float(m_offsetY);
    c.background = rgba(m_background);
    c.screenSpace = m_screen;
    c.corner = cornerOf(m_corner);
    c.depth = depthMode(m_depth);
    scene.addComponent<TextViewComponent>(e, std::move(c));
}

void PointCloudView::addPoint(const QVector3D& position, double scalar)
{
    m_positions.push_back({position.x(), position.y(), position.z()});
    m_scalars.push_back(std::isfinite(scalar) ? float(scalar) : 0.f);
    if (scalar != 0.0)
        m_scalarsUsed = true;
    emit changed();
}

void PointCloudView::addPoints(const QVariantList& positions)
{
    for (const QVariant& v : positions)
        if (v.canConvert<QVector3D>()) {
            const QVector3D p = v.value<QVector3D>();
            m_positions.push_back({p.x(), p.y(), p.z()});
            m_scalars.push_back(0.f);
        }
    emit changed();
}

void PointCloudView::clear()
{
    m_positions.clear();
    m_scalars.clear();
    m_scalarsUsed = false;
    emit changed();
}

void PointCloudView::write(Scene& scene, Entity e)
{
    PointCloudViewComponent c;
    c.positions = m_positions;
    if (m_scalarsUsed)
        c.scalars = m_scalars;
    c.colormap = colormapOf(m_palette);
    c.color = rgba(m_color);
    c.sizePixels = float(m_size);
    c.depth = depthMode(m_depth);
    scene.addComponent<PointCloudViewComponent>(e, std::move(c));
}

void ScalarFieldView::setSource(const QUrl& url)
{
    m_source = url;
    recompute();
    emit changed();
}

void ScalarFieldView::setReference(const QUrl& url)
{
    m_reference = url;
    recompute();
    emit changed();
}

void ScalarFieldView::setSigned(bool on)
{
    m_signed = on;
    recompute();
    emit changed();
}

void ScalarFieldView::setField(std::shared_ptr<const TriangleMesh> mesh, std::vector<float> scalars)
{
    m_mesh = std::move(mesh);
    m_scalars = std::move(scalars);
    m_error.clear();
    emit changed();
}

void ScalarFieldView::recompute()
{
    if (m_source.isEmpty() || m_reference.isEmpty())
        return;
    auto load = [](const QUrl& url) {
        const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
        return loadStl(path.toUtf8().toStdString());
    };
    auto source = load(m_source);
    auto reference = load(m_reference);
    if (!source || !reference) {
        m_error = QString::fromStdString(!source ? source.error().message : reference.error().message);
        m_mesh.reset();
        return;
    }
    m_error.clear();
    auto mesh = std::make_shared<TriangleMesh>(withNormals(source.value(), NormalMode::Vertex, 40.0));
    SurfaceDistanceOptions options;
    options.signedDistance = m_signed;
    m_scalars = surfaceDistances(*mesh, reference.value(), options);
    m_mesh = std::move(mesh);
}

void ScalarFieldView::write(Scene& scene, Entity e)
{
    if (!m_mesh) {
        scene.removeComponent<ScalarFieldViewComponent>(e);
        return;
    }
    ScalarFieldViewComponent c;
    c.mesh = m_mesh;
    c.scalars = m_scalars;
    c.colormap = colormapOf(m_palette);
    c.rangeMin = float(m_min);
    c.rangeMax = float(m_max);
    c.bands = m_bands;
    c.opacity = float(m_opacity);
    c.showLegend = m_legend;
    c.legendTitle = utf8(m_title);
    c.legendCorner = cornerOf(m_corner);
    scene.addComponent<ScalarFieldViewComponent>(e, std::move(c));
}

void OrientationMarker::write(Scene& scene, Entity e)
{
    OrientationMarkerComponent c;
    c.corner = cornerOf(m_corner);
    c.sizePixels = float(m_size);
    c.frame = static_cast<AnatomicalFrame>(m_frame);
    c.showLetters = m_letters;
    scene.addComponent<OrientationMarkerComponent>(e, std::move(c));
}

MeasurementViewComponent MeasurementView::component() const
{
    MeasurementViewComponent c;
    c.type = static_cast<MeasurementType>(m_type);
    c.points = vecs(m_points);
    c.color = rgba(m_color);
    c.prefix = utf8(m_prefix);
    c.decimals = m_decimals;
    c.showLabel = m_showLabel;
    c.depth = depthMode(m_depth);
    return c;
}

double MeasurementView::value() const
{
    return measurementValue(component()).value_or(std::numeric_limits<double>::quiet_NaN());
}

QString MeasurementView::text() const
{
    return QString::fromStdString(measurementText(component()));
}

void MeasurementView::write(Scene& scene, Entity e)
{
    scene.addComponent<MeasurementViewComponent>(e, component());
}

void CrosshairView::write(Scene& scene, Entity e)
{
    CrosshairViewComponent c;
    c.position = vec(m_position);
    c.useBounds = m_useBounds;
    c.boundsMin = vec(m_min);
    c.boundsMax = vec(m_max);
    c.halfLengthMm = m_half;
    c.showPlanes = m_planes;
    c.widthPixels = float(m_width);
    c.depth = depthMode(m_depth);
    scene.addComponent<CrosshairViewComponent>(e, std::move(c));
}

// ------------------------------------------------------------------------------------------ gizmo --------

TransformGizmo::TransformGizmo(QObject* parent) : QObject(parent) {}

TransformGizmo::~TransformGizmo()
{
    m_gizmo.reset();
}

void TransformGizmo::setSession(Session* session)
{
    if (session == m_session.data())
        return;
    m_session = session;
    rebuild();
    emit sessionChanged();
}

void TransformGizmo::setTarget(MeshView* target)
{
    if (target == m_target.data())
        return;
    m_target = target;
    rebuild();
    emit targetChanged();
}

void TransformGizmo::rebuild()
{
    m_gizmo.reset();
    if (!m_session || !m_target || m_target->entity().isNull())
        return;
    m_gizmo = std::make_unique<mvx::TransformGizmo>(m_session->scene(), m_target->entity());
    m_gizmo->setChangedCallback([this](const Transform& t) {
        emit targetMoved(QVector3D(float(t.translation.x), float(t.translation.y), float(t.translation.z)));
    });
    applyOptions();
}

void TransformGizmo::applyOptions()
{
    if (!m_gizmo)
        return;
    m_gizmo->setMode(static_cast<GizmoMode>(m_mode));
    m_gizmo->setSpace(m_local ? GizmoSpace::Local : GizmoSpace::World);
    m_gizmo->setSizePixels(float(m_sizePixels));
    m_gizmo->setVisible(m_visible);
    m_gizmo->setSnap(m_snap ? m_snapMm : 0.0, m_snap ? m_snapDegrees : 0.0, m_snap ? 0.1 : 0.0);
    if (m_session)
        m_session->notifyChanged();
}

void TransformGizmo::setMode(Mode mode)
{
    m_mode = mode;
    applyOptions();
    emit optionsChanged();
}

void TransformGizmo::setLocalSpace(bool local)
{
    m_local = local;
    applyOptions();
    emit optionsChanged();
}

void TransformGizmo::setSnap(bool on)
{
    m_snap = on;
    applyOptions();
    emit optionsChanged();
}

void TransformGizmo::setSizePixels(double px)
{
    m_sizePixels = px;
    applyOptions();
    emit optionsChanged();
}

void TransformGizmo::setVisible(bool visible)
{
    m_visible = visible;
    applyOptions();
    emit optionsChanged();
}

bool TransformGizmo::dragging() const noexcept
{
    return m_gizmo && m_gizmo->dragging();
}

namespace {
std::optional<ViewProjector> projectorOf(Session* session, SceneWindow* view)
{
    if (!session || !view)
        return std::nullopt;
    return ViewProjector::fromCamera(session->scene(), session->camera(),
                                     Size(std::max(int(std::lround(view->width())), 1), std::max(int(std::lround(view->height())), 1)));
}
} // namespace

void TransformGizmo::hover(SceneWindow* view, qreal x, qreal y)
{
    if (!m_gizmo || !m_visible)
        return;
    if (const auto proj = projectorOf(m_session, view)) {
        const GizmoHandle before = m_gizmo->hoveredHandle();
        m_gizmo->hover(*proj, x, y);
        if (before != m_gizmo->hoveredHandle() && m_session)
            m_session->notifyChanged();
    }
}

bool TransformGizmo::press(SceneWindow* view, qreal x, qreal y)
{
    if (!m_gizmo || !m_visible)
        return false;
    const auto proj = projectorOf(m_session, view);
    if (!proj || !m_gizmo->beginDrag(*proj, x, y))
        return false;
    m_session->notifyChanged();
    m_wasDragging = true;
    emit draggingChanged();
    return true;
}

void TransformGizmo::move(SceneWindow* view, qreal x, qreal y)
{
    if (!m_gizmo || !m_gizmo->dragging())
        return;
    if (const auto proj = projectorOf(m_session, view)) {
        if (m_gizmo->drag(*proj, x, y))
            m_session->notifyChanged();
    }
}

void TransformGizmo::release()
{
    if (!m_gizmo)
        return;
    m_gizmo->endDrag();
    if (m_wasDragging) {
        m_wasDragging = false;
        emit draggingChanged();
    }
    if (m_session)
        m_session->notifyChanged();
}

void TransformGizmo::refresh()
{
    if (m_gizmo)
        m_gizmo->refresh();
    if (m_session)
        m_session->notifyChanged();
}

} // namespace mvx::qtquick
