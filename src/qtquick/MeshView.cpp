// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/qtquick/MeshView.hpp>

#include <algorithm>
#include <utility>

#include <QUrl>

namespace mvx::qtquick {

namespace {
TriangleMesh makeShapeMesh(MeshView::Shape shape, const QVector3D& size)
{
    const double x = std::max(double(size.x()), 1e-3), y = std::max(double(size.y()), 1e-3),
                 z = std::max(double(size.z()), 1e-3);
    switch (shape) {
    case MeshView::Shape::Sphere:
        return primitives::makeSphere(x * 0.5);
    case MeshView::Shape::Cylinder:
        return primitives::makeCylinder(x * 0.5, z);
    case MeshView::Shape::Box:
        break;
    }
    return primitives::makeBox({x, y, z});
}
} // namespace

MeshView::MeshView(QObject* parent) : QObject(parent) {}

MeshView::~MeshView()
{
    detach();
}

void MeshView::setSession(Session* session)
{
    if (session == m_session.data())
        return;
    detach();
    m_session = session;
    attach();
    emit sessionChanged();
}

void MeshView::attach()
{
    if (!m_session)
        return;
    Scene& scene = m_session->scene();
    m_entity = scene.createEntity("MeshView");
    rebuildMesh();
    writeMaterial();
    writeTransform();
    writeCsg();
    m_session->notifyChanged();
}

void MeshView::detach()
{
    if (!m_session || m_entity.isNull())
        return;
    (void)m_session->scene().destroyEntity(m_entity);
    (void)m_session->meshLibrary()->remove(m_mesh);
    m_entity = {};
    m_mesh = {};
    m_session->notifyChanged();
}

void MeshView::rebuildMesh()
{
    if (!m_session || m_entity.isNull())
        return;
    auto& library = *m_session->meshLibrary();
    TriangleMesh mesh;
    if (m_loaded) {
        mesh = withNormals(*m_loaded, static_cast<mvx::NormalMode>(m_normalMode), m_creaseAngle);
    } else {
        mesh = makeShapeMesh(m_shape, m_size);
    }
    const BoundingSphere bounds = mesh.boundingSphere();
    m_boundsCenter = QVector3D(float(bounds.center.x), float(bounds.center.y), float(bounds.center.z));
    m_boundsRadius = bounds.radius;
    auto added = library.add(std::move(mesh));
    if (!added)
        return;
    const MeshHandle old = std::exchange(m_mesh, added.value());
    m_session->scene().addComponent<MeshComponent>(m_entity, MeshComponent{m_mesh});
    if (library.contains(old))
        (void)library.remove(old);
}

void MeshView::loadSource()
{
    m_loaded.reset();
    m_error.clear();
    if (m_source.isEmpty())
        return;
    // Accept file: URLs and bare paths.
    const QString path = m_source.isLocalFile() ? m_source.toLocalFile() : m_source.toString();
    auto loaded = loadStl(path.toUtf8().toStdString());
    if (!loaded) {
        m_error = QString::fromStdString(loaded.error().message);
        return;
    }
    m_loaded = std::make_shared<const TriangleMesh>(std::move(loaded).value());
}

void MeshView::writeMaterial()
{
    Scene& scene = m_session->scene();
    MaterialComponent material;
    material.baseColor = {float(m_color.redF()), float(m_color.greenF()), float(m_color.blueF()),
                          float(m_color.alphaF())};
    scene.addComponent<MaterialComponent>(m_entity, material);
    RenderPropertiesComponent props;
    props.opacity = float(std::clamp(m_opacity, 0.0, 1.0));
    props.wireframe = m_wireframe;
    scene.addComponent<RenderPropertiesComponent>(m_entity, props);
    scene.setVisible(m_entity, m_visible);
}

void MeshView::writeTransform()
{
    m_session->scene().setLocalTransform(
        m_entity, Transform::fromTranslation({m_position.x(), m_position.y(), m_position.z()}));
}

void MeshView::writeCsg()
{
    Scene& scene = m_session->scene();
    if (m_csgRole == CsgRole::None) {
        scene.removeComponent<mvx::CsgComponent>(m_entity);
        return;
    }
    mvx::CsgComponent c;
    c.role = m_csgRole == CsgRole::Base ? mvx::CsgRole::Base
             : m_csgRole == CsgRole::Subtract ? mvx::CsgRole::Subtract : mvx::CsgRole::Paint;
    c.instanceId = static_cast<std::uint32_t>(std::max(m_instanceId, 0));
    c.targetId = static_cast<std::uint32_t>(std::max(m_targetId, 0));
    c.parentId = static_cast<std::uint32_t>(std::max(m_parentId, 0));
    c.surfaceMode = static_cast<mvx::CsgSurfaceMode>(m_surfaceMode);
    c.colorCutFaces = m_colorCutFaces;
    c.paintInside = m_paintInside;
    scene.addComponent<mvx::CsgComponent>(m_entity, c);
}

void MeshView::csgChanged()
{
    if (m_session && !m_entity.isNull()) {
        writeCsg();
        m_session->notifyChanged();
    }
    emit changed();
}

void MeshView::setCsgRole(CsgRole role)
{
    if (role == m_csgRole)
        return;
    m_csgRole = role;
    csgChanged();
}
void MeshView::setInstanceId(int id)
{
    if (id == m_instanceId)
        return;
    m_instanceId = id;
    csgChanged();
}
void MeshView::setTargetId(int id)
{
    if (id == m_targetId)
        return;
    m_targetId = id;
    csgChanged();
}
void MeshView::setParentId(int id)
{
    if (id == m_parentId)
        return;
    m_parentId = id;
    csgChanged();
}
void MeshView::setSurfaceMode(SurfaceMode mode)
{
    if (mode == m_surfaceMode)
        return;
    m_surfaceMode = mode;
    csgChanged();
}
void MeshView::setColorCutFaces(bool on)
{
    if (on == m_colorCutFaces)
        return;
    m_colorCutFaces = on;
    csgChanged();
}
void MeshView::setPaintInside(bool on)
{
    if (on == m_paintInside)
        return;
    m_paintInside = on;
    csgChanged();
}

void MeshView::setShape(Shape shape)
{
    if (shape == m_shape)
        return;
    m_shape = shape;
    if (m_session && !m_entity.isNull()) {
        rebuildMesh();
        m_session->notifyChanged();
    }
    emit changed();
}

void MeshView::setSource(const QUrl& source)
{
    if (source == m_source)
        return;
    m_source = source;
    loadSource();
    if (m_session && !m_entity.isNull()) {
        rebuildMesh();
        m_session->notifyChanged();
    }
    emit changed();
}

void MeshView::setNormalMode(NormalMode mode)
{
    if (mode == m_normalMode)
        return;
    m_normalMode = mode;
    if (m_loaded && m_session && !m_entity.isNull()) {
        rebuildMesh();
        m_session->notifyChanged();
    }
    emit changed();
}

void MeshView::setCreaseAngle(double degrees)
{
    if (degrees == m_creaseAngle)
        return;
    m_creaseAngle = degrees;
    if (m_loaded && m_normalMode == NormalMode::FaceVertex && m_session && !m_entity.isNull()) {
        rebuildMesh();
        m_session->notifyChanged();
    }
    emit changed();
}

void MeshView::setSize(const QVector3D& size)
{
    if (size == m_size)
        return;
    m_size = size;
    if (m_session && !m_entity.isNull()) {
        rebuildMesh();
        m_session->notifyChanged();
    }
    emit changed();
}

void MeshView::setPosition(const QVector3D& mm)
{
    if (mm == m_position)
        return;
    m_position = mm;
    if (m_session && !m_entity.isNull()) {
        writeTransform();
        m_session->notifyChanged();
    }
    emit changed();
}

void MeshView::setColor(const QColor& color)
{
    if (color == m_color)
        return;
    m_color = color;
    if (m_session && !m_entity.isNull()) {
        writeMaterial();
        m_session->notifyChanged();
    }
    emit changed();
}

void MeshView::setOpacity(double opacity)
{
    if (opacity == m_opacity)
        return;
    m_opacity = opacity;
    if (m_session && !m_entity.isNull()) {
        writeMaterial();
        m_session->notifyChanged();
    }
    emit changed();
}

void MeshView::setVisible(bool visible)
{
    if (visible == m_visible)
        return;
    m_visible = visible;
    if (m_session && !m_entity.isNull()) {
        writeMaterial();
        m_session->notifyChanged();
    }
    emit changed();
}

void MeshView::setWireframe(bool wireframe)
{
    if (wireframe == m_wireframe)
        return;
    m_wireframe = wireframe;
    if (m_session && !m_entity.isNull()) {
        writeMaterial();
        m_session->notifyChanged();
    }
    emit changed();
}

} // namespace mvx::qtquick
