// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// QML front ends of the visualization primitives of MVX::Annotation (mvx/annotation/Views.hpp). Like MeshView they
// are thin: each one owns one scene entity of its Session and rewrites the component when a property changes.
// Declare them next to the meshes:
//
//     Session { id: session }
//     SceneWindow { session: session }
//     PointView { session: session; points: [Qt.vector3d(0, 0, 0)]; labels: ["origin"] }
//     LineView  { session: session; start: Qt.vector3d(0, 0, 0); end: Qt.vector3d(0, 0, 100); dashPixels: 12 }
//
// Positions are patient/world millimetres. The annotation renderer is part of every SceneWindow engine.

#include <QColor>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantList>
#include <QVector3D>

#include <memory>
#include <vector>

#include <mvx/annotation/Views.hpp>
#include <mvx/qtquick/Export.hpp>
#include <mvx/qtquick/MeshView.hpp>
#include <mvx/qtquick/SceneWindow.hpp>
#include <mvx/qtquick/Session.hpp>

namespace mvx {
class TransformGizmo;
}

namespace mvx::qtquick {

/// Common base: the session, visibility and drawing priority; also declares the enums shared by the views.
class MVX_QTQUICK_EXPORT AnnotationView : public QObject {
    Q_OBJECT
    Q_PROPERTY(mvx::qtquick::Session* session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(bool visible MEMBER m_visible NOTIFY changed)
    /// Drawing order among annotations (higher = later = on top).
    Q_PROPERTY(int priority MEMBER m_priority NOTIFY changed)
    Q_PROPERTY(uint entityId READ entityId NOTIFY sessionChanged)
public:
    enum class Depth { OnTop, Test };
    Q_ENUM(Depth)
    enum class Corner { TopLeft, TopRight, BottomLeft, BottomRight };
    Q_ENUM(Corner)
    enum class Style { Disc, Ring, Cross, Target };
    Q_ENUM(Style)
    enum class Palette { Jet, Viridis, Turbo, CoolWarm, Heat, Grayscale };
    Q_ENUM(Palette)
    enum class HAlign { Left, Center, Right };
    Q_ENUM(HAlign)
    enum class VAlign { Top, Middle, Bottom };
    Q_ENUM(VAlign)
    enum class MeasureType { Distance, Angle, PolylineLength, Area };
    Q_ENUM(MeasureType)
    enum class Frame { LPS, RAS };
    Q_ENUM(Frame)

    explicit AnnotationView(QObject* parent = nullptr);
    ~AnnotationView() override;

    [[nodiscard]] Session* session() const noexcept { return m_session; }
    void setSession(Session* session);
    [[nodiscard]] Entity entity() const noexcept { return m_entity; }
    [[nodiscard]] uint entityId() const noexcept { return m_entity.id; }

signals:
    void sessionChanged();
    void changed();

protected:
    /// Writes the primitive's component on `entity`.
    virtual void write(Scene& scene, Entity entity) = 0;
    /// Re-writes after a change made in C++ (property changes do it automatically).
    void refresh();

    [[nodiscard]] static Vec3 vec(const QVector3D& v) { return {v.x(), v.y(), v.z()}; }
    [[nodiscard]] static Vec4f rgba(const QColor& c) { return {float(c.redF()), float(c.greenF()), float(c.blueF()), float(c.alphaF())}; }
    [[nodiscard]] static std::vector<Vec3> vecs(const QVariantList& list);
    [[nodiscard]] static DepthMode depthMode(Depth d) { return static_cast<DepthMode>(d); }

    QPointer<Session> m_session;
    Entity m_entity;
    bool m_visible = true;
    int m_priority = 0;

private:
    void attach();
    void detach();
};

/// CT landmarks: markers of constant pixel size with labels.
class MVX_QTQUICK_EXPORT PointView : public AnnotationView {
    Q_OBJECT
    Q_PROPERTY(QVariantList points MEMBER m_points NOTIFY changed)      ///< list of vector3d
    Q_PROPERTY(QStringList labels MEMBER m_labels NOTIFY changed)       ///< parallel to points; may be shorter
    Q_PROPERTY(QColor color MEMBER m_color NOTIFY changed)
    Q_PROPERTY(double sizePixels MEMBER m_size NOTIFY changed)
    Q_PROPERTY(mvx::qtquick::AnnotationView::Style style MEMBER m_style NOTIFY changed)
    Q_PROPERTY(bool showLabels MEMBER m_showLabels NOTIFY changed)
    Q_PROPERTY(double labelSizePixels MEMBER m_labelSize NOTIFY changed)
    Q_PROPERTY(mvx::qtquick::AnnotationView::Depth depth MEMBER m_depth NOTIFY changed)
public:
    using AnnotationView::AnnotationView;
protected:
    void write(Scene& scene, Entity e) override;
private:
    QVariantList m_points;
    QStringList m_labels;
    QColor m_color{255, 69, 56};
    double m_size = 10;
    Style m_style = Style::Disc;
    bool m_showLabels = true;
    double m_labelSize = 13;
    Depth m_depth = Depth::OnTop;
};

/// A straight (optionally dashed, extended) line: mechanical and anatomical axes.
class MVX_QTQUICK_EXPORT LineView : public AnnotationView {
    Q_OBJECT
    Q_PROPERTY(QVector3D start MEMBER m_start NOTIFY changed)
    Q_PROPERTY(QVector3D end MEMBER m_end NOTIFY changed)
    Q_PROPERTY(QColor color MEMBER m_color NOTIFY changed)
    Q_PROPERTY(double widthPixels MEMBER m_width NOTIFY changed)
    Q_PROPERTY(double dashPixels MEMBER m_dash NOTIFY changed)
    Q_PROPERTY(double extendStartMm MEMBER m_extendStart NOTIFY changed)
    Q_PROPERTY(double extendEndMm MEMBER m_extendEnd NOTIFY changed)
    Q_PROPERTY(bool showEndpoints MEMBER m_endpoints NOTIFY changed)
    Q_PROPERTY(QString label MEMBER m_label NOTIFY changed)
    Q_PROPERTY(mvx::qtquick::AnnotationView::Depth depth MEMBER m_depth NOTIFY changed)
public:
    using AnnotationView::AnnotationView;
protected:
    void write(Scene& scene, Entity e) override;
private:
    QVector3D m_start{0, 0, 0}, m_end{0, 0, 100};
    QColor m_color{255, 217, 38};
    double m_width = 2, m_dash = 0, m_extendStart = 0, m_extendEnd = 0;
    bool m_endpoints = false;
    QString m_label;
    Depth m_depth = Depth::OnTop;
};

/// A chain of segments: trajectories and (closed) contours.
class MVX_QTQUICK_EXPORT PolylineView : public AnnotationView {
    Q_OBJECT
    Q_PROPERTY(QVariantList points MEMBER m_points NOTIFY changed)
    Q_PROPERTY(bool closed MEMBER m_closed NOTIFY changed)
    Q_PROPERTY(QColor color MEMBER m_color NOTIFY changed)
    Q_PROPERTY(double widthPixels MEMBER m_width NOTIFY changed)
    Q_PROPERTY(double dashPixels MEMBER m_dash NOTIFY changed)
    Q_PROPERTY(bool showVertices MEMBER m_vertices NOTIFY changed)
    Q_PROPERTY(bool showDirection MEMBER m_direction NOTIFY changed)
    Q_PROPERTY(mvx::qtquick::AnnotationView::Depth depth MEMBER m_depth NOTIFY changed)
public:
    using AnnotationView::AnnotationView;
protected:
    void write(Scene& scene, Entity e) override;
private:
    QVariantList m_points;
    bool m_closed = false;
    QColor m_color{51, 217, 242};
    double m_width = 2, m_dash = 0;
    bool m_vertices = false, m_direction = false;
    Depth m_depth = Depth::OnTop;
};

/// A rectangular plane patch: resection and slice planes.
class MVX_QTQUICK_EXPORT PlaneView : public AnnotationView {
    Q_OBJECT
    Q_PROPERTY(QVector3D center MEMBER m_center NOTIFY changed)
    Q_PROPERTY(QVector3D normal MEMBER m_normal NOTIFY changed)
    Q_PROPERTY(QVector3D up MEMBER m_up NOTIFY changed)
    Q_PROPERTY(double width MEMBER m_widthMm NOTIFY changed)
    Q_PROPERTY(double height MEMBER m_heightMm NOTIFY changed)
    Q_PROPERTY(QColor fillColor MEMBER m_fill NOTIFY changed)
    Q_PROPERTY(QColor borderColor MEMBER m_border NOTIFY changed)
    Q_PROPERTY(int gridLines MEMBER m_grid NOTIFY changed)
    Q_PROPERTY(bool showNormal MEMBER m_showNormal NOTIFY changed)
    Q_PROPERTY(mvx::qtquick::AnnotationView::Depth depth MEMBER m_depth NOTIFY changed)
public:
    using AnnotationView::AnnotationView;
protected:
    void write(Scene& scene, Entity e) override;
private:
    QVector3D m_center{0, 0, 0}, m_normal{0, 0, 1}, m_up{0, 1, 0};
    double m_widthMm = 100, m_heightMm = 100;
    QColor m_fill = QColor::fromRgbF(0.2f, 0.65f, 1.0f, 0.28f);
    QColor m_border = QColor::fromRgbF(0.3f, 0.75f, 1.0f, 1.0f);
    int m_grid = 0;
    bool m_showNormal = true;
    Depth m_depth = Depth::Test;
};

/// An arrow: a direction, an alignment error, a planned movement.
class MVX_QTQUICK_EXPORT ArrowView : public AnnotationView {
    Q_OBJECT
    Q_PROPERTY(QVector3D start MEMBER m_start NOTIFY changed)
    Q_PROPERTY(QVector3D end MEMBER m_end NOTIFY changed)
    Q_PROPERTY(QColor color MEMBER m_color NOTIFY changed)
    Q_PROPERTY(double shaftWidthPixels MEMBER m_width NOTIFY changed)
    Q_PROPERTY(bool doubleEnded MEMBER m_double NOTIFY changed)
    Q_PROPERTY(QString label MEMBER m_label NOTIFY changed)
    Q_PROPERTY(mvx::qtquick::AnnotationView::Depth depth MEMBER m_depth NOTIFY changed)
public:
    using AnnotationView::AnnotationView;
protected:
    void write(Scene& scene, Entity e) override;
private:
    QVector3D m_start{0, 0, 0}, m_end{0, 0, 50};
    QColor m_color{77, 217, 89};
    double m_width = 3;
    bool m_double = false;
    QString m_label;
    Depth m_depth = Depth::OnTop;
};

/// Text anchored at a 3D position, or at a corner of the view (screenSpace).
class MVX_QTQUICK_EXPORT TextView : public AnnotationView {
    Q_OBJECT
    Q_PROPERTY(QString text MEMBER m_text NOTIFY changed)
    Q_PROPERTY(QVector3D position MEMBER m_position NOTIFY changed)
    Q_PROPERTY(QColor color MEMBER m_color NOTIFY changed)
    Q_PROPERTY(double sizePixels MEMBER m_size NOTIFY changed)
    Q_PROPERTY(mvx::qtquick::AnnotationView::HAlign hAlign MEMBER m_h NOTIFY changed)
    Q_PROPERTY(mvx::qtquick::AnnotationView::VAlign vAlign MEMBER m_v NOTIFY changed)
    Q_PROPERTY(double offsetX MEMBER m_offsetX NOTIFY changed)
    Q_PROPERTY(double offsetY MEMBER m_offsetY NOTIFY changed)
    Q_PROPERTY(QColor background MEMBER m_background NOTIFY changed)
    Q_PROPERTY(bool screenSpace MEMBER m_screen NOTIFY changed)
    Q_PROPERTY(mvx::qtquick::AnnotationView::Corner corner MEMBER m_corner NOTIFY changed)
    Q_PROPERTY(mvx::qtquick::AnnotationView::Depth depth MEMBER m_depth NOTIFY changed)
public:
    using AnnotationView::AnnotationView;
protected:
    void write(Scene& scene, Entity e) override;
private:
    QString m_text;
    QVector3D m_position{0, 0, 0};
    QColor m_color{255, 255, 255};
    double m_size = 14, m_offsetX = 0, m_offsetY = 0;
    HAlign m_h = HAlign::Left;
    VAlign m_v = VAlign::Bottom;
    QColor m_background{0, 0, 0, 0};
    bool m_screen = false;
    Corner m_corner = Corner::TopLeft;
    Depth m_depth = Depth::OnTop;
};

/// Many points of constant pixel size (probe samples). Points are added from C++ or with the invokables.
class MVX_QTQUICK_EXPORT PointCloudView : public AnnotationView {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(mvx::qtquick::AnnotationView::Palette palette MEMBER m_palette NOTIFY changed)
    Q_PROPERTY(QColor color MEMBER m_color NOTIFY changed)
    Q_PROPERTY(double sizePixels MEMBER m_size NOTIFY changed)
    Q_PROPERTY(mvx::qtquick::AnnotationView::Depth depth MEMBER m_depth NOTIFY changed)
public:
    using AnnotationView::AnnotationView;
    [[nodiscard]] int count() const noexcept { return int(m_positions.size()); }
    /// `scalar` colours the point through the palette (all points must then have one; NaN is replaced by 0).
    Q_INVOKABLE void addPoint(const QVector3D& position, double scalar = 0.0);
    Q_INVOKABLE void addPoints(const QVariantList& positions);
    Q_INVOKABLE void clear();
protected:
    void write(Scene& scene, Entity e) override;
private:
    std::vector<Vec3f> m_positions;
    std::vector<float> m_scalars;
    bool m_scalarsUsed = false;
    Palette m_palette = Palette::Jet;
    QColor m_color{242, 217, 51};
    double m_size = 4;
    Depth m_depth = Depth::Test;
};

/// A surface coloured by a scalar per vertex (distance heat map) with a colour-bar legend. Give it `source` and
/// `reference` (STL files; the signed distance of every source vertex to the reference surface is shown), or call
/// setField() from C++ with your own scalars.
class MVX_QTQUICK_EXPORT ScalarFieldView : public AnnotationView {
    Q_OBJECT
    Q_PROPERTY(QUrl source MEMBER m_source WRITE setSource NOTIFY changed)
    Q_PROPERTY(QUrl reference MEMBER m_reference WRITE setReference NOTIFY changed)
    Q_PROPERTY(bool signedDistance MEMBER m_signed WRITE setSigned NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(mvx::qtquick::AnnotationView::Palette palette MEMBER m_palette NOTIFY changed)
    Q_PROPERTY(double rangeMin MEMBER m_min NOTIFY changed)
    Q_PROPERTY(double rangeMax MEMBER m_max NOTIFY changed)
    Q_PROPERTY(int bands MEMBER m_bands NOTIFY changed)
    Q_PROPERTY(double opacity MEMBER m_opacity NOTIFY changed)
    Q_PROPERTY(bool showLegend MEMBER m_legend NOTIFY changed)
    Q_PROPERTY(QString legendTitle MEMBER m_title NOTIFY changed)
    Q_PROPERTY(mvx::qtquick::AnnotationView::Corner legendCorner MEMBER m_corner NOTIFY changed)
public:
    using AnnotationView::AnnotationView;
    void setSource(const QUrl& url);
    void setReference(const QUrl& url);
    void setSigned(bool on);
    [[nodiscard]] QString error() const { return m_error; }
    /// Shows `mesh` coloured by `scalars` (one per vertex).
    void setField(std::shared_ptr<const TriangleMesh> mesh, std::vector<float> scalars);
protected:
    void write(Scene& scene, Entity e) override;
private:
    void recompute();
    QUrl m_source, m_reference;
    bool m_signed = true;
    QString m_error;
    std::shared_ptr<const TriangleMesh> m_mesh;
    std::vector<float> m_scalars;
    Palette m_palette = Palette::CoolWarm;
    double m_min = -4, m_max = 4;
    int m_bands = 0;
    double m_opacity = 1;
    bool m_legend = true;
    QString m_title = QStringLiteral("Distance");
    Corner m_corner = Corner::BottomRight;
};

/// Anatomical orientation widget in a corner of the view.
class MVX_QTQUICK_EXPORT OrientationMarker : public AnnotationView {
    Q_OBJECT
    Q_PROPERTY(mvx::qtquick::AnnotationView::Corner corner MEMBER m_corner NOTIFY changed)
    Q_PROPERTY(double sizePixels MEMBER m_size NOTIFY changed)
    Q_PROPERTY(mvx::qtquick::AnnotationView::Frame frame MEMBER m_frame NOTIFY changed)
    Q_PROPERTY(bool showLetters MEMBER m_letters NOTIFY changed)
public:
    using AnnotationView::AnnotationView;
protected:
    void write(Scene& scene, Entity e) override;
private:
    Corner m_corner = Corner::BottomLeft;
    double m_size = 110;
    Frame m_frame = Frame::LPS;
    bool m_letters = true;
};

/// A distance, angle, length or area drawn on the scene with its value as a label.
class MVX_QTQUICK_EXPORT MeasurementView : public AnnotationView {
    Q_OBJECT
    Q_PROPERTY(mvx::qtquick::AnnotationView::MeasureType type MEMBER m_type NOTIFY changed)
    Q_PROPERTY(QVariantList points MEMBER m_points NOTIFY changed)
    Q_PROPERTY(QColor color MEMBER m_color NOTIFY changed)
    Q_PROPERTY(QString prefix MEMBER m_prefix NOTIFY changed)
    Q_PROPERTY(int decimals MEMBER m_decimals NOTIFY changed)
    Q_PROPERTY(bool showLabel MEMBER m_showLabel NOTIFY changed)
    Q_PROPERTY(mvx::qtquick::AnnotationView::Depth depth MEMBER m_depth NOTIFY changed)
    /// The measured value (mm, degrees or mm²); NaN until there are enough points.
    Q_PROPERTY(double value READ value NOTIFY changed)
    /// The value with its unit, as drawn.
    Q_PROPERTY(QString text READ text NOTIFY changed)
public:
    using AnnotationView::AnnotationView;
    [[nodiscard]] double value() const;
    [[nodiscard]] QString text() const;
protected:
    void write(Scene& scene, Entity e) override;
private:
    [[nodiscard]] MeasurementViewComponent component() const;
    MeasureType m_type = MeasureType::Distance;
    QVariantList m_points;
    QColor m_color{255, 217, 38};
    QString m_prefix;
    int m_decimals = 1;
    bool m_showLabel = true;
    Depth m_depth = Depth::OnTop;
};

/// A 3D crosshair (optionally with the three slice planes): follows `position`.
class MVX_QTQUICK_EXPORT CrosshairView : public AnnotationView {
    Q_OBJECT
    Q_PROPERTY(QVector3D position MEMBER m_position NOTIFY changed)
    Q_PROPERTY(QVector3D boundsMin MEMBER m_min NOTIFY changed)
    Q_PROPERTY(QVector3D boundsMax MEMBER m_max NOTIFY changed)
    Q_PROPERTY(bool useBounds MEMBER m_useBounds NOTIFY changed)
    Q_PROPERTY(double halfLengthMm MEMBER m_half NOTIFY changed)
    Q_PROPERTY(bool showPlanes MEMBER m_planes NOTIFY changed)
    Q_PROPERTY(double widthPixels MEMBER m_width NOTIFY changed)
    Q_PROPERTY(mvx::qtquick::AnnotationView::Depth depth MEMBER m_depth NOTIFY changed)
public:
    using AnnotationView::AnnotationView;
protected:
    void write(Scene& scene, Entity e) override;
private:
    QVector3D m_position{0, 0, 0}, m_min{-100, -100, -100}, m_max{100, 100, 100};
    bool m_useBounds = false, m_planes = false;
    double m_half = 100, m_width = 1.5;
    Depth m_depth = Depth::OnTop;
};

/// Translate / rotate / scale handles on a MeshView. Forward the mouse of a SceneWindow to hover(), press(), move()
/// and release(); press() returns true when the click grabbed a handle (the gizmo then owns the drag).
class MVX_QTQUICK_EXPORT TransformGizmo : public QObject {
    Q_OBJECT
    Q_PROPERTY(mvx::qtquick::Session* session READ session WRITE setSession NOTIFY sessionChanged)
    /// The mesh to move. The gizmo writes the mesh's entity transform directly (translation, rotation and scale);
    /// assigning `target.position` afterwards replaces it by a pure translation (use it to reset).
    Q_PROPERTY(mvx::qtquick::MeshView* target READ target WRITE setTarget NOTIFY targetChanged)
    Q_PROPERTY(Mode mode READ mode WRITE setMode NOTIFY optionsChanged)
    Q_PROPERTY(bool localSpace READ localSpace WRITE setLocalSpace NOTIFY optionsChanged)
    Q_PROPERTY(bool snap READ snap WRITE setSnap NOTIFY optionsChanged)
    Q_PROPERTY(double snapMm MEMBER m_snapMm NOTIFY optionsChanged)
    Q_PROPERTY(double snapDegrees MEMBER m_snapDegrees NOTIFY optionsChanged)
    Q_PROPERTY(double sizePixels READ sizePixels WRITE setSizePixels NOTIFY optionsChanged)
    Q_PROPERTY(bool visible READ isVisible WRITE setVisible NOTIFY optionsChanged)
    Q_PROPERTY(bool dragging READ dragging NOTIFY draggingChanged)
public:
    enum class Mode { Translate, Rotate, Scale };
    Q_ENUM(Mode)
    explicit TransformGizmo(QObject* parent = nullptr);
    ~TransformGizmo() override;

    [[nodiscard]] Session* session() const noexcept { return m_session; }
    void setSession(Session* session);
    [[nodiscard]] MeshView* target() const noexcept { return m_target; }
    void setTarget(MeshView* target);
    [[nodiscard]] Mode mode() const noexcept { return m_mode; }
    void setMode(Mode mode);
    [[nodiscard]] bool localSpace() const noexcept { return m_local; }
    void setLocalSpace(bool local);
    [[nodiscard]] bool snap() const noexcept { return m_snap; }
    void setSnap(bool on);
    [[nodiscard]] double sizePixels() const noexcept { return m_sizePixels; }
    void setSizePixels(double px);
    [[nodiscard]] bool isVisible() const noexcept { return m_visible; }
    void setVisible(bool visible);
    [[nodiscard]] bool dragging() const noexcept;

    /// Pointer events in item coordinates of `view` (the SceneWindow showing the session).
    Q_INVOKABLE void hover(mvx::qtquick::SceneWindow* view, qreal x, qreal y);
    Q_INVOKABLE bool press(mvx::qtquick::SceneWindow* view, qreal x, qreal y);
    Q_INVOKABLE void move(mvx::qtquick::SceneWindow* view, qreal x, qreal y);
    Q_INVOKABLE void release();
    /// Re-reads the target's position (after you changed `target.position`).
    Q_INVOKABLE void refresh();

signals:
    void sessionChanged();
    void targetChanged();
    void optionsChanged();
    void draggingChanged();
    /// The gizmo moved the target (`position` is its new translation in mm).
    void targetMoved(const QVector3D& position);

private:
    void rebuild();
    void applyOptions();

    QPointer<Session> m_session;
    QPointer<MeshView> m_target;
    std::unique_ptr<mvx::TransformGizmo> m_gizmo;
    Mode m_mode = Mode::Translate;
    bool m_local = false, m_snap = false, m_visible = true, m_wasDragging = false;
    double m_snapMm = 5, m_snapDegrees = 15, m_sizePixels = 110;
};

} // namespace mvx::qtquick
