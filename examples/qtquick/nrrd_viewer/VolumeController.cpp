// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include "VolumeController.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

#include <QThread>

#include "VolumeFile.hpp"
#include <mvx/qtquick/OrbitCameraController.hpp>
#include <mvx/volume/LineOverlay.hpp>
#include <mvx/volume/VolumeItem.hpp>
#include <mvx/volume/VolumeRenderer.hpp>

using namespace mvx;

namespace {

struct Anatomy {
    Vec3 left, anterior, superior;
};
Anatomy anatomyOf(PatientFrame f)
{
    return f == PatientFrame::LPS ? Anatomy{{1, 0, 0}, {0, -1, 0}, {0, 0, 1}}
                                  : Anatomy{{-1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
}

// DVR looks: a window in physical units and colour/opacity points given as values in the same units.
struct Look {
    const char* name;
    WindowLevel window;
    struct Stop {
        double value;
        Vec4f color;
    };
    std::vector<Stop> stops;
};

const std::vector<Look>& looks()
{
    static const std::vector<Look> all = {
        {"Bone (CT)",
         {1800, 150},
         {{-750, {0, 0, 0, 0}},
          {-66, {0.5f, 0.3f, 0.2f, 0.0f}},
          {114, {0.9f, 0.6f, 0.45f, 0.02f}},
          {366, {0.9f, 0.6f, 0.45f, 0.02f}},
          {438, {1, 0.95f, 0.85f, 0.5f}},
          {1050, {1, 1, 1, 1}}}},
        {"Soft tissue (CT)",
         {600, 100},
         {{-200, {0, 0, 0, 0}},
          {-80, {0.8f, 0.6f, 0.4f, 0.0f}},
          {-30, {0.9f, 0.75f, 0.45f, 0.01f}},
          {20, {0.8f, 0.4f, 0.35f, 0.02f}},
          {70, {0.9f, 0.5f, 0.45f, 0.04f}},
          {150, {1, 0.85f, 0.75f, 0.12f}},
          {400, {1, 1, 1, 0.3f}}}},
        {"Lung (CT)",
         {1200, -600},
         {{-1200, {0, 0, 0, 0}},
          {-950, {0.2f, 0.3f, 0.6f, 0.0f}},
          {-850, {0.45f, 0.6f, 0.95f, 0.01f}},
          {-600, {0.8f, 0.9f, 1, 0.02f}},
          {-300, {1, 1, 1, 0.06f}},
          {0, {1, 1, 1, 0.2f}}}},
    };
    return all;
}

TransferFunction transferFor(const Look& look)
{
    std::vector<TransferFunctionPoint> points;
    double last = -1.0;
    for (const auto& s : look.stops) {
        const double pos = std::clamp((s.value - look.window.low()) / look.window.window, 0.0, 1.0);
        if (pos > last) {
            points.push_back({pos, s.color});
            last = pos;
        }
    }
    return TransferFunction(std::move(points));
}

Vec4f planeColor(int plane)
{
    constexpr Vec4f colors[3] = {{0.2f, 0.45f, 1.0f, 0.9f}, {0.2f, 0.9f, 0.3f, 0.9f}, {1.0f, 0.25f, 0.2f, 0.9f}};
    return colors[plane];
}

double projectedExtent(const VolumeGeometry& g, const Vec3& axis)
{
    const Vec3 e = g.extentMm();
    const double ext[3] = {e.x, e.y, e.z};
    double sum = 0;
    for (std::size_t k = 0; k < 3; ++k)
        sum += std::abs(dot(g.direction[k], axis)) * ext[k];
    return sum;
}

const char* voxelTypeName(VoxelType t)
{
    switch (t) {
    case VoxelType::UInt8: return "uint8";
    case VoxelType::Int16: return "int16";
    case VoxelType::UInt16: return "uint16";
    case VoxelType::Float32: return "float32";
    }
    return "?";
}

} // namespace

VolumeController::VolumeController(QObject* parent) : QObject(parent), m_library(std::make_shared<VolumeLibrary>()) {}

VolumeController::~VolumeController()
{
    if (m_thread)
        m_thread->wait();
}

QStringList VolumeController::presetNames() const
{
    QStringList names;
    for (const Look& l : looks())
        names << QString::fromUtf8(l.name);
    return names;
}

void VolumeController::setSession(int which, qtquick::Session* session)
{
    auto& slot = m_sessions[static_cast<std::size_t>(which)];
    if (slot == session)
        return;
    slot = session;
    m_populated[which] = false;
    if (session) {
        // Every SceneWindow builds its own engine from this recipe on its render thread; the volume library is
        // shared, each engine uploads its own texture.
        auto library = m_library;
        session->setEngineSetup([library](EngineBuilder& builder) {
            builder.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor())
                .addExtractor<LineOverlayComponent, LineOverlayItem>(lineOverlayExtractor())
                .addRenderer(std::make_unique<VolumeRenderer>(library))
                .addRenderer(std::make_unique<LineOverlayRenderer>());
        });
        if (m_volume)
            populate();
    }
    emit sessionsChanged();
}

void VolumeController::setSource(const QUrl& url)
{
    if (url == m_source)
        return;
    m_source = url;
    emit sourceChanged();
    startLoading();
}

void VolumeController::startLoading()
{
    const std::uint64_t token = ++m_loadToken;
    m_error.clear();
    if (m_source.isEmpty()) {
        m_loading = false;
        emit stateChanged();
        return;
    }
    m_loading = true;
    emit stateChanged();

    struct Pending {
        std::optional<Result<mvx::examples::LoadedVolume>> result;
    };
    auto pending = std::make_shared<Pending>();
    const std::string path = (m_source.isLocalFile() ? m_source.toLocalFile() : m_source.toString()).toUtf8().toStdString();
    QThread* thread = QThread::create([pending, path] { pending->result.emplace(mvx::examples::loadVolumeFile(path)); });
    connect(thread, &QThread::finished, this, [this, pending, token] {
        if (token != m_loadToken)
            return; // superseded by a newer request
        if (pending->result && pending->result->ok())
            volumeLoaded(pending->result->value().volume, {});
        else
            volumeLoaded(nullptr, pending->result ? QString::fromStdString(pending->result->error().message)
                                                  : QStringLiteral("loading failed"));
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    m_thread = thread;
    thread->start();
}

void VolumeController::volumeLoaded(std::shared_ptr<const ImageVolume> volume, const QString& error)
{
    m_loading = false;
    m_error = error;
    if (!volume) {
        emit stateChanged();
        return;
    }
    m_volume = std::move(volume);
    if (m_handle.isValid()) {
        (void)m_library->update(m_handle, m_volume);
    } else if (auto h = m_library->add(m_volume)) {
        m_handle = h.value();
    }

    const VolumeGeometry& g = m_volume->geometry();
    const Vec3 sp = g.spacing;
    m_info = QStringLiteral("%1 x %2 x %3 voxels, %4 x %5 x %6 mm, %7, %8 .. %9")
                 .arg(g.dims[0]).arg(g.dims[1]).arg(g.dims[2])
                 .arg(sp.x, 0, 'g', 4).arg(sp.y, 0, 'g', 4).arg(sp.z, 0, 'g', 4)
                 .arg(voxelTypeName(m_volume->type()))
                 .arg(m_volume->minValue(), 0, 'g', 6).arg(m_volume->maxValue(), 0, 'g', 6);

    updateGeometryState();
    emit stateChanged(); // slice counts first, so the sliders' ranges are valid when their values arrive
    // A CT in Hounsfield units opens in the soft-tissue window, anything else in its full range.
    m_window = (m_volume->minValue() < -500 && m_volume->maxValue() > 500)
                   ? WindowLevel::softTissue()
                   : WindowLevel::fromRange(m_volume->minValue(), m_volume->maxValue());
    populate();
    emit stateChanged();
    emit windowChanged();
}

// Assigns the three anatomical planes to the voxel axes: the permutation whose axes best match
// superior / anterior / left (for the usual axis-aligned scans this is exact).
void VolumeController::updateGeometryState()
{
    const VolumeGeometry& g = m_volume->geometry();
    const Anatomy a = anatomyOf(g.frame);
    const Vec3 wanted[3] = {a.superior, a.anterior, a.left};
    std::array<int, 3> perm{0, 1, 2}, best = perm;
    double bestScore = -1;
    do {
        double score = 0;
        for (int p = 0; p < 3; ++p)
            score += std::abs(dot(g.direction[static_cast<std::size_t>(perm[static_cast<std::size_t>(p)])], wanted[p]));
        if (score > bestScore) {
            bestScore = score;
            best = perm;
        }
    } while (std::next_permutation(perm.begin(), perm.end()));

    for (int p = 0; p < 3; ++p) {
        PlaneState& s = m_planes[static_cast<std::size_t>(p)];
        s.voxelAxis = best[static_cast<std::size_t>(p)];
        s.reversed = dot(g.direction[static_cast<std::size_t>(s.voxelAxis)], wanted[p]) < 0;
        s.count = g.dims[static_cast<std::size_t>(s.voxelAxis)];
        s.slider = s.count / 2;
    }
}

int VolumeController::voxelIndex(const PlaneState& p) const
{
    return p.reversed ? p.count - 1 - p.slider : p.slider;
}

Vec3 VolumeController::crosshairPatient() const
{
    Vec3 idx{0, 0, 0};
    for (const PlaneState& p : m_planes)
        (p.voxelAxis == 0 ? idx.x : p.voxelAxis == 1 ? idx.y : idx.z) = voxelIndex(p);
    return m_volume->geometry().voxelToPatient(idx);
}

Vec3 VolumeController::planeNormal(int plane) const
{
    const PlaneState& p = m_planes[static_cast<std::size_t>(plane)];
    const Vec3 d = m_volume->geometry().direction[static_cast<std::size_t>(p.voxelAxis)];
    return p.reversed ? -d : d;
}

void VolumeController::populate()
{
    if (!m_volume)
        return;
    for (int i = 0; i < 4; ++i) {
        qtquick::Session* session = m_sessions[static_cast<std::size_t>(i)];
        if (!session || m_populated[i])
            continue;
        Scene& scene = session->scene();
        if (i == 3) {
            m_volumeEntity = scene.createEntity("Volume");
            VolumeComponent vc;
            vc.volume = m_handle;
            scene.addComponent<VolumeComponent>(m_volumeEntity, vc);
        } else {
            PlaneState& p = m_planes[static_cast<std::size_t>(i)];
            p.slice = scene.createEntity("Slice");
            VolumeComponent vc;
            vc.volume = m_handle;
            vc.mode = VolumeRenderMode::Slice;
            vc.transferFunction = TransferFunction::opaqueGrayscale();
            scene.addComponent<VolumeComponent>(p.slice, vc);
            p.lines = scene.createEntity("Crosshair");
            scene.addComponent<LineOverlayComponent>(p.lines, LineOverlayComponent{});
        }
        m_populated[i] = true;
        if (i == 3)
            frame3d();
        else
            applyCamera(i);
    }
    applySlices();
    applyLook();
}

void VolumeController::applyCamera(int plane)
{
    qtquick::Session* session = m_sessions[static_cast<std::size_t>(plane)];
    if (!session || !m_volume)
        return;
    const VolumeGeometry& g = m_volume->geometry();
    const Anatomy a = anatomyOf(g.frame);
    const Vec3 patientRight = -a.left;
    Vec3 right, up, forward;
    switch (plane) {
    case 0: right = a.left; up = a.anterior; forward = a.superior; break;           // axial, from the feet
    case 1: right = a.left; up = a.superior; forward = -a.anterior; break;          // coronal, from the front
    default: right = cross(patientRight, a.superior); up = a.superior; forward = patientRight; break; // sagittal
    }
    const double diagonal = length(g.extentMm());
    const Vec3 center = g.centerPatient();
    const double aspect = std::max(m_planes[static_cast<std::size_t>(plane)].aspect, 1e-3);

    CameraComponent cam;
    cam.projection = CameraComponent::Projection::Orthographic;
    cam.orthoHeight = std::max(projectedExtent(g, up), projectedExtent(g, right) / aspect) * 1.04;
    cam.nearPlane = 1.0;
    cam.farPlane = diagonal * 3.0 + 10.0;
    session->setCameraComponent(cam);
    if (const auto world = inverse(lookAt(center - forward * diagonal, center, up)))
        if (const auto t = decompose(*world))
            session->scene().setLocalTransform(session->camera(), *t);
    session->notifyChanged();
}

void VolumeController::frame3d()
{
    qtquick::Session* session = m_sessions[3];
    if (!session || !m_volume)
        return;
    const VolumeGeometry& g = m_volume->geometry();
    const Vec3 c = g.centerPatient();
    auto* orbit = session->orbit();
    // from the front of the patient: anterior is -Y in LPS and +Y in RAS
    orbit->setAzimuth(g.frame == PatientFrame::LPS ? -90.0 : 90.0);
    orbit->setElevation(8.0);
    orbit->frame(QVector3D(float(c.x), float(c.y), float(c.z)), length(g.extentMm()) * 0.35);
}

void VolumeController::applySlices()
{
    if (!m_volume)
        return;
    const double diagonal = length(m_volume->geometry().extentMm());
    const Vec3 c = crosshairPatient();
    std::array<Vec3, 3> normals{planeNormal(0), planeNormal(1), planeNormal(2)};
    for (int i = 0; i < 3; ++i) {
        qtquick::Session* session = m_sessions[static_cast<std::size_t>(i)];
        PlaneState& p = m_planes[static_cast<std::size_t>(i)];
        if (!session || !m_populated[i])
            continue;
        Scene& scene = session->scene();
        scene.patchComponent<VolumeComponent>(p.slice, [&](VolumeComponent& vc) {
            vc.slice = {c, normals[static_cast<std::size_t>(i)]};
            vc.window = m_window;
        });
        scene.patchComponent<LineOverlayComponent>(p.lines, [&](LineOverlayComponent& lines) {
            lines.segments.clear();
            lines.widthPixels = 1.5f;
            if (!m_crosshair)
                return;
            // the other two planes cut this one along a line through the crosshair
            for (int j = 0; j < 3; ++j) {
                if (j == i)
                    continue;
                const Vec3 dir = normalized(cross(normals[static_cast<std::size_t>(i)], normals[static_cast<std::size_t>(j)]));
                lines.segments.push_back({c - dir * diagonal, c + dir * diagonal, planeColor(j)});
            }
        });
        session->notifyChanged();
    }
    emit slicesChanged();
}

void VolumeController::applyLook()
{
    qtquick::Session* session = m_sessions[3];
    if (!session || !m_volume || !m_populated[3])
        return;
    const Look& look = looks()[static_cast<std::size_t>(std::clamp(m_preset, 0, int(looks().size()) - 1))];
    session->scene().patchComponent<VolumeComponent>(m_volumeEntity, [&](VolumeComponent& vc) {
        if (m_mode == Mip) {
            vc.mode = VolumeRenderMode::Mip;
            vc.window = m_window;
            vc.transferFunction = TransferFunction::opaqueGrayscale();
            vc.shaded = false;
        } else {
            vc.mode = VolumeRenderMode::Dvr;
            vc.window = look.window;
            vc.transferFunction = transferFor(look);
            vc.shaded = m_shaded;
        }
    });
    session->notifyChanged();
}

void VolumeController::setSliceIndex(int plane, int slider)
{
    if (plane < 0 || plane > 2 || !m_volume)
        return;
    PlaneState& p = m_planes[static_cast<std::size_t>(plane)];
    slider = std::clamp(slider, 0, p.count - 1);
    if (slider == p.slider)
        return;
    p.slider = slider;
    applySlices();
}

void VolumeController::setViewport(int plane, double width, double height)
{
    if (plane < 0 || plane > 2 || width < 1 || height < 1)
        return;
    m_planes[static_cast<std::size_t>(plane)].aspect = width / height;
    applyCamera(plane);
}

void VolumeController::reset()
{
    if (!m_volume)
        return;
    for (PlaneState& p : m_planes)
        p.slider = p.count / 2;
    m_window = (m_volume->minValue() < -500 && m_volume->maxValue() > 500)
                   ? WindowLevel::softTissue()
                   : WindowLevel::fromRange(m_volume->minValue(), m_volume->maxValue());
    applySlices();
    applyLook();
    frame3d();
    emit windowChanged();
}

void VolumeController::setWindowWidth(double width)
{
    width = std::max(width, 1.0);
    if (width == m_window.window)
        return;
    m_window.window = width;
    applySlices();
    applyLook();
    emit windowChanged();
}

void VolumeController::setWindowLevel(double level)
{
    if (level == m_window.level)
        return;
    m_window.level = level;
    applySlices();
    applyLook();
    emit windowChanged();
}

void VolumeController::setRenderMode(int mode)
{
    if (mode == m_mode)
        return;
    m_mode = mode;
    applyLook();
    emit lookChanged();
}

void VolumeController::setPreset(int preset)
{
    if (preset == m_preset)
        return;
    m_preset = preset;
    applyLook();
    emit lookChanged();
}

void VolumeController::setShaded(bool shaded)
{
    if (shaded == m_shaded)
        return;
    m_shaded = shaded;
    applyLook();
    emit lookChanged();
}

void VolumeController::setCrosshair(bool visible)
{
    if (visible == m_crosshair)
        return;
    m_crosshair = visible;
    applySlices();
    emit lookChanged();
}
