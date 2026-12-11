// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <QColor>
#include <QObject>
#include <QPointer>
#include <QVector3D>

#include <mvx/qtquick/Export.hpp>
#include <mvx/qtquick/Session.hpp>

namespace mvx::qtquick {

/// A QML-declarable primitive mesh. It is a thin front end: it owns one scene
/// entity (and its mesh in the session's library) and writes components when
/// its properties change. It never touches GPU objects.
class MVX_QTQUICK_EXPORT MeshView : public QObject {
    Q_OBJECT
    Q_PROPERTY(mvx::qtquick::Session* session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(Shape shape READ shape WRITE setShape NOTIFY changed)
    Q_PROPERTY(QVector3D size READ size WRITE setSize NOTIFY changed)
    Q_PROPERTY(QVector3D position READ position WRITE setPosition NOTIFY changed)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY changed)
    Q_PROPERTY(double opacity READ opacity WRITE setOpacity NOTIFY changed)
    Q_PROPERTY(bool visible READ isVisible WRITE setVisible NOTIFY changed)
    Q_PROPERTY(bool wireframe READ wireframe WRITE setWireframe NOTIFY changed)
public:
    /// `size`: Box = edge lengths; Sphere = (diameter, -, -); Cylinder = (diameter, -, height).
    enum class Shape { Box, Sphere, Cylinder };
    Q_ENUM(Shape)

    explicit MeshView(QObject* parent = nullptr);
    ~MeshView() override;

    [[nodiscard]] Session* session() const noexcept { return m_session; }
    void setSession(Session* session);
    [[nodiscard]] Shape shape() const noexcept { return m_shape; }
    void setShape(Shape shape);
    [[nodiscard]] QVector3D size() const noexcept { return m_size; }
    void setSize(const QVector3D& size);
    [[nodiscard]] QVector3D position() const noexcept { return m_position; }
    void setPosition(const QVector3D& mm);
    [[nodiscard]] QColor color() const noexcept { return m_color; }
    void setColor(const QColor& color);
    [[nodiscard]] double opacity() const noexcept { return m_opacity; }
    void setOpacity(double opacity);
    [[nodiscard]] bool isVisible() const noexcept { return m_visible; }
    void setVisible(bool visible);
    [[nodiscard]] bool wireframe() const noexcept { return m_wireframe; }
    void setWireframe(bool wireframe);

    /// The scene entity, null while no session is assigned.
    [[nodiscard]] Entity entity() const noexcept { return m_entity; }

signals:
    void sessionChanged();
    void changed();

private:
    void attach();
    void detach();
    void rebuildMesh();
    void writeMaterial();
    void writeTransform();

    QPointer<Session> m_session;
    Entity m_entity;
    MeshHandle m_mesh;
    Shape m_shape = Shape::Box;
    QVector3D m_size{10, 10, 10};
    QVector3D m_position;
    QColor m_color{200, 200, 200};
    double m_opacity = 1.0;
    bool m_visible = true;
    bool m_wireframe = false;
};

} // namespace mvx::qtquick
