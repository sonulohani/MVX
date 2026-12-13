// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <memory>

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>

#include <mvx/imaging/BrickedVolume.hpp>
#include <mvx/qtquick/Session.hpp>
#include <mvx/volume/StreamedVolume.hpp>

class QThread;

/// Application-side glue of the streaming viewer. It owns the brick source library and the StreamingControl
/// the renderer reports into, puts one streamed volume into a session and exposes the knobs (GPU cache size,
/// level of detail, look) and the live streaming statistics to QML.
///
/// Datasets: two synthetic CT phantoms that are generated brick by brick and never exist in memory (the
/// 4096^3 one would take 128 GiB), and an NRRD file, which is loaded into host memory and streamed from there.
class StreamingController : public QObject {
    Q_OBJECT
    Q_PROPERTY(mvx::qtquick::Session* session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(QStringList datasetNames READ datasetNames CONSTANT)
    Q_PROPERTY(int dataset READ dataset WRITE setDataset NOTIFY datasetChanged)
    Q_PROPERTY(QString nrrdPath READ nrrdPath WRITE setNrrdPath NOTIFY datasetChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(QString info READ info NOTIFY stateChanged)

    Q_PROPERTY(double cacheMegabytes READ cacheMegabytes WRITE setCacheMegabytes NOTIFY settingsChanged)
    Q_PROPERTY(double lodBias READ lodBias WRITE setLodBias NOTIFY settingsChanged)
    Q_PROPERTY(int uploadsPerFrame READ uploadsPerFrame WRITE setUploadsPerFrame NOTIFY settingsChanged)
    Q_PROPERTY(int renderMode READ renderMode WRITE setRenderMode NOTIFY lookChanged)
    Q_PROPERTY(int preset READ preset WRITE setPreset NOTIFY lookChanged)
    Q_PROPERTY(bool shaded READ shaded WRITE setShaded NOTIFY lookChanged)
    Q_PROPERTY(QStringList presetNames READ presetNames CONSTANT)
    Q_PROPERTY(QVariantMap stats READ stats NOTIFY statsChanged)
public:
    enum RenderMode { Dvr = 0, Mip = 1 };
    Q_ENUM(RenderMode)

    explicit StreamingController(QObject* parent = nullptr);
    ~StreamingController() override;

    [[nodiscard]] mvx::qtquick::Session* session() const { return m_session; }
    void setSession(mvx::qtquick::Session* session);
    [[nodiscard]] QStringList datasetNames() const;
    [[nodiscard]] int dataset() const { return m_dataset; }
    void setDataset(int dataset);
    [[nodiscard]] QString nrrdPath() const { return m_nrrdPath; }
    void setNrrdPath(const QString& path);
    [[nodiscard]] bool loading() const { return m_loading; }
    [[nodiscard]] QString error() const { return m_error; }
    [[nodiscard]] QString info() const { return m_info; }

    [[nodiscard]] double cacheMegabytes() const { return m_cacheMb; }
    void setCacheMegabytes(double mb);
    [[nodiscard]] double lodBias() const { return m_lodBias; }
    void setLodBias(double bias);
    [[nodiscard]] int uploadsPerFrame() const { return m_uploads; }
    void setUploadsPerFrame(int n);
    [[nodiscard]] int renderMode() const { return m_mode; }
    void setRenderMode(int mode);
    [[nodiscard]] int preset() const { return m_preset; }
    void setPreset(int preset);
    [[nodiscard]] bool shaded() const { return m_shaded; }
    void setShaded(bool shaded);
    [[nodiscard]] QStringList presetNames() const;
    [[nodiscard]] QVariantMap stats() const { return m_stats; }

    Q_INVOKABLE void resetCamera();

signals:
    void sessionChanged();
    void datasetChanged();
    void stateChanged();
    void settingsChanged();
    void lookChanged();
    void statsChanged();

private:
    void startDataset();
    void sourceReady(std::shared_ptr<mvx::IBrickSource> source, const QString& error);
    void applySettings();
    void applyLook();
    void populate();
    void pollStats();

    QPointer<mvx::qtquick::Session> m_session;
    std::shared_ptr<mvx::BrickedVolumeLibrary> m_library;
    std::shared_ptr<mvx::StreamingControl> m_control;
    std::shared_ptr<mvx::IBrickSource> m_source;
    mvx::BrickedVolumeHandle m_handle;
    mvx::Entity m_entity;
    bool m_populated = false;

    int m_dataset = 0;
    QString m_nrrdPath;
    bool m_loading = false;
    QString m_error, m_info;
    quint64 m_token = 0;
    QPointer<QThread> m_thread;

    double m_cacheMb = 64.0;
    double m_lodBias = 1.0;
    int m_uploads = 8;
    int m_mode = Dvr;
    int m_preset = 0;
    bool m_shaded = true;

    QTimer m_timer;
    QVariantMap m_stats;
};
