// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <QObject>
#include <QString>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QVector3D>

#include <memory>
#include <vector>

#include <mvx/geometry/TriangleMesh.hpp>
#include <mvx/qtquick/AnnotationViews.hpp>

#include "KneePlan.hpp"

/// The demo data of the example for QML: the landmarks of a right knee derived from the bone models, the resection
/// plane, a trajectory, probe samples and the registration-error heat map.
class KneeDemo : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool ready READ ready CONSTANT)
    Q_PROPERTY(QString error READ error CONSTANT)
    Q_PROPERTY(QUrl femurUrl READ femurUrl CONSTANT)
    Q_PROPERTY(QUrl tibiaUrl READ tibiaUrl CONSTANT)
    Q_PROPERTY(QUrl hipUrl READ hipUrl CONSTANT)
    Q_PROPERTY(QVector3D femoralHead READ femoralHead CONSTANT)
    Q_PROPERTY(QVector3D kneeCenter READ kneeCenter CONSTANT)
    Q_PROPERTY(QVector3D medialEpicondyle READ medialEpicondyle CONSTANT)
    Q_PROPERTY(QVector3D lateralEpicondyle READ lateralEpicondyle CONSTANT)
    Q_PROPERTY(QVector3D plateauCenter READ plateauCenter CONSTANT)
    Q_PROPERTY(QVector3D tibialEntry READ tibialEntry CONSTANT)
    Q_PROPERTY(QVector3D ankleCenter READ ankleCenter CONSTANT)
    Q_PROPERTY(QVector3D focus READ focus CONSTANT)            ///< a good orbit target (the joint)
    Q_PROPERTY(QVector3D legCenter READ legCenter CONSTANT)
    Q_PROPERTY(double legRadius READ legRadius CONSTANT)
    Q_PROPERTY(QVariantList trajectory READ trajectory CONSTANT)
    Q_PROPERTY(QString heatSummary READ heatSummary NOTIFY heatSummaryChanged)
public:
    explicit KneeDemo(const QString& directory, QObject* parent = nullptr);

    [[nodiscard]] bool ready() const noexcept { return m_ready; }
    [[nodiscard]] QString error() const { return m_error; }
    [[nodiscard]] QUrl femurUrl() const { return m_femur; }
    [[nodiscard]] QUrl tibiaUrl() const { return m_tibia; }
    [[nodiscard]] QUrl hipUrl() const { return m_hip; }
    [[nodiscard]] QVector3D femoralHead() const { return q(m_k.femoralHead); }
    [[nodiscard]] QVector3D kneeCenter() const { return q(m_k.kneeCenter); }
    [[nodiscard]] QVector3D medialEpicondyle() const { return q(m_k.medialEpicondyle); }
    [[nodiscard]] QVector3D lateralEpicondyle() const { return q(m_k.lateralEpicondyle); }
    [[nodiscard]] QVector3D plateauCenter() const { return q(m_k.plateauCenter); }
    [[nodiscard]] QVector3D tibialEntry() const { return q(m_k.tibialEntry); }
    [[nodiscard]] QVector3D ankleCenter() const { return q(m_k.ankleCenter); }
    [[nodiscard]] QVector3D focus() const { return q((m_k.kneeCenter + m_k.plateauCenter) * 0.5); }
    [[nodiscard]] QVector3D legCenter() const { return q((m_k.femoralHead + m_k.ankleCenter) * 0.5); }
    [[nodiscard]] double legRadius() const { return mvx::length(m_k.femoralHead - m_k.ankleCenter) * 0.55; }
    [[nodiscard]] QVariantList trajectory() const;
    [[nodiscard]] QString heatSummary() const { return m_heatSummary; }

    /// {center, normal} of the distal femoral cut.
    Q_INVOKABLE QVariantMap resection(double depthMm, double varusDegrees) const;
    /// `count` simulated probe samples on the distal femur.
    Q_INVOKABLE QVariantList probeSamples(int count, int seed) const;
    /// Registration error: signed distance of the femur to a perturbed copy of itself.
    Q_INVOKABLE void buildHeatMap(mvx::qtquick::ScalarFieldView* view);

signals:
    void heatSummaryChanged();

private:
    static QVector3D q(const mvx::Vec3& v) { return QVector3D(float(v.x), float(v.y), float(v.z)); }
    bool m_ready = false;
    QString m_error, m_heatSummary;
    QUrl m_femur, m_tibia, m_hip;
    mvx::examples::KneeLandmarks m_k;
    std::shared_ptr<mvx::TriangleMesh> m_femurMesh;
    std::vector<float> m_distances;
};
