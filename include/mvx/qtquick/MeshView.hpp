// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <QColor>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>
#include <QVector3D>

#include <memory>

#include <mvx/csg/CsgComponent.hpp>
#include <mvx/geometry/MeshIo.hpp>
#include <mvx/qtquick/Export.hpp>
#include <mvx/qtquick/Session.hpp>

namespace mvx::qtquick {

/// A QML-declarable mesh: a primitive, or an STL file when `source` is set. It is a thin front end: it owns one scene
/// entity (and its mesh in the session's library) and writes components when
/// its properties change. It never touches GPU objects.
class MVX_QTQUICK_EXPORT MeshView : public QObject {
    Q_OBJECT
    Q_PROPERTY(mvx::qtquick::Session* session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(Shape shape READ shape WRITE setShape NOTIFY changed)
    Q_PROPERTY(QUrl source READ source WRITE setSource NOTIFY changed)
    Q_PROPERTY(NormalMode normalMode READ normalMode WRITE setNormalMode NOTIFY changed)
    Q_PROPERTY(double creaseAngle READ creaseAngle WRITE setCreaseAngle NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QVector3D boundsCenter READ boundsCenter NOTIFY changed)
    Q_PROPERTY(double boundsRadius READ boundsRadius NOTIFY changed)
    Q_PROPERTY(QVector3D size READ size WRITE setSize NOTIFY changed)
    Q_PROPERTY(QVector3D position READ position WRITE setPosition NOTIFY changed)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY changed)
    Q_PROPERTY(double opacity READ opacity WRITE setOpacity NOTIFY changed)
    Q_PROPERTY(bool visible READ isVisible WRITE setVisible NOTIFY changed)
    Q_PROPERTY(bool wireframe READ wireframe WRITE setWireframe NOTIFY changed)
    // GPU CSG (needs a CSGVisualizer-capable SceneWindow; see docs/gpu_csg.md). The mesh must be closed, manifold and
    // outward oriented. A CSG operand is drawn by the CSG renderer only.
    /// None: an ordinary mesh. Base: the mesh that is cut or painted (needs a unique non-zero instanceId).
    Q_PROPERTY(CsgRole csgRole READ csgRole WRITE setCsgRole NOTIFY changed)
    /// Bases: unique id. Tools: optional, only needed to be another operand's parentId.
    Q_PROPERTY(uint entityId READ entityId NOTIFY sessionChanged)
    Q_PROPERTY(int instanceId READ instanceId WRITE setInstanceId NOTIFY changed)
    /// Subtract/Paint tools: instanceId of the base they affect (forward references are fine).
    Q_PROPERTY(int targetId READ targetId WRITE setTargetId NOTIFY changed)
    /// Placement: instanceId of another operand whose transform is applied on top of this one's. 0 = none.
    Q_PROPERTY(int parentId READ parentId WRITE setParentId NOTIFY changed)
    Q_PROPERTY(SurfaceMode surfaceMode READ surfaceMode WRITE setSurfaceMode NOTIFY changed)
    /// Subtract tools: colour the cut faces with this tool's colour instead of the base colour.
    Q_PROPERTY(bool colorCutFaces READ colorCutFaces WRITE setColorCutFaces NOTIFY changed)
    /// Paint tools: also show the tool's interior surface inside the remaining solid (translucent).
    Q_PROPERTY(bool paintInside READ paintInside WRITE setPaintInside NOTIFY changed)
public:
    enum class CsgRole { None, Base, Subtract, Paint };
    Q_ENUM(CsgRole)
    /// Bases: which result surfaces are shown. Front: nearest; FrontAndBack: nearest and farthest; All: nearest
    /// CSGVisualizer.maxLayers.
    enum class SurfaceMode { Front, FrontAndBack, All };
    Q_ENUM(SurfaceMode)

    /// `size`: Box = edge lengths; Sphere = (diameter, -, -); Cylinder = (diameter, -, height).
    enum class Shape { Box, Sphere, Cylinder };
    Q_ENUM(Shape)

    /// Normal generation for `source` meshes (primitives keep their own normals).
    /// Vertex: smooth per shared vertex. Face: flat per triangle. FaceVertex:
    /// per triangle corner, smooth across edges flatter than `creaseAngle`.
    enum class NormalMode { Vertex, Face, FaceVertex };
    Q_ENUM(NormalMode)

    explicit MeshView(QObject* parent = nullptr);
    ~MeshView() override;

    [[nodiscard]] Session* session() const noexcept { return m_session; }
    void setSession(Session* session);
    [[nodiscard]] Shape shape() const noexcept { return m_shape; }
    void setShape(Shape shape);
    /// A local file (file: URL or plain path) in binary or ASCII STL
    /// format. An empty URL selects `shape` again.
    [[nodiscard]] QUrl source() const noexcept { return m_source; }
    void setSource(const QUrl& source);
    [[nodiscard]] NormalMode normalMode() const noexcept { return m_normalMode; }
    void setNormalMode(NormalMode mode);
    [[nodiscard]] double creaseAngle() const noexcept { return m_creaseAngle; }
    void setCreaseAngle(double degrees);
    /// Last load failure, empty when the source loaded (or none is set).
    [[nodiscard]] QString error() const { return m_error; }
    /// Local-space bounds of the current mesh, for framing a camera.
    [[nodiscard]] QVector3D boundsCenter() const noexcept { return m_boundsCenter; }
    [[nodiscard]] double boundsRadius() const noexcept { return m_boundsRadius; }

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

    [[nodiscard]] CsgRole csgRole() const noexcept { return m_csgRole; }
    void setCsgRole(CsgRole role);
    [[nodiscard]] int instanceId() const noexcept { return m_instanceId; }
    void setInstanceId(int id);
    [[nodiscard]] int targetId() const noexcept { return m_targetId; }
    void setTargetId(int id);
    [[nodiscard]] int parentId() const noexcept { return m_parentId; }
    void setParentId(int id);
    [[nodiscard]] SurfaceMode surfaceMode() const noexcept { return m_surfaceMode; }
    void setSurfaceMode(SurfaceMode mode);
    [[nodiscard]] bool colorCutFaces() const noexcept { return m_colorCutFaces; }
    void setColorCutFaces(bool on);
    [[nodiscard]] bool paintInside() const noexcept { return m_paintInside; }
    void setPaintInside(bool on);

    /// The scene entity, null while no session is assigned.
    [[nodiscard]] Entity entity() const noexcept { return m_entity; }
    /// Identifies this view in `SceneWindow.picked` results; 0xFFFFFFFF (null) while no session is assigned.
    [[nodiscard]] uint entityId() const noexcept { return m_entity.id; }

signals:
    void sessionChanged();
    void changed();

private:
    void attach();
    void detach();
    void rebuildMesh();
    void loadSource();
    void writeMaterial();
    void writeTransform();
    void writeCsg();
    void csgChanged();

    QPointer<Session> m_session;
    Entity m_entity;
    MeshHandle m_mesh;
    QUrl m_source;
    std::shared_ptr<const TriangleMesh> m_loaded; ///< STL triangle soup, normals not yet generated
    QString m_error;
    QVector3D m_boundsCenter;
    double m_boundsRadius = 0;
    NormalMode m_normalMode = NormalMode::Vertex;
    double m_creaseAngle = 40.0;
    Shape m_shape = Shape::Box;
    QVector3D m_size{10, 10, 10};
    QVector3D m_position;
    QColor m_color{200, 200, 200};
    double m_opacity = 1.0;
    bool m_visible = true;
    bool m_wireframe = false;
    CsgRole m_csgRole = CsgRole::None;
    int m_instanceId = 0, m_targetId = 0, m_parentId = 0;
    SurfaceMode m_surfaceMode = SurfaceMode::Front;
    bool m_colorCutFaces = false, m_paintInside = false;
};

} // namespace mvx::qtquick
