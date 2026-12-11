// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include "BonePicker.hpp"

#include <mvx/core/Math.hpp>
#include <mvx/medical/Measurements.hpp>

using namespace mvx;

namespace {

Vec3 toVec3(const QVector3D& v) { return {v.x(), v.y(), v.z()}; }

} // namespace

BonePicker::BonePicker(QObject* parent) : QObject(parent) {}

QVariantList BonePicker::points() const
{
    QVariantList list;
    for (const QVector3D& p : m_points)
        list.append(p);
    return list;
}

QString BonePicker::summary() const
{
    if (m_points.isEmpty())
        return QStringLiteral("Click the bone to place points");
    QStringList lines;
    for (int i = 0; i < m_points.size(); ++i) {
        const QVector3D& p = m_points[i];
        lines << QStringLiteral("P%1  (%2, %3, %4) mm").arg(i + 1).arg(p.x(), 0, 'f', 1).arg(p.y(), 0, 'f', 1).arg(p.z(), 0, 'f', 1);
    }
    const int n = static_cast<int>(m_points.size());
    if (n >= 2)
        lines << QStringLiteral("|P%1 P%2| = %3 mm").arg(n - 1).arg(n).arg(distanceMm(toVec3(m_points[n - 2]), toVec3(m_points[n - 1])), 0, 'f', 2);
    if (n >= 3)
        lines << QStringLiteral("angle at P%1 = %2°").arg(n - 1)
                     .arg(angleDegrees(toVec3(m_points[n - 3]), toVec3(m_points[n - 2]), toVec3(m_points[n - 1])), 0, 'f', 1);
    return lines.join('\n');
}

void BonePicker::add(const QVector3D& point)
{
    m_points.append(point);
    emit pointsChanged();
}

void BonePicker::undo()
{
    if (m_points.isEmpty())
        return;
    m_points.removeLast();
    emit pointsChanged();
}

void BonePicker::clear()
{
    if (m_points.isEmpty())
        return;
    m_points.clear();
    emit pointsChanged();
}
