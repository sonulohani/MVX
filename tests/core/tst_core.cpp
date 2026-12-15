// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <QtTest>

#include <unordered_set>

#include <mvx/core/Handle.hpp>
#include <mvx/core/Logger.hpp>
#include <mvx/core/Profiler.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/core/Units.hpp>
#include <mvx/core/Version.hpp>

using namespace mvx;

class TstCore : public QObject {
    Q_OBJECT
private slots:
    void defaultHandleIsInvalid()
    {
        MeshHandle h;
        QVERIFY(!h.isValid());
        QVERIFY(!static_cast<bool>(h));
    }
    void handlesCompareAndHash()
    {
        MeshHandle a{1, 2, 3};
        MeshHandle b{1, 2, 3};
        MeshHandle c{1, 3, 3};
        QVERIFY(a == b);
        QVERIFY(a != c);
        std::unordered_set<MeshHandle> set{a, b, c};
        QCOMPARE(set.size(), std::size_t{2});
    }
    void handleTypesAreDistinct()
    {
        static_assert(!std::is_same_v<MeshHandle, VolumeHandle>);
        static_assert(!std::is_convertible_v<MeshHandle, VolumeHandle>);
        QVERIFY(true);
    }
    void resultValueAndError()
    {
        Result<int> ok = 5;
        QVERIFY(ok.ok());
        QCOMPARE(ok.value(), 5);
        Result<int> bad = makeError(ErrorCode::InvalidArgument, "nope");
        QVERIFY(!bad);
        QCOMPARE(bad.error().code, ErrorCode::InvalidArgument);
        QCOMPARE(QString::fromStdString(bad.error().message), QString("nope"));
        Result<void> v;
        QVERIFY(v.ok());
        Result<void> vb = makeError(ErrorCode::Unsupported, "x");
        QVERIFY(!vb.ok());
        QCOMPARE(QString(toString(vb.error().code)), QString("Unsupported"));
    }
    void loggerForwardsAndNullIsSafe()
    {
        Log nothing;
        nothing.error("ignored"); // must not crash

        std::vector<std::string> lines;
        auto cb = std::make_shared<CallbackLogger>(
            [&](LogLevel l, std::string_view cat, std::string_view msg) {
                lines.push_back(std::to_string(static_cast<int>(l)) + ":" + std::string(cat) + ":" + std::string(msg));
            });
        Log log(cb, "test");
        log.warning("hello");
        QCOMPARE(lines.size(), std::size_t{1});
        QCOMPARE(QString::fromStdString(lines[0]), QString("2:test:hello"));
    }
    void units()
    {
        using namespace mvx::literals;
        QCOMPARE(1024_MiB, 1_GiB);
    }
    void profilerIsOffByDefaultAndAggregatesWhenOn()
    {
        Profiler::setEnabled(false);
        Profiler::reset();
        { MVX_PROFILE_ZONE("off"); }
        QVERIFY(Profiler::snapshot().empty());

        Profiler::setEnabled(true);
        for (int i = 0; i < 3; ++i) {
            MVX_PROFILE_ZONE("on");
        }
        Profiler::record("slow", std::chrono::milliseconds(5));
        const auto zones = Profiler::snapshot();
        Profiler::setEnabled(false);
        QCOMPARE(zones.size(), std::size_t(2));
        QCOMPARE(zones[0].name, std::string("slow"));   // sorted by total time
        QCOMPARE(zones[1].count, std::uint64_t(3));
        QVERIFY(zones[0].totalMs >= 5.0 && zones[0].maxMs >= 5.0);
        QVERIFY(QString::fromStdString(Profiler::report()).contains("slow"));
        Profiler::reset();
        QVERIFY(Profiler::snapshot().empty());
    }

    void version()
    {
        QVERIFY(headerVersion.major >= 0);
        const Version rt = runtimeVersion();
        QCOMPARE(rt.major, headerVersion.major);   // tests are built with the libraries they load
        QCOMPARE(rt.minor, headerVersion.minor);
        QCOMPARE(rt.patch, headerVersion.patch);
        QVERIFY(runtimeMatchesHeaders());
    }
};

QTEST_APPLESS_MAIN(TstCore)
#include "tst_core.moc"
