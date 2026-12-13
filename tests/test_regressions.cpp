// Regression tests for defects found in the December 2026 audit. Each one
// failed against the code before its fix. They use only the public API that
// existed then, so they can be run against older revisions.
#include "CameraClient.h"
#include "FakeBackend.h"

#include <QElapsedTimer>
#include <QSignalSpy>
#include <QtTest>
#include <atomic>

using namespace obsbot;

namespace {
CameraController::Timing fastTiming()
{
    CameraController::Timing t;
    t.connectedPollMs = 25;
    t.searchPollMs = 25;
    t.afterCommandMs = 5;
    t.failuresBeforeLost = 3;
    return t;
}

struct Rig {
    FakeBackend *fake = nullptr;
    std::unique_ptr<CameraClient> client;
    explicit Rig(FakeBackend::Options o = {}, std::unique_ptr<FakeBackend> custom = {})
    {
        auto b = custom ? std::move(custom) : std::make_unique<FakeBackend>(o);
        fake = b.get();
        client = std::make_unique<CameraClient>(std::move(b));
        client->setControllerTiming(fastTiming());
    }
    void startConnected()
    {
        client->start();
        QTRY_VERIFY(client->isConnected());
    }
    void setMode(TrackMode m)
    {
        CameraState t = fake->truth();
        t.mode = m;
        fake->setTruth(t);
    }
};

bool anyMessageContains(const QSignalSpy &spy, const QString &text)
{
    for (const auto &args : spy)
        if (args.at(0).toString().contains(text)) return true;
    return false;
}

// Records where stop() ran, outside the backend (shutdown deletes it).
struct ThreadRecordingFake : FakeBackend {
    std::atomic<QThread *> *stopThread;
    explicit ThreadRecordingFake(std::atomic<QThread *> *t) : stopThread(t) {}
    void stop() override
    {
        *stopThread = QThread::currentThread();
        FakeBackend::stop();
    }
};
}  // namespace

class TestRegressions : public QObject {
    Q_OBJECT
private slots:
    void init() { QTest::failOnWarning(); }

    // Finding 1: an aim that replaced a queued "tracking off first" aim in the
    // coalescer dropped that step, so the AI kept steering.
    void coalescedAimStillTurnsTrackingOff()
    {
        Rig r;
        r.setMode(TrackMode::Off);
        r.startConnected();
        r.fake->setLatency(150);
        r.fake->clearCalls();
        r.client->aim(10, 0);                      // manual aim, in flight
        r.client->setTrackMode(TrackMode::Group);  // the user picks a framing
        r.client->aim(20, 0);                      // queued: tracking shown, so "off first"
        r.client->aim(30, 0);                      // replaces it
        QTRY_VERIFY_WITH_TIMEOUT(r.fake->calls().size() >= 4, 3000);
        const QStringList calls = r.fake->calls();
        QCOMPARE(calls.last(), QStringLiteral("aim:30.0,0.0"));
        QCOMPARE(calls.at(calls.size() - 2), QStringLiteral("setTrackMode:Off"));
        QTRY_COMPARE(r.fake->truth().mode, TrackMode::Off);
    }

    // Finding 2: a stuck camera call left the UI "pending" for ever, with no
    // message, and an unplug meanwhile went unnoticed.
    void stuckCallIsReportedAndUnplugStillSeen()
    {
        Rig r;
        r.startConnected();
        QSignalSpy msgs(r.client.get(), &CameraClient::message);
        r.fake->setLatency(6000);
        r.client->setZoom(3.0);
        QVERIFY(r.client->isPending(CameraClient::FieldZoom));
        QTRY_VERIFY_WITH_TIMEOUT(anyMessageContains(msgs, QStringLiteral("not answering")), 5500);
        QVERIFY(!r.client->isPending(CameraClient::FieldZoom));
        QCOMPARE(r.client->state().zoom, 1.4);  // the camera's last word, not the request
        r.fake->unplug();
        QTRY_VERIFY_WITH_TIMEOUT(!r.client->isConnected(), 1000);
        r.fake->setLatency(0);
        QVERIFY(r.client->shutdown(8000));  // the stuck call ends after 6 s
    }

    // Finding 3: a different camera between two polls kept the old identity
    // and the old camera's app-set field of view.
    void swappedCameraIsANewConnection()
    {
        Rig r;
        r.startConnected();
        r.client->setFov(Fov::Narrow65);
        QTRY_COMPARE(r.client->deviceState().fov, Fov::Narrow65);
        QSignalSpy conn(r.client.get(), &CameraClient::connectionChanged);
        CameraState t = r.fake->truth();
        t.info.serial = QStringLiteral("OTHER0000000002");
        r.fake->setTruth(t);
        QTRY_COMPARE(r.client->deviceState().info.serial, QStringLiteral("OTHER0000000002"));
        QCOMPARE(conn.size(), 2);  // lost, then found
        QVERIFY(!conn.at(0).at(0).toBool());
        QVERIFY(conn.at(1).at(0).toBool());
        QCOMPARE(r.client->state().fov, Fov::Unknown);  // not carried over
    }

    // Finding 4: shutting down while the worker was busy ran the backend's
    // stop() on the UI thread (and killed the worker's timers from there).
    void shutdownStopsBackendOnTheWorker()
    {
        for (int i = 0; i < 5; ++i) {
            std::atomic<QThread *> stopThread{nullptr};
            Rig r({}, std::make_unique<ThreadRecordingFake>(&stopThread));
            r.startConnected();
            r.fake->setLatency(100);
            r.client->setZoom(2.0);
            QTest::qWait(20);  // the worker is inside the call
            QVERIFY(r.client->shutdown(3000));
            QVERIFY(stopThread.load() != nullptr);
            QVERIFY(stopThread.load() != QThread::currentThread());
        }
    }

    // Finding 5: a camera that is listed but fails every status read made the
    // connection flap (connected / disconnected every couple of polls).
    void failingReadsDoNotFlap()
    {
        Rig r;
        r.startConnected();
        QSignalSpy conn(r.client.get(), &CameraClient::connectionChanged);
        r.fake->failReads(true);
        QTest::qWait(1500);  // about 60 polls
        QCOMPARE(conn.size(), 1);
        QVERIFY(!r.client->isConnected());
        r.fake->failReads(false);
        QTRY_VERIFY(r.client->isConnected());
    }

    // Finding 6: a framing value outside the enum (corrupt settings) was
    // accepted, and T then sent "tracking off" instead of tracking.
    void corruptPreferredFramingIsIgnored()
    {
        Rig r;
        r.setMode(TrackMode::Off);
        r.client->setPreferredFraming(TrackMode(99));
        QCOMPARE(r.client->preferredFraming(), TrackMode::FullBody);
        r.startConnected();
        r.fake->clearCalls();
        r.client->setTracking(true);
        QTRY_COMPARE(r.fake->calls(), QStringList{QStringLiteral("setTrackMode:Full body")});
        r.client->setTrackMode(TrackMode(42));  // ignored outright
        QTest::qWait(100);
        QCOMPARE(r.fake->calls().size(), 1);
    }

    // Finding 10: unplugging during a command ended with "did not change zoom,
    // try again" instead of the disconnect explanation.
    void unplugDuringCommandIsNotATryAgain()
    {
        Rig r;
        r.startConnected();
        QSignalSpy msgs(r.client.get(), &CameraClient::message);
        r.fake->setLatency(150);
        r.client->setZoom(3.0);
        QTest::qWait(20);
        r.fake->unplug();
        QTRY_VERIFY(!r.client->isConnected());
        QTest::qWait(300);
        QVERIFY2(!anyMessageContains(msgs, QStringLiteral("did not change zoom")),
                 qPrintable(msgs.isEmpty() ? QString() : msgs.last().at(0).toString()));
    }

    // Usability (a): a refused mode was only reported quickly if a poll
    // happened to see "Switching"; otherwise after about 5 s.
    void refusalWithoutSwitchingIsReportedQuickly()
    {
        FakeBackend::Options o;
        o.personInView = false;  // the fake drops single-person modes at once
        Rig r(o);
        r.setMode(TrackMode::Off);
        r.startConnected();
        QSignalSpy msgs(r.client.get(), &CameraClient::message);
        QElapsedTimer t;
        t.start();
        r.client->setTrackMode(TrackMode::UpperBody);
        QTRY_VERIFY_WITH_TIMEOUT(anyMessageContains(msgs, QStringLiteral("needs to see a person")), 1500);
        QVERIFY2(t.elapsed() < 1500, qPrintable(QString::number(t.elapsed())));
        QCOMPARE(r.client->state().mode, TrackMode::Off);
        QVERIFY(!r.client->isPending(CameraClient::FieldMode));
    }
};

QTEST_GUILESS_MAIN(TestRegressions)
#include "test_regressions.moc"
