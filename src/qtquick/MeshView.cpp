// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/qtquick/MeshView.hpp>

#include <algorithm>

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
    auto added = library.add(makeShapeMesh(m_shape, m_size));
    if (!added)
        return;
    const MeshHandle old = std::exchange(m_mesh, added.value());
    m_session->scene().addComponent<MeshComponent>(m_entity, MeshComponent{m_mesh});
    if (library.contains(old))
        (void)library.remove(old);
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
