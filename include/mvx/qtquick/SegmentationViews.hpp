// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Qt Quick types for label maps (docs/segmentation.md). Built when MVX_BUILD_SEGMENTATION is on; registered by
// registerQmlTypes() as LabelVolume and SegmentationView.

#include <memory>
#include <optional>

#include <QAbstractListModel>
#include <QColor>

#include <mvx/imaging/VolumeLibrary.hpp>
#include <mvx/qtquick/SceneWindow.hpp>
#include <mvx/segmentation/LabelVolumeLibrary.hpp>
#include <mvx/segmentation/SegmentationMpr.hpp>

namespace mvx::qtquick {

class LabelVolumeSource;

/// The labels of a LabelVolume: those of its table and those present in its voxels. Editable roles
/// (`labelName`, `labelColor`, `labelOpacity`, `labelVisible`, `labelPickable`) change the label table, so every
/// view follows.
class MVX_QTQUICK_EXPORT SegmentationLabelModel : public QAbstractListModel {
    Q_OBJECT
public:
    enum Role { IdRole = Qt::UserRole + 1, NameRole, ColorRole, OpacityRole, VisibleRole, PickableRole };

    explicit SegmentationLabelModel(LabelVolumeSource& source);

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;
    bool setData(const QModelIndex& index, const QVariant& value, int role) override;
    [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override;
    /// setData by row and role name, for QML controls.
    Q_INVOKABLE bool edit(int row, const QString& role, const QVariant& value);

private:
    friend class LabelVolumeSource;
    void reload();
    LabelVolumeSource& m_source;
    std::vector<std::uint32_t> m_ids;
};

/// A label map with the image it segments, shown in a Session: three synchronized MPR planes and a 3D view (see
/// SegmentationView), sharing the crosshair, the selection and the label table. One per Session; the session must
/// be set before its first view is shown. Belongs to the GUI thread.
class MVX_QTQUICK_EXPORT LabelVolumeSource : public QObject {
    Q_OBJECT
    Q_PROPERTY(mvx::qtquick::Session* session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(mvx::qtquick::SegmentationLabelModel* labels READ labels CONSTANT)
    Q_PROPERTY(bool ready READ isReady NOTIFY dataChanged)
    /// Where the three planes meet, in the image's patient coordinates (mm).
    Q_PROPERTY(QVector3D crosshair READ crosshair WRITE setCrosshair NOTIFY crosshairChanged)
    /// The label emphasised in every view; 0 for none. Set by clicking a view.
    Q_PROPERTY(uint selectedLabel READ selectedLabel WRITE setSelectedLabel NOTIFY selectedLabelChanged)
    /// Outlines instead of filled regions.
    Q_PROPERTY(bool boundaryOnly READ boundaryOnly WRITE setBoundaryOnly NOTIFY appearanceChanged)
    Q_PROPERTY(double overlayOpacity READ overlayOpacity WRITE setOverlayOpacity NOTIFY appearanceChanged)
    /// false: the slices show the segmentation only.
    Q_PROPERTY(bool imageVisible READ imageVisible WRITE setImageVisible NOTIFY appearanceChanged)
public:
    explicit LabelVolumeSource(QObject* parent = nullptr);
    ~LabelVolumeSource() override;

    /// Shows `labels` over `image`; replaces what was shown.
    [[nodiscard]] Result<void> setData(std::shared_ptr<const ImageVolume> image,
                                       std::shared_ptr<const LabelVolume> labels, LabelTable table);
    /// New voxels for the same structures (for example after an edit): uploaded once, shown by every view.
    [[nodiscard]] Result<void> updateVoxels(std::shared_ptr<const LabelVolume> labels);

    [[nodiscard]] Session* session() const noexcept { return m_session; }
    void setSession(Session* session);
    [[nodiscard]] SegmentationLabelModel* labels() noexcept { return &m_model; }
    [[nodiscard]] bool isReady() const noexcept { return m_views.has_value(); }
    [[nodiscard]] std::shared_ptr<LabelVolumeLibrary> library() const noexcept { return m_library; }
    [[nodiscard]] LabelVolumeHandle handle() const noexcept { return m_handle; }

    [[nodiscard]] QVector3D crosshair() const;
    void setCrosshair(const QVector3D& patient);
    [[nodiscard]] uint selectedLabel() const noexcept { return m_selected; }
    void setSelectedLabel(uint label);
    [[nodiscard]] bool boundaryOnly() const noexcept { return m_boundary; }
    void setBoundaryOnly(bool on);
    [[nodiscard]] double overlayOpacity() const noexcept { return m_opacity; }
    void setOverlayOpacity(double opacity);
    [[nodiscard]] bool imageVisible() const noexcept { return m_imageVisible; }
    void setImageVisible(bool visible);

    /// `labelId`, `name`, `color`, `opacity`, `visible`, `pickable` and `metadata` of a label.
    Q_INVOKABLE QVariantMap labelInfo(uint id) const;
    /// Moves one plane (0 axial, 1 coronal, 2 sagittal) along its normal by `steps` voxels.
    Q_INVOKABLE void scroll(int orientation, int steps);

    [[nodiscard]] const MprViewSet* mprViews() const noexcept { return m_views ? &*m_views : nullptr; }

signals:
    void sessionChanged();
    void dataChanged();
    void crosshairChanged();
    void selectedLabelChanged();
    void appearanceChanged();

private:
    friend class SegmentationLabelModel;
    void build();
    void destroyEntities();
    void applyAppearance();
    void changed();
    [[nodiscard]] bool editLabel(SegmentationLabel label);

    std::shared_ptr<LabelVolumeLibrary> m_library;
    std::shared_ptr<VolumeLibrary> m_images;
    std::shared_ptr<const ImageVolume> m_image;
    LabelVolumeHandle m_handle;
    VolumeHandle m_imageHandle;
    QPointer<Session> m_session;
    Entity m_placement, m_volumeEntity;
    std::optional<MprViewSet> m_views;
    std::optional<SegmentationMprOverlay> m_overlay;
    SegmentationLabelModel m_model;
    uint m_selected = 0;
    bool m_boundary = false, m_imageVisible = true;
    double m_opacity = 1.0;
};

/// One view of a LabelVolume: an MPR plane or the 3D segmentation. Hovering inspects, clicking selects the label
/// under the pointer (in a plane it also moves the crosshair there). The wheel scrolls a plane and zooms the 3D
/// view; dragging orbits the 3D view. Picks are GPU picks, answered on the GUI thread.
class MVX_QTQUICK_EXPORT SegmentationView : public SceneWindow {
    Q_OBJECT
    Q_PROPERTY(mvx::qtquick::LabelVolumeSource* labelVolume READ labelVolume WRITE setLabelVolume NOTIFY labelVolumeChanged)
    Q_PROPERTY(Orientation orientation READ orientation WRITE setOrientation NOTIFY orientationChanged)
    /// What a 3D pick returns: a mvx::SegmentationPickPolicy value (0 first visible, 2 first boundary).
    Q_PROPERTY(int pickPolicy READ pickPolicy WRITE setPickPolicy NOTIFY pickPolicyChanged)
    /// What is under the pointer: empty, or the map of SceneWindow::pickFinished.
    Q_PROPERTY(QVariantMap inspection READ inspection NOTIFY inspectionChanged)
public:
    enum Orientation { Axial = 0, Coronal = 1, Sagittal = 2, ThreeD = 3 };
    Q_ENUM(Orientation)

    explicit SegmentationView(QQuickItem* parent = nullptr);

    [[nodiscard]] LabelVolumeSource* labelVolume() const noexcept { return m_source; }
    void setLabelVolume(LabelVolumeSource* source);
    [[nodiscard]] Orientation orientation() const noexcept { return m_orientation; }
    void setOrientation(Orientation orientation);
    [[nodiscard]] int pickPolicy() const noexcept { return m_policy; }
    void setPickPolicy(int policy);
    [[nodiscard]] QVariantMap inspection() const { return m_inspection; }

    /// What a click does: picks at item coordinates, then selects the label found (0 on background).
    Q_INVOKABLE void select(qreal x, qreal y);

signals:
    void labelVolumeChanged();
    void orientationChanged();
    void pickPolicyChanged();
    void inspectionChanged();
    /// A click was answered: the hit (empty when nothing was there).
    void selected(const QVariantMap& hit);

protected:
    void configureView(Entity& camera, std::uint32_t& layerMask) const override;
    void configurePick(PickQuery& query) const override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    QPointer<LabelVolumeSource> m_source;
    Orientation m_orientation = ThreeD;
    int m_policy = 0;
    int m_selectRequest = 0;
    double m_wheel = 0;
    QVariantMap m_inspection;
};

} // namespace mvx::qtquick
