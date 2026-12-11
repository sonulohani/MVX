// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVector3D>


/// Collects the points picked on the bone (the GPU does the picking: SceneWindow.pick / picked) and measures
/// them: distance of the last two points, angle at the middle of the last three. The points are world-space
/// millimetres; QML shows them as marker MeshViews.
class BonePicker : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList points READ points NOTIFY pointsChanged)
    Q_PROPERTY(QString summary READ summary NOTIFY pointsChanged)
public:
    explicit BonePicker(QObject* parent = nullptr);

    [[nodiscard]] QVariantList points() const;
    [[nodiscard]] QString summary() const;

    Q_INVOKABLE void add(const QVector3D& point);
    Q_INVOKABLE void undo();
    Q_INVOKABLE void clear();

signals:
    void pointsChanged();

private:
    QList<QVector3D> m_points;
};
