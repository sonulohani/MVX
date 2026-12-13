// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include "StreamingController.hpp"

#include <algorithm>
#include <cmath>

#include <QThread>

#include <mvx/imaging/NrrdIo.hpp>
#include <mvx/qtquick/OrbitCameraController.hpp>
#include <mvx/volume/StreamingVolumeRenderer.hpp>

using namespace mvx;

namespace {

// ---- a CT-like phantom defined by a function: it is evaluated per brick and never stored ------------------

double sq(double v) { return v * v; }

/// Hounsfield units at a position in mm from the centre of the body. The detail is deliberately fine (a
/// 2.5 mm trabecular pattern in the spine, a 7 mm texture in the lungs) so that zooming in shows resolution
/// that coarse bricks do not have.
double phantomHu(double x, double y, double z)
{
    if (sq(x / 150.0) + sq(y / 95.0) + sq(z / 190.0) > 1.0)
        return -1000.0; // air
    double hu = 40.0;   // soft tissue

    for (const double side : {-1.0, 1.0}) { // lungs
        if (sq((x - side * 58.0) / 48.0) + sq((y + 5.0) / 58.0) + sq((z - 45.0) / 95.0) < 1.0)
            hu = -780.0 + 70.0 * std::sin(x * 0.9) * std::sin(y * 0.9) * std::sin(z * 0.9);
    }

    const double q = sq(x / 130.0) + sq(y / 82.0); // ribs: bands around the chest
    if (std::abs(z) < 125.0 && std::abs(std::fmod(std::abs(z) + 14.0, 28.0) - 14.0) < 4.0 &&
        std::abs(std::sqrt(q) - 1.0) < 0.05)
        hu = 620.0;

    if (std::hypot(x, y - 55.0) < 14.0) { // spine with discs
        hu = std::fmod(std::abs(z), 32.0) < 5.0 ? 90.0
                                                  : 350.0 + 250.0 * (0.5 + 0.5 * std::sin(x * 2.5) * std::sin(z * 2.5));
    }

    if (std::hypot(x + 18.0, y - 30.0) < 9.0) // aorta
        hu = 190.0;
    if (std::abs(z) < 150.0 && std::hypot(x - 30.0 * std::cos(z / 25.0), y + 25.0) < 4.5) // a winding vessel
        hu = 260.0;
    return hu;
}

std::shared_ptr<IBrickSource> makePhantom(int dim, double spacing)
{
    BrickedVolumeInfo info;
    info.geometry.dims = {dim, dim, dim};
    info.geometry.spacing = {spacing, spacing, spacing};
    const double o = -(dim - 1) * 0.5 * spacing;
    info.geometry.origin = {o, o, o};
    info.type = VoxelType::Int16;
    info.minValue = -1000;
    info.maxValue = 1000;
    info.brickSize = 64;
    const double centre = (dim - 1) * 0.5;
    auto src = FunctionBrickSource::create(info, [centre, spacing](double i, double j, double k) {
        return phantomHu((i - centre) * spacing, (j - centre) * spacing, (k - centre) * spacing);
    });
    return src ? std::shared_ptr<IBrickSource>(src.value()) : nullptr;
}

// ---- looks: a window in HU and colour/opacity points in HU ----------------------------------------------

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
        // Everything below 150 HU is fully transparent, so whole bricks of tissue and air are never loaded.
        {"Skeleton only",
         {1800, 150},
         {{-750, {0, 0, 0, 0}},
          {150, {0, 0, 0, 0}},
          {250, {0.9f, 0.6f, 0.45f, 0.3f}},
          {438, {1, 0.95f, 0.85f, 0.6f}},
          {1050, {1, 1, 1, 1}}}},
        {"Bone with tissue haze",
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

QString sizeText(double bytes)
{
    const char* unit[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    int u = 0;
    while (bytes >= 1024.0 && u < 4) {
        bytes /= 1024.0;
        ++u;
    }
    return QStringLiteral("%1 %2").arg(bytes, 0, 'f', bytes < 10 && u > 0 ? 2 : 1).arg(QLatin1String(unit[u]));
}

} // namespace

StreamingController::StreamingController(QObject* parent)
    : QObject(parent), m_library(std::make_shared<BrickedVolumeLibrary>()), m_control(std::make_shared<StreamingControl>())
{
    m_timer.setInterval(150);
    connect(&m_timer, &QTimer::timeout, this, &StreamingController::pollStats);
    m_timer.start();
    pollStats(); // fills the defaults so QML never sees undefined
    applySettings();
}

StreamingController::~StreamingController()
{
    if (m_thread)
        m_thread->wait();
}

QStringList StreamingController::datasetNames() const
{
    return {QStringLiteral("Synthetic CT 4096³ (128 GiB, generated on demand)"),
            QStringLiteral("Synthetic CT 1024³ (2 GiB, generated on demand)"), QStringLiteral("NRRD file")};
}

QStringList StreamingController::presetNames() const
{
    QStringList names;
    for (const Look& l : looks())
        names << QString::fromUtf8(l.name);
    return names;
}

void StreamingController::setSession(qtquick::Session* session)
{
    if (session == m_session)
        return;
    m_session = session;
    m_populated = false;
    if (session) {
        // Every SceneWindow builds its own engine from this recipe on its render thread; the brick library and
        // the control object are shared, each engine streams its own cache.
        auto library = m_library;
        auto control = m_control;
        session->setEngineSetup([library, control](EngineBuilder& builder) {
            builder.addExtractor<StreamedVolumeComponent, StreamedVolumeItem>(streamedVolumeExtractor())
                .addRenderer(std::make_unique<StreamingVolumeRenderer>(library, control));
        });
        if (m_source)
            populate();
        else if (!m_loading)
            startDataset();
    }
    emit sessionChanged();
}

void StreamingController::setDataset(int dataset)
{
    dataset = std::clamp(dataset, 0, 2);
    if (dataset == m_dataset && m_source)
        return;
    m_dataset = dataset;
    emit datasetChanged();
    if (m_session)
        startDataset();
}

void StreamingController::setNrrdPath(const QString& path)
{
    if (path == m_nrrdPath)
        return;
    m_nrrdPath = path;
    if (!path.isEmpty())
        m_dataset = 2;
    emit datasetChanged();
    if (m_dataset == 2 && m_session)
        startDataset();
}

void StreamingController::startDataset()
{
    const quint64 token = ++m_token;
    m_error.clear();
    m_loading = true;
    emit stateChanged();

    if (m_dataset == 2) {
        if (m_nrrdPath.isEmpty()) {
            m_loading = false;
            m_error = QStringLiteral("Start the program with the path of an NRRD file to stream it.");
            emit stateChanged();
            return;
        }
        struct Pending {
            std::shared_ptr<IBrickSource> source;
            QString error;
        };
        auto pending = std::make_shared<Pending>();
        const std::string path = m_nrrdPath.toUtf8().toStdString();
        QThread* thread = QThread::create([pending, path] {
            auto volume = loadNrrd(path);
            if (!volume) {
                pending->error = QString::fromStdString(volume.error().message);
                return;
            }
            auto source = ImageVolumeBrickSource::create(volume.value(), 64);
            if (source)
                pending->source = source.value();
            else
                pending->error = QString::fromStdString(source.error().message);
        });
        connect(thread, &QThread::finished, this, [this, pending, token] {
            if (token == m_token)
                sourceReady(pending->source, pending->error);
        });
        connect(thread, &QThread::finished, thread, &QObject::deleteLater);
        m_thread = thread;
        thread->start();
        return;
    }
    // The generated phantoms are ready at once: nothing is computed until a brick is asked for.
    auto source = m_dataset == 0 ? makePhantom(4096, 0.1) : makePhantom(1024, 0.4);
    sourceReady(source, source ? QString() : QStringLiteral("could not create the phantom"));
}

void StreamingController::sourceReady(std::shared_ptr<IBrickSource> source, const QString& error)
{
    m_loading = false;
    m_error = error;
    if (!source) {
        emit stateChanged();
        return;
    }
    m_source = std::move(source);
    if (m_handle.isValid())
        (void)m_library->update(m_handle, m_source);
    else if (auto h = m_library->add(m_source))
        m_handle = h.value();

    const BrickedVolumeInfo& info = m_source->info();
    const auto& g = info.geometry;
    m_info = QStringLiteral("%1 × %2 × %3 voxels of %4 mm, %5 at full resolution")
                 .arg(g.dims[0]).arg(g.dims[1]).arg(g.dims[2]).arg(g.spacing.x, 0, 'g', 3)
                 .arg(sizeText(static_cast<double>(info.fullBytes())));
    emit stateChanged();
    populate();
}

void StreamingController::populate()
{
    if (!m_session || !m_source)
        return;
    Scene& scene = m_session->scene();
    if (!m_populated) {
        m_entity = scene.createEntity("Streamed volume");
        StreamedVolumeComponent vc;
        vc.volume = m_handle;
        scene.addComponent<StreamedVolumeComponent>(m_entity, vc);
        m_populated = true;
    }
    applySettings();
    applyLook();
    resetCamera();
}

void StreamingController::resetCamera()
{
    if (!m_session || !m_source)
        return;
    const VolumeGeometry& g = m_source->info().geometry;
    const Vec3 c = g.centerPatient();
    const double diagonal = length(g.extentMm());
    CameraComponent cam = m_session->cameraComponent();
    cam.nearPlane = std::max(diagonal * 0.001, 0.5);
    cam.farPlane = diagonal * 6.0;
    m_session->setCameraComponent(cam);
    auto* orbit = m_session->orbit();
    orbit->setAzimuth(-90.0); // from the front of the patient (anterior is -Y in LPS)
    orbit->setElevation(8.0);
    orbit->frame(QVector3D(float(c.x), float(c.y), float(c.z)), diagonal * 0.38);
}

void StreamingController::applySettings()
{
    StreamingSettings s = m_control->settings();
    s.cacheBytes = static_cast<std::int64_t>(m_cacheMb * 1024.0 * 1024.0);
    s.lodBias = m_lodBias;
    s.uploadsPerFrame = m_uploads;
    s.loaderThreads = std::max(QThread::idealThreadCount() - 2, 2);
    m_control->setSettings(s);
    if (m_session)
        m_session->notifyChanged(); // render again so the renderer notices
}

void StreamingController::applyLook()
{
    if (!m_session || !m_source || !m_populated)
        return;
    const BrickedVolumeInfo& info = m_source->info();
    const bool ct = info.minValue < -500 && info.maxValue > 500;
    const Look& look = looks()[static_cast<std::size_t>(std::clamp(m_preset, 0, int(looks().size()) - 1))];
    m_session->scene().patchComponent<StreamedVolumeComponent>(m_entity, [&](StreamedVolumeComponent& vc) {
        vc.volume = m_handle;
        if (!ct) { // not Hounsfield units: show the data's own range with a plain ramp
            vc.mode = m_mode == Mip ? VolumeRenderMode::Mip : VolumeRenderMode::Dvr;
            vc.window = WindowLevel::fromRange(info.minValue, info.maxValue);
            vc.transferFunction = m_mode == Mip ? TransferFunction::opaqueGrayscale() : TransferFunction::grayscale();
            vc.shaded = false;
        } else if (m_mode == Mip) {
            vc.mode = VolumeRenderMode::Mip;
            vc.window = WindowLevel::bone();
            vc.transferFunction = TransferFunction::opaqueGrayscale();
            vc.shaded = false;
        } else {
            vc.mode = VolumeRenderMode::Dvr;
            vc.window = look.window;
            vc.transferFunction = transferFor(look);
            vc.shaded = m_shaded;
            // The presets give opacity per voxel for ~1 mm voxels; keep the absorption per millimetre.
            const Vec3 sp = info.geometry.spacing;
            vc.opacityScale = static_cast<float>(std::min({sp.x, sp.y, sp.z, 1.0}));
        }
    });
    m_session->notifyChanged();
}

void StreamingController::setCacheMegabytes(double mb)
{
    mb = std::clamp(mb, 8.0, 4096.0);
    if (mb == m_cacheMb)
        return;
    m_cacheMb = mb;
    applySettings();
    emit settingsChanged();
}

void StreamingController::setLodBias(double bias)
{
    bias = std::clamp(bias, 0.25, 16.0);
    if (bias == m_lodBias)
        return;
    m_lodBias = bias;
    applySettings();
    emit settingsChanged();
}

void StreamingController::setUploadsPerFrame(int n)
{
    n = std::clamp(n, 1, 64);
    if (n == m_uploads)
        return;
    m_uploads = n;
    applySettings();
    emit settingsChanged();
}

void StreamingController::setRenderMode(int mode)
{
    if (mode == m_mode)
        return;
    m_mode = mode;
    applyLook();
    emit lookChanged();
}

void StreamingController::setPreset(int preset)
{
    if (preset == m_preset)
        return;
    m_preset = preset;
    applyLook();
    emit lookChanged();
}

void StreamingController::setShaded(bool shaded)
{
    if (shaded == m_shaded)
        return;
    m_shaded = shaded;
    applyLook();
    emit lookChanged();
}

void StreamingController::pollStats()
{
    const StreamingStats s = m_control->stats();
    QVariantMap m;
    for (const char* key : {"fullSize", "cacheSize", "perLevel"})
        m[QLatin1String(key)] = QString();
    for (const char* key : {"levels", "brickSize", "slotsUsed", "slotCount", "wanted", "wantedResident", "skipped",
                            "pending", "loaded", "evictions", "failures", "cacheShare"})
        m[QLatin1String(key)] = 0;
    m[QStringLiteral("uploaded")] = QString();
    m[QStringLiteral("effectiveLod")] = 1.0;
    m[QStringLiteral("settled")] = false;
    m[QStringLiteral("active")] = s.active;
    if (s.active) {
        const StreamerStats& st = s.streamer;
        QString levels;
        for (std::size_t l = 0; l < st.residentPerLevel.size(); ++l)
            if (st.residentPerLevel[l] > 0)
                levels += QStringLiteral("%1L%2: %3").arg(levels.isEmpty() ? QString() : QStringLiteral("   ")).arg(l).arg(st.residentPerLevel[l]);
        m[QStringLiteral("levels")] = s.levels;
        m[QStringLiteral("brickSize")] = s.brickSize;
        m[QStringLiteral("fullSize")] = sizeText(static_cast<double>(s.fullBytes));
        m[QStringLiteral("cacheSize")] = sizeText(static_cast<double>(s.cacheBytes));
        m[QStringLiteral("cacheShare")] =
            s.fullBytes > 0 ? 100.0 * static_cast<double>(s.cacheBytes) / static_cast<double>(s.fullBytes) : 0.0;
        m[QStringLiteral("slotsUsed")] = st.slotsUsed;
        m[QStringLiteral("slotCount")] = st.slotCount;
        m[QStringLiteral("wanted")] = st.leaves;
        m[QStringLiteral("wantedResident")] = st.leavesResident;
        m[QStringLiteral("skipped")] = st.emptyLeaves;
        m[QStringLiteral("pending")] = st.pendingLoads;
        m[QStringLiteral("loaded")] = static_cast<qulonglong>(st.bricksLoaded);
        m[QStringLiteral("uploaded")] = sizeText(static_cast<double>(st.bytesUploaded));
        m[QStringLiteral("evictions")] = static_cast<qulonglong>(st.evictions);
        m[QStringLiteral("failures")] = static_cast<qulonglong>(st.loadFailures);
        m[QStringLiteral("effectiveLod")] = st.effectiveLodBias;
        m[QStringLiteral("perLevel")] = levels;
        m[QStringLiteral("settled")] = st.settled;
    }
    if (m != m_stats) {
        m_stats = m;
        emit statsChanged();
    }
}
