// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include "KneeDemo.hpp"

#include <algorithm>
#include <cmath>

#include <QDir>
#include <QFileInfo>

#include <mvx/annotation/SurfaceDistance.hpp>
#include <mvx/geometry/MeshIo.hpp>

using namespace mvx;
using namespace mvx::examples;

KneeDemo::KneeDemo(const QString& directory, QObject* parent) : QObject(parent)
{
    const QDir dir(directory);
    auto find = [&](const QString& token) {
        for (const QFileInfo& f : dir.entryInfoList({QStringLiteral("*.stl")}, QDir::Files, QDir::Name))
            if (f.fileName().contains(token))
                return f.absoluteFilePath();
        return QString();
    };
    const QString femurPath = find(QStringLiteral("Right femur")), tibiaPath = find(QStringLiteral("Right tibia")),
                  hipPath = find(QStringLiteral("Right hip"));
    if (femurPath.isEmpty() || tibiaPath.isEmpty() || hipPath.isEmpty()) {
        m_error = QStringLiteral("no right femur / tibia / hip .stl files in ") + directory;
        return;
    }
    m_femur = QUrl::fromLocalFile(femurPath);
    m_tibia = QUrl::fromLocalFile(tibiaPath);
    m_hip = QUrl::fromLocalFile(hipPath);
    auto femur = loadStl(femurPath.toUtf8().toStdString());
    auto tibia = loadStl(tibiaPath.toUtf8().toStdString());
    if (!femur || !tibia) {
        m_error = QString::fromStdString(!femur ? femur.error().message : tibia.error().message);
        return;
    }
    m_femurMesh = std::make_shared<TriangleMesh>(withNormals(femur.value(), NormalMode::Vertex, 40.0));
    const TriangleMesh tibiaMesh = withNormals(tibia.value(), NormalMode::Vertex, 40.0);
    m_k = analyzeKnee(*m_femurMesh, tibiaMesh, true);
    m_ready = true;
}

QVariantList KneeDemo::trajectory() const
{
    QVariantList out;
    if (m_ready)
        for (const Vec3& p : tibialTrajectory(m_k))
            out.append(q(p));
    return out;
}

QVariantMap KneeDemo::resection(double depthMm, double varusDegrees) const
{
    const ResectionPlane rp = resectionPlane(m_k, depthMm, varusDegrees);
    return {{QStringLiteral("center"), q(rp.center)}, {QStringLiteral("normal"), q(rp.normal)}};
}

QVariantList KneeDemo::probeSamples(int count, int seed) const
{
    QVariantList out;
    if (!m_ready)
        return out;
    for (const Vec3& p : examples::probeSamples(*m_femurMesh, m_k, count, unsigned(seed)))
        out.append(q(p));
    return out;
}

void KneeDemo::buildHeatMap(qtquick::ScalarFieldView* view)
{
    if (!m_ready || !view)
        return;
    if (m_distances.empty()) {
        const TriangleMesh perturbed = registrationDemoSurface(*m_femurMesh, m_k);
        SurfaceDistanceOptions options;
        options.signedDistance = true;
        m_distances = surfaceDistances(*m_femurMesh, perturbed, options);
        float lo = 1e9f, hi = -1e9f;
        for (const float d : m_distances)
            if (std::isfinite(d)) {
                lo = std::min(lo, d);
                hi = std::max(hi, d);
            }
        m_heatSummary = QStringLiteral("signed distance: mean %1, min %2, max %3 mm")
                            .arg(mean(m_distances), 0, 'f', 2).arg(double(lo), 0, 'f', 2).arg(double(hi), 0, 'f', 2);
    }
    emit heatSummaryChanged();
    view->setField(m_femurMesh, m_distances);
}
