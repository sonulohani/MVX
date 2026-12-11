// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Enforces the layering rules that CMake links alone cannot express: generic
// modules must not mention graphics backends in their public headers.

#include <QtTest>

#include <QDirIterator>
#include <QFile>

class TstLayering : public QObject {
    Q_OBJECT

    static QStringList filesIn(const QString& relDir, const QStringList& filters)
    {
        QStringList out;
        QDirIterator it(QString(MVX_SOURCE_DIR) + "/" + relDir, filters, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext())
            out << it.next();
        return out;
    }
    static void checkNoForbidden(const QStringList& files, const QStringList& forbidden)
    {
        QVERIFY2(!files.isEmpty(), "no files found; wrong source dir?");
        for (const auto& path : files) {
            QFile f(path);
            QVERIFY(f.open(QIODevice::ReadOnly));
            const QString text = QString::fromUtf8(f.readAll());
            for (const auto& token : forbidden)
                QVERIFY2(!text.contains(token), qPrintable(path + " mentions forbidden '" + token + "'"));
        }
    }

private slots:
    void sceneHeadersAreGraphicsFree()
    {
        const QStringList forbidden{"QRhi", "qrhi", "vulkan", "Vulkan", "VkDevice", "QQuick", "rhi/"};
        checkNoForbidden(filesIn("include/mvx/scene", {"*.hpp"}), forbidden);
        checkNoForbidden(filesIn("src/scene", {"*.cpp", "*.hpp"}), forbidden);
    }
    void geometryAndCoreAreGraphicsFree()
    {
        const QStringList forbidden{"QRhi", "qrhi", "vulkan", "Vulkan", "QQuick", "rhi/", "entt"};
        checkNoForbidden(filesIn("include/mvx/geometry", {"*.hpp"}), forbidden);
        checkNoForbidden(filesIn("include/mvx/core", {"*.hpp"}), forbidden);
    }
    void sceneSignaturesDoNotExposeEntt()
    {
        // EnTT may only appear inside detail/ (and as private includes in Scene.hpp's detail include).
        QFile f(QString(MVX_SOURCE_DIR) + "/include/mvx/scene/Scene.hpp");
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(f.readAll());
        QVERIFY(!text.contains("#include <entt"));
        QVERIFY(!text.contains("entt::entity>") || text.contains("detail::"));
    }
    void graphicsModuleDoesNotKnowTheScene()
    {
        checkNoForbidden(filesIn("include/mvx/graphics", {"*.hpp"}), {"mvx/scene", "mvx/geometry", "mvx/rendering"});
    }
};

QTEST_APPLESS_MAIN(TstLayering)
#include "tst_layering.moc"
