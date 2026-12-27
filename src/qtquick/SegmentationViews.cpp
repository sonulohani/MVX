// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/qtquick/SegmentationViews.hpp>

#include <algorithm>
#include <set>

#include <QMouseEvent>

#include <mvx/qtquick/OrbitCameraController.hpp>
#include <mvx/scene/Components.hpp>
#include <mvx/segmentation/SegmentationRenderer.hpp>
#include <mvx/volume/LineOverlay.hpp>
#include <mvx/volume/VolumeRenderer.hpp>

namespace mvx::qtquick {

namespace {
constexpr const char* kSessionMark = "mvxHasLabelVolume";
}

// ---- model ---------------------------------------------------------------------------------------------------

SegmentationLabelModel::SegmentationLabelModel(LabelVolumeSource& source) : m_source(source) {}

int SegmentationLabelModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(m_ids.size());
}

QHash<int, QByteArray> SegmentationLabelModel::roleNames() const
{
    return {{IdRole, "labelId"},           {NameRole, "labelName"},       {ColorRole, "labelColor"},
            {OpacityRole, "labelOpacity"}, {VisibleRole, "labelVisible"}, {PickableRole, "labelPickable"}};
}

QVariant SegmentationLabelModel::data(const QModelIndex& index, int role) const
{
    const LabelSnapshot s = m_source.m_library->snapshot(m_source.m_handle);
    if (!s || !index.isValid() || index.row() >= rowCount())
        return {};
    const SegmentationLabel l = s.table->resolve(m_ids[static_cast<std::size_t>(index.row())]);
    switch (role) {
    case IdRole: return l.id;
    case Qt::DisplayRole:
    case NameRole: return QString::fromStdString(l.name);
    case ColorRole: return QColor::fromRgbF(l.color.x, l.color.y, l.color.z);
    case OpacityRole: return double(l.opacity);
    case VisibleRole: return l.visible;
    case PickableRole: return l.pickable;
    default: return {};
    }
}

bool SegmentationLabelModel::setData(const QModelIndex& index, const QVariant& value, int role)
{
    const LabelSnapshot s = m_source.m_library->snapshot(m_source.m_handle);
    if (!s || !index.isValid() || index.row() >= rowCount())
        return false;
    SegmentationLabel l = s.table->resolve(m_ids[static_cast<std::size_t>(index.row())]);
    switch (role) {
    case NameRole: l.name = value.toString().toStdString(); break;
    case ColorRole: {
        const QColor c = value.value<QColor>();
        if (!c.isValid())
            return false;
        l.color = {float(c.redF()), float(c.greenF()), float(c.blueF())};
        break;
    }
    case OpacityRole: l.opacity = std::clamp(value.toFloat(), 0.0f, 1.0f); break;
    case VisibleRole: l.visible = value.toBool(); break;
    case PickableRole: l.pickable = value.toBool(); break;
    default: return false;
    }
    if (!m_source.editLabel(std::move(l)))
        return false;
    emit dataChanged(index, index, {role});
    return true;
}

Qt::ItemFlags SegmentationLabelModel::flags(const QModelIndex& index) const
{
    return QAbstractListModel::flags(index) | Qt::ItemIsEditable;
}

bool SegmentationLabelModel::edit(int row, const QString& role, const QVariant& value)
{
    const int r = roleNames().key(role.toLatin1(), -1);
    return r >= 0 && setData(index(row), value, r);
}

void SegmentationLabelModel::reload()
{
    beginResetModel();
    m_ids.clear();
    if (const LabelSnapshot s = m_source.m_library->snapshot(m_source.m_handle)) {
        std::set<std::uint32_t> ids;
        for (const std::uint32_t id : s.volume->presentLabels())
            if (id != 0)
                ids.insert(id);
        for (const SegmentationLabel& l : s.table->labels())
            ids.insert(l.id);
        m_ids.assign(ids.begin(), ids.end());
    }
    endResetModel();
}

// ---- source --------------------------------------------------------------------------------------------------

LabelVolumeSource::LabelVolumeSource(QObject* parent)
    : QObject(parent), m_library(std::make_shared<LabelVolumeLibrary>()), m_images(std::make_shared<VolumeLibrary>()),
      m_model(*this)
{
}

LabelVolumeSource::~LabelVolumeSource()
{
    destroyEntities();
}

void LabelVolumeSource::setSession(Session* session)
{
    if (session == m_session.data())
        return;
    if (session && session->property(kSessionMark).toBool()) {
        qWarning("MVX: a Session shows one LabelVolume");
        return;
    }
    destroyEntities();
    m_session = session; // the engines of the previous session keep their renderers, which now draw nothing
    if (session) {
        session->setProperty(kSessionMark, true);
        session->addEngineExtension([labels = m_library, images = m_images](EngineBuilder& b) {
            b.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor())
                .addExtractor<SegmentationComponent, SegmentationItem>(segmentationExtractor())
                .addExtractor<LineOverlayComponent, LineOverlayItem>(lineOverlayExtractor())
                .addRenderer(std::make_unique<VolumeRenderer>(images))
                .addRenderer(std::make_unique<SegmentationRenderer>(labels, images))
                .addRenderer(std::make_unique<LineOverlayRenderer>());
        });
        build();
    }
    emit sessionChanged();
}

Result<void> LabelVolumeSource::setData(std::shared_ptr<const ImageVolume> image,
                                        std::shared_ptr<const LabelVolume> labels, LabelTable table)
{
    if (!image || !labels)
        return makeError(ErrorCode::InvalidArgument, "LabelVolume needs an image and a label map");
    destroyEntities();
    if (m_handle.isValid())
        (void)m_library->remove(m_handle);
    if (m_imageHandle.isValid())
        (void)m_images->remove(m_imageHandle);
    m_handle = {};
    m_imageHandle = {};
    auto added = m_library->add(std::move(labels), std::move(table));
    if (!added)
        return added.error();
    auto shown = m_images->add(image);
    if (!shown)
        return shown.error();
    m_handle = added.value();
    m_imageHandle = shown.value();
    m_image = std::move(image);
    m_selected = 0;
    build();
    m_model.reload();
    emit selectedLabelChanged();
    emit dataChanged();
    return {};
}

Result<void> LabelVolumeSource::updateVoxels(std::shared_ptr<const LabelVolume> labels)
{
    if (auto updated = m_library->update(m_handle, std::move(labels)); !updated)
        return updated;
    m_model.reload();
    changed();
    emit dataChanged();
    return {};
}

void LabelVolumeSource::destroyEntities()
{
    m_views.reset();
    m_overlay.reset();
    if (m_session) {
        for (const Entity e : {m_volumeEntity, m_placement})
            if (m_session->scene().isValid(e))
                (void)m_session->scene().destroyEntity(e);
        changed();
    }
    m_placement = m_volumeEntity = {};
}

void LabelVolumeSource::build()
{
    if (!m_session || !m_image || !m_handle.isValid())
        return;
    Scene& scene = m_session->scene();
    const VolumeGeometry& g = m_image->geometry();
    // patient -> a y-up world: superior up, anterior towards the orbit camera's starting side
    Quat orientation = quatFromAxisAngle({1, 0, 0}, radians(-90));
    if (g.frame == PatientFrame::RAS)
        orientation = quatFromAxisAngle({0, 1, 0}, radians(180)) * orientation;
    m_placement = scene.createEntity("LabelVolume");
    scene.setLocalTransform(m_placement, Transform{{}, orientation, {1, 1, 1}});

    auto views = MprViewSet::create(scene, m_placement, m_imageHandle, m_image);
    if (!views) {
        qWarning("MVX: %s", views.error().message.c_str());
        return;
    }
    m_views.emplace(std::move(views).value());

    SegmentationComponent c;
    c.labels = m_handle;
    c.sourceVolume = m_imageHandle;
    auto overlay = SegmentationMprOverlay::create(scene, m_placement, *m_views, c);
    if (!overlay) {
        qWarning("MVX: %s", overlay.error().message.c_str());
        return;
    }
    m_overlay.emplace(std::move(overlay).value());

    m_volumeEntity = scene.createEntity("Segmentation3D");
    (void)scene.setParent(m_volumeEntity, m_placement);
    scene.addComponent<SegmentationComponent>(m_volumeEntity, c);
    scene.addComponent<RenderLayerComponent>(m_volumeEntity, RenderLayerComponent{1u});

    const Vec3 centre = transformPoint(scene.getWorldTransform(m_placement), g.centerPatient());
    m_session->orbit()->frame({float(centre.x), float(centre.y), float(centre.z)}, 0.45 * length(g.extentMm()));
    applyAppearance();
}

void LabelVolumeSource::applyAppearance()
{
    if (!m_session || !m_views || !m_overlay)
        return;
    const auto edit = [this](SegmentationComponent& c) {
        c.style = m_boundary ? SegmentationStyle::Boundary : SegmentationStyle::Filled;
        c.opacity = static_cast<float>(m_opacity);
        c.highlightedLabel = m_selected;
    };
    m_overlay->edit(edit);
    m_session->scene().patchComponent<SegmentationComponent>(m_volumeEntity, [this](SegmentationComponent& c) {
        c.opacity = static_cast<float>(m_opacity);
        c.highlightedLabel = m_selected;
    });
    for (const MprAxis axis : {MprAxis::Axial, MprAxis::Coronal, MprAxis::Sagittal})
        m_session->scene().setVisible(m_views->view(axis).slice, m_imageVisible);
    changed();
}

void LabelVolumeSource::changed()
{
    if (m_session)
        m_session->notifyChanged();
}

bool LabelVolumeSource::editLabel(SegmentationLabel label)
{
    if (!m_library->setLabel(m_handle, std::move(label)))
        return false;
    changed();
    return true;
}

QVector3D LabelVolumeSource::crosshair() const
{
    if (!m_views)
        return {};
    const Vec3 p = m_views->crosshair();
    return {float(p.x), float(p.y), float(p.z)};
}

void LabelVolumeSource::setCrosshair(const QVector3D& patient)
{
    if (!m_views || patient == crosshair())
        return;
    m_views->setCrosshair({patient.x(), patient.y(), patient.z()});
    m_overlay->sync(*m_views);
    changed();
    emit crosshairChanged();
}

void LabelVolumeSource::scroll(int orientation, int steps)
{
    if (!m_views || orientation < 0 || orientation > 2 || steps == 0)
        return;
    const Vec3 s = m_image->geometry().spacing;
    m_views->scroll(static_cast<MprAxis>(orientation), steps * std::min({s.x, s.y, s.z}));
    m_overlay->sync(*m_views);
    changed();
    emit crosshairChanged();
}

void LabelVolumeSource::setSelectedLabel(uint label)
{
    if (label == m_selected)
        return;
    m_selected = label;
    applyAppearance();
    emit selectedLabelChanged();
}

void LabelVolumeSource::setBoundaryOnly(bool on)
{
    if (on == m_boundary)
        return;
    m_boundary = on;
    applyAppearance();
    emit appearanceChanged();
}

void LabelVolumeSource::setOverlayOpacity(double opacity)
{
    opacity = std::clamp(opacity, 0.0, 1.0);
    if (opacity == m_opacity)
        return;
    m_opacity = opacity;
    applyAppearance();
    emit appearanceChanged();
}

void LabelVolumeSource::setImageVisible(bool visible)
{
    if (visible == m_imageVisible)
        return;
    m_imageVisible = visible;
    applyAppearance();
    emit appearanceChanged();
}

QVariantMap LabelVolumeSource::labelInfo(uint id) const
{
    const LabelSnapshot s = m_library->snapshot(m_handle);
    if (!s || id == 0)
        return {};
    const SegmentationLabel l = s.table->resolve(id);
    QVariantMap metadata;
    for (const auto& [key, value] : l.metadata)
        metadata.insert(QString::fromStdString(key), QString::fromStdString(value));
    return {{"labelId", l.id},
            {"name", QString::fromStdString(l.name)},
            {"color", QColor::fromRgbF(l.color.x, l.color.y, l.color.z)},
            {"opacity", double(l.opacity)},
            {"visible", l.visible},
            {"pickable", l.pickable},
            {"metadata", metadata}};
}

// ---- view ----------------------------------------------------------------------------------------------------

SegmentationView::SegmentationView(QQuickItem* parent) : SceneWindow(parent)
{
    setPickTargets(PickSegmentation | PickVolumes);
    setHoverPicking(true);
    const auto first = [](const QVariantList& hits) { return hits.isEmpty() ? QVariantMap() : hits.first().toMap(); };
    connect(this, &SceneWindow::hovered, this, [this, first](int, const QVariantList& hits) {
        m_inspection = first(hits);
        emit inspectionChanged();
    });
    connect(this, &SceneWindow::clicked, this, [this](qreal x, qreal y, int button) {
        if (button == Qt::LeftButton)
            select(x, y);
    });
    connect(this, &SceneWindow::pickFinished, this, [this, first](int id, const QVariantList& hits) {
        if (id != m_selectRequest || !m_source)
            return;
        const QVariantMap hit = first(hits);
        m_source->setSelectedLabel(hit.value("labelId").toUInt());
        if (m_orientation != ThreeD && hit.contains("patientPosition"))
            m_source->setCrosshair(hit.value("patientPosition").value<QVector3D>());
        emit selected(hit);
    });
}

void SegmentationView::select(qreal x, qreal y)
{
    m_selectRequest = pickDetailed(x, y, 1);
}

void SegmentationView::setLabelVolume(LabelVolumeSource* source)
{
    if (source == m_source.data())
        return;
    if (m_source)
        disconnect(m_source, nullptr, this, nullptr);
    m_source = source;
    if (source) {
        connect(source, &LabelVolumeSource::sessionChanged, this, [this] { setSession(m_source->session()); });
        setSession(source->session());
    }
    update();
    emit labelVolumeChanged();
}

void SegmentationView::setOrientation(Orientation orientation)
{
    if (orientation == m_orientation)
        return;
    m_orientation = orientation;
    update();
    emit orientationChanged();
}

void SegmentationView::setPickPolicy(int policy)
{
    if (policy == m_policy)
        return;
    m_policy = std::clamp(policy, 0, int(SegmentationPickPolicy::AllRegions));
    emit pickPolicyChanged();
}

void SegmentationView::configureView(Entity& camera, std::uint32_t& layerMask) const
{
    layerMask = 1u;
    if (m_orientation == ThreeD || !m_source || !m_source->mprViews())
        return;
    const MprView& view = m_source->mprViews()->view(static_cast<MprAxis>(m_orientation));
    camera = view.camera;
    layerMask = view.layerMask;
}

void SegmentationView::configurePick(PickQuery& query) const
{
    query.segmentation.policy = static_cast<SegmentationPickPolicy>(m_policy);
    query.segmentation.annotateVolumeHits = true;
}

void SegmentationView::mouseMoveEvent(QMouseEvent* event)
{
    if (m_orientation == ThreeD)
        SceneWindow::mouseMoveEvent(event);
    else
        event->accept(); // a plane does not orbit
}

void SegmentationView::wheelEvent(QWheelEvent* event)
{
    if (m_orientation == ThreeD) {
        SceneWindow::wheelEvent(event);
        return;
    }
    m_wheel += event->angleDelta().y() / 120.0; // touchpads deliver fractions of a step
    const int steps = static_cast<int>(m_wheel);
    m_wheel -= steps;
    if (m_source)
        m_source->scroll(static_cast<int>(m_orientation), steps);
    event->accept();
}

} // namespace mvx::qtquick
