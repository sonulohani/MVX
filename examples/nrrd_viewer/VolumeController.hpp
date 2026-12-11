// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <array>
#include <memory>

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <mvx/imaging/ImageVolume.hpp>
#include <mvx/imaging/VolumeLibrary.hpp>
#include <mvx/qtquick/Session.hpp>
#include <mvx/volume/VolumeComponent.hpp>

/// Application-side glue of the NRRD viewer: loads a volume on a worker thread and shows it in four
/// sessions, a 3D view (direct volume rendering or MIP) and the axial, coronal and sagittal slices
/// with a shared crosshair. QML moves the slices with `setSliceIndex` and changes the window and the
/// 3D look through the properties.
class VolumeController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QUrl source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY stateChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(QString info READ info NOTIFY stateChanged)

    Q_PROPERTY(mvx::qtquick::Session* volumeSession READ volumeSession WRITE setVolumeSession NOTIFY sessionsChanged)
    Q_PROPERTY(mvx::qtquick::Session* axialSession READ axialSession WRITE setAxialSession NOTIFY sessionsChanged)
    Q_PROPERTY(mvx::qtquick::Session* coronalSession READ coronalSession WRITE setCoronalSession NOTIFY sessionsChanged)
    Q_PROPERTY(mvx::qtquick::Session* sagittalSession READ sagittalSession WRITE setSagittalSession NOTIFY sessionsChanged)

    Q_PROPERTY(int axialIndex READ axialIndex NOTIFY slicesChanged)
    Q_PROPERTY(int coronalIndex READ coronalIndex NOTIFY slicesChanged)
    Q_PROPERTY(int sagittalIndex READ sagittalIndex NOTIFY slicesChanged)
    Q_PROPERTY(int axialCount READ axialCount NOTIFY stateChanged)
    Q_PROPERTY(int coronalCount READ coronalCount NOTIFY stateChanged)
    Q_PROPERTY(int sagittalCount READ sagittalCount NOTIFY stateChanged)

    Q_PROPERTY(double minValue READ minValue NOTIFY stateChanged)
    Q_PROPERTY(double maxValue READ maxValue NOTIFY stateChanged)
    Q_PROPERTY(double windowWidth READ windowWidth WRITE setWindowWidth NOTIFY windowChanged)
    Q_PROPERTY(double windowLevel READ windowLevel WRITE setWindowLevel NOTIFY windowChanged)
    Q_PROPERTY(int renderMode READ renderMode WRITE setRenderMode NOTIFY lookChanged)
    Q_PROPERTY(int preset READ preset WRITE setPreset NOTIFY lookChanged)
    Q_PROPERTY(bool shaded READ shaded WRITE setShaded NOTIFY lookChanged)
    Q_PROPERTY(bool crosshair READ crosshair WRITE setCrosshair NOTIFY lookChanged)
    Q_PROPERTY(QStringList presetNames READ presetNames CONSTANT)
public:
    enum RenderMode { Dvr = 0, Mip = 1 };
    Q_ENUM(RenderMode)
    enum Plane { Axial = 0, Coronal = 1, Sagittal = 2 };
    Q_ENUM(Plane)

    explicit VolumeController(QObject* parent = nullptr);
    ~VolumeController() override;

    [[nodiscard]] QUrl source() const { return m_source; }
    void setSource(const QUrl& url);
    [[nodiscard]] bool loading() const { return m_loading; }
    [[nodiscard]] bool loaded() const { return m_volume != nullptr; }
    [[nodiscard]] QString error() const { return m_error; }
    [[nodiscard]] QString info() const { return m_info; }

    [[nodiscard]] mvx::qtquick::Session* volumeSession() const { return m_sessions[3]; }
    [[nodiscard]] mvx::qtquick::Session* axialSession() const { return m_sessions[0]; }
    [[nodiscard]] mvx::qtquick::Session* coronalSession() const { return m_sessions[1]; }
    [[nodiscard]] mvx::qtquick::Session* sagittalSession() const { return m_sessions[2]; }
    void setVolumeSession(mvx::qtquick::Session* s) { setSession(3, s); }
    void setAxialSession(mvx::qtquick::Session* s) { setSession(0, s); }
    void setCoronalSession(mvx::qtquick::Session* s) { setSession(1, s); }
    void setSagittalSession(mvx::qtquick::Session* s) { setSession(2, s); }

    [[nodiscard]] int axialIndex() const { return m_planes[0].slider; }
    [[nodiscard]] int coronalIndex() const { return m_planes[1].slider; }
    [[nodiscard]] int sagittalIndex() const { return m_planes[2].slider; }
    [[nodiscard]] int axialCount() const { return m_planes[0].count; }
    [[nodiscard]] int coronalCount() const { return m_planes[1].count; }
    [[nodiscard]] int sagittalCount() const { return m_planes[2].count; }

    [[nodiscard]] double minValue() const { return m_volume ? m_volume->minValue() : 0.0; }
    [[nodiscard]] double maxValue() const { return m_volume ? m_volume->maxValue() : 1.0; }
    [[nodiscard]] double windowWidth() const { return m_window.window; }
    void setWindowWidth(double width);
    [[nodiscard]] double windowLevel() const { return m_window.level; }
    void setWindowLevel(double level);
    [[nodiscard]] int renderMode() const { return m_mode; }
    void setRenderMode(int mode);
    [[nodiscard]] int preset() const { return m_preset; }
    void setPreset(int preset);
    [[nodiscard]] bool shaded() const { return m_shaded; }
    void setShaded(bool shaded);
    [[nodiscard]] bool crosshair() const { return m_crosshair; }
    void setCrosshair(bool visible);
    [[nodiscard]] QStringList presetNames() const;

    /// Moves one slice view. `slider` runs from 0 to count-1 towards superior (axial), anterior (coronal) and
    /// the patient's left (sagittal), whatever the order of the voxels in the file.
    Q_INVOKABLE void setSliceIndex(int plane, int slider);
    /// The slice views fit the whole slice into `width` x `height` pixels.
    Q_INVOKABLE void setViewport(int plane, double width, double height);
    /// Back to the default 3D camera, the centred crosshair and the default window.
    Q_INVOKABLE void reset();
    Q_INVOKABLE void frame3d();

signals:
    void sourceChanged();
    void stateChanged();
    void sessionsChanged();
    void slicesChanged();
    void windowChanged();
    void lookChanged();

private:
    struct PlaneState {
        int voxelAxis = 0;      ///< voxel axis (0 = i, 1 = j, 2 = k) the slices of this plane step along
        bool reversed = false;  ///< slider increases against the voxel index
        int count = 1;
        int slider = 0;
        mvx::Entity slice, lines;
        double aspect = 1.0;
    };

    void setSession(int which, mvx::qtquick::Session* session);
    void startLoading();
    void volumeLoaded(std::shared_ptr<const mvx::ImageVolume> volume, const QString& error);
    void populate();
    void updateGeometryState();
    void applySlices();
    void applyLook();
    void applyCamera(int plane);
    [[nodiscard]] int voxelIndex(const PlaneState& p) const;
    [[nodiscard]] mvx::Vec3 crosshairPatient() const;
    [[nodiscard]] mvx::Vec3 planeNormal(int plane) const;

    QUrl m_source;
    bool m_loading = false;
    QString m_error, m_info;
    quint64 m_loadToken = 0;
    QPointer<QThread> m_thread;

    std::shared_ptr<mvx::VolumeLibrary> m_library;
    std::shared_ptr<const mvx::ImageVolume> m_volume;
    mvx::VolumeHandle m_handle;

    std::array<QPointer<mvx::qtquick::Session>, 4> m_sessions; ///< axial, coronal, sagittal, 3D
    std::array<PlaneState, 3> m_planes;
    mvx::Entity m_volumeEntity;
    bool m_populated[4] = {false, false, false, false};

    mvx::WindowLevel m_window = mvx::WindowLevel::softTissue();
    int m_mode = Dvr;
    int m_preset = 0;
    bool m_shaded = true;
    bool m_crosshair = true;
};
