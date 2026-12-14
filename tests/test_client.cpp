// CameraClient: real worker thread, fake camera. Checks responsiveness,
// coalescing, optimistic state, and the no-surprises rules.
#include "CameraClient.h"
#include "FakeBackend.h"

#include <QElapsedTimer>
#include <QSignalSpy>
#include <QtTest>
#include <atomic>

using namespace obsbot;

class TestClient : public QObject {
    Q_OBJECT

    struct Rig {
        FakeBackend *fake;
        std::unique_ptr<CameraClient> client;
        explicit Rig(FakeBackend::Options o = {}, int holdMs = 2500)
        {
            auto b = std::make_unique<FakeBackend>(o);
            fake = b.get();
            client = std::make_unique<CameraClient>(std::move(b));
            CameraController::Timing t;
            t.connectedPollMs = 25;
            t.searchPollMs = 25;
            t.afterCommandMs = 5;
            t.failuresBeforeLost = 1000;
            client->setControllerTiming(t);
            client->setHoldTimeoutMs(holdMs);
        }
        void startConnected()
        {
            client->start();
            QTRY_VERIFY(client->isConnected());
        }
    };

private slots:
    // Any Qt warning is a failure unless a test expects it.
    void init() { QTest::failOnWarning(); }
    void searchingThenConnected()
    {
        FakeBackend::Options o;
        o.detectDelayMs = 200;
        Rig r(o);
        QSignalSpy conn(r.client.get(), &CameraClient::connectionChanged);
        QVERIFY(r.client->isSearching());  // about to start
        r.client->start();
        QVERIFY(r.client->isSearching());
        QVERIFY(!r.client->isConnected());
        QTRY_COMPARE(conn.size(), 1);
        QVERIFY(conn.first().at(0).toBool());
        QVERIFY(!r.client->isSearching());
        QCOMPARE(r.client->state().mode, TrackMode::UpperBody);
        QCOMPARE(r.client->preferredFraming(), TrackMode::UpperBody);
        QCOMPARE(r.fake->setterCallCount(), 0);
    }

    void searchWindowEnds()
    {
        FakeBackend::Options o;
        o.plugged = false;
        Rig r(o);
        r.client->setSearchWindowMs(100);
        QSignalSpy changed(r.client.get(), &CameraClient::stateChanged);
        r.client->start();
        QVERIFY(r.client->isSearching());
        QTRY_VERIFY(!r.client->isSearching());
        QTRY_VERIFY(!changed.isEmpty());
    }

    void requestsNeverBlockTheCaller()
    {
        FakeBackend::Options o;
        o.latencyMs = 300;  // a very slow camera
        Rig r(o);
        r.startConnected();
        QElapsedTimer t;
        t.start();
        for (int i = 0; i < 40; ++i) {
            r.client->setZoom(1.0 + i * 0.05);
            r.client->nudgeAim(1, 0);
        }
        r.client->setTrackMode(TrackMode::Group);
        r.client->setFov(Fov::Medium78);
        r.client->setAwake(true);
        QVERIFY2(t.elapsed() < 100, qPrintable(QString::number(t.elapsed())));
        // Optimistic: the UI already shows what was asked for. The field of
        // view was asked for last, and the camera reports it as zoom.
        QCOMPARE(r.client->state().zoom, zoomForFov(Fov::Medium78));
        QCOMPARE(r.client->requestedState().fov, Fov::Medium78);
        QCOMPARE(r.client->state().mode, TrackMode::Group);
        QVERIFY(r.client->isPending(CameraClient::FieldZoom));
        QVERIFY(r.client->isPending(CameraClient::FieldMode));
    }

    void dragIsCoalescedLatestWins()
    {
        FakeBackend::Options o;
        o.latencyMs = 80;
        Rig r(o);
        r.startConnected();
        r.fake->clearCalls();
        for (int i = 0; i <= 60; ++i) {
            r.client->setZoom(1.0 + i * 0.05);  // 1.0 .. 4.0
            QTest::qWait(2);
        }
        QTRY_VERIFY_WITH_TIMEOUT(!r.client->isPending(CameraClient::FieldZoom), 5000);
        const QStringList calls = r.fake->calls();
        QVERIFY2(calls.size() <= 4, qPrintable(calls.join(' ')));
        QCOMPARE(calls.last(), QStringLiteral("setZoom:4.00"));
        QCOMPARE(r.fake->truth().zoom, 4.0);
        QCOMPARE(r.client->state().zoom, 4.0);
        QVERIFY(r.client->replacedCommandCount() > 40);
    }

    void holdClearsWhenCameraConfirms()
    {
        Rig r;
        r.startConnected();
        r.client->setZoom(3.0);
        QVERIFY(r.client->isPending(CameraClient::FieldZoom));
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldZoom));
        QCOMPARE(r.client->deviceState().zoom, 3.0);
    }

    void holdExpiresIfCameraNeverAgrees()
    {
        Rig r({}, 200);
        r.startConnected();
        r.fake->failReads(true);  // readings freeze at the old value
        r.client->setZoom(3.5);
        QCOMPARE(r.client->state().zoom, 3.5);
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldZoom));
        QCOMPARE(r.client->state().zoom, 1.4);  // back to what the camera last said
    }

    void failureRevertsAndExplains()
    {
        Rig r;
        r.startConnected();
        QSignalSpy msgs(r.client.get(), &CameraClient::message);
        r.fake->failNextCalls(1, -4);
        r.client->setFov(Fov::Narrow65);
        QCOMPARE(r.client->state().fov, Fov::Narrow65);
        QTRY_VERIFY(!msgs.isEmpty());
        QVERIFY(msgs.last().at(1).toBool());
        QVERIFY(msgs.last().at(0).toString().contains("field of view"));
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldFov));
        QCOMPARE(r.client->state().fov, Fov::Unknown);
    }

    void aimingWhileTrackingTurnsTrackingOffVisibly()
    {
        Rig r;
        r.startConnected();
        QSignalSpy msgs(r.client.get(), &CameraClient::message);
        r.fake->clearCalls();
        r.client->aim(30, 10);
        QCOMPARE(r.client->state().mode, TrackMode::Off);
        QCOMPARE(msgs.size(), 1);
        QVERIFY(msgs.first().at(0).toString().contains("Tracking is off"));
        QVERIFY(!msgs.first().at(1).toBool());
        QTRY_COMPARE(r.fake->calls(), (QStringList{"setTrackMode:Off", "aim:30.0,10.0"}));
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldAim));
        QCOMPARE(r.client->deviceState().mode, TrackMode::Off);
        // Now manual: no extra mode change on the next aim.
        r.client->nudgeAim(-5, 0);
        QTRY_COMPARE(r.fake->calls().last(), QStringLiteral("aim:25.0,10.0"));
        QCOMPARE(r.fake->calls().size(), 3);
    }

    void recentreWhileTracking()
    {
        Rig r;
        r.startConnected();
        QSignalSpy msgs(r.client.get(), &CameraClient::message);
        r.fake->clearCalls();
        r.client->recentre();
        QTRY_COMPARE(r.fake->calls(), (QStringList{"setTrackMode:Off", "recentre"}));
        QCOMPARE(msgs.size(), 1);
        QTRY_COMPARE(r.client->deviceState().yaw, 0.0);
        r.client->recentre();  // manual now: no message, no mode change
        QTRY_COMPARE(r.fake->calls().size(), 3);
        QCOMPARE(msgs.size(), 1);
    }

    void trackingToggleUsesPreferredFraming()
    {
        Rig r;
        r.startConnected();
        r.client->toggleTracking();
        QTRY_COMPARE(r.fake->truth().mode, TrackMode::Off);
        QTRY_COMPARE(r.client->deviceState().mode, TrackMode::Off);
        r.client->setPreferredFraming(TrackMode::Switching);  // ignored
        QCOMPARE(r.client->preferredFraming(), TrackMode::UpperBody);
        r.client->setPreferredFraming(TrackMode::CloseUp);
        r.client->toggleTracking();
        QTRY_COMPARE(r.fake->truth().mode, TrackMode::CloseUp);
        r.client->setTracking(false);
        QTRY_COMPARE(r.fake->truth().mode, TrackMode::Off);
        r.client->setTracking(true);
        QTRY_COMPARE(r.fake->truth().mode, TrackMode::CloseUp);
        r.fake->clearCalls();
        r.client->setTrackMode(TrackMode::Unknown);  // ignored
        r.client->setTrackMode(TrackMode::Switching);
        QTest::qWait(100);
        QCOMPARE(r.fake->setterCallCount(), 0);
    }

    void guardsExplainWhyNothingHappens()
    {
        FakeBackend::Options o;
        o.plugged = false;
        Rig r(o);
        QSignalSpy msgs(r.client.get(), &CameraClient::message);
        r.client->start();
        r.client->setZoom(2);
        r.client->setAwake(false);
        QCOMPARE(msgs.size(), 2);
        QVERIFY(msgs.first().at(0).toString().contains("No camera is connected"));
        QVERIFY(!r.client->canControl());
        QTest::qWait(60);
        QCOMPARE(r.fake->setterCallCount(), 0);
    }

    void asleepBlocksMovesButNotWake()
    {
        Rig r;
        CameraState t = r.fake->truth();
        t.run = RunState::Asleep;
        r.fake->setTruth(t);
        r.startConnected();
        QTRY_COMPARE(r.client->state().run, RunState::Asleep);
        QVERIFY(!r.client->canControl());
        QSignalSpy msgs(r.client.get(), &CameraClient::message);
        r.client->setZoom(2.0);
        r.client->aim(1, 1);
        r.client->setTrackMode(TrackMode::Group);
        r.client->setAutoZoom(true);
        r.client->setFov(Fov::Wide86);
        r.client->recentre();
        QCOMPARE(msgs.size(), 6);
        QVERIFY(msgs.first().at(0).toString().contains("asleep"));
        r.client->toggleAwake();
        QCOMPARE(r.client->state().run, RunState::Awake);  // optimistic
        QTRY_COMPARE(r.fake->truth().run, RunState::Awake);
        QTRY_VERIFY(r.client->canControl());
        r.client->toggleAwake();
        QTRY_COMPARE(r.fake->truth().run, RunState::Asleep);
    }

    void refusedModeIsReported()
    {
        FakeBackend::Options o;
        o.personInView = false;
        o.modeSwitchMs = 120;
        Rig r(o);
        CameraState t = r.fake->truth();
        t.mode = TrackMode::Off;
        r.fake->setTruth(t);
        r.startConnected();
        QSignalSpy msgs(r.client.get(), &CameraClient::message);
        r.client->setTrackMode(TrackMode::UpperBody);
        QCOMPARE(r.client->state().mode, TrackMode::UpperBody);  // optimistic
        QTRY_VERIFY(!msgs.isEmpty());
        QVERIFY(msgs.last().at(1).toBool());
        QVERIFY2(msgs.last().at(0).toString().contains("needs to see a person"), qPrintable(msgs.last().at(0).toString()));
        QCOMPARE(r.client->state().mode, TrackMode::Off);  // the truth, immediately
        QVERIFY(!r.client->isPending(CameraClient::FieldMode));

        // Group mode does not need a person.
        r.client->setTrackMode(TrackMode::Group);
        QTRY_COMPARE(r.client->deviceState().mode, TrackMode::Group);
        QCOMPARE(msgs.size(), 1);
        r.fake->setPersonInView(true);
    }

    void refusedWithoutSwitchingTimesOut()
    {
        FakeBackend::Options o;
        o.personInView = false;
        Rig r(o, 200);
        r.startConnected();
        QSignalSpy msgs(r.client.get(), &CameraClient::message);
        r.client->setTrackMode(TrackMode::CloseUp);
        QTRY_VERIFY_WITH_TIMEOUT(!msgs.isEmpty(), 5000);
        QVERIFY(msgs.last().at(0).toString().contains("close-up"));
        QCOMPARE(r.client->state().mode, TrackMode::Off);
    }

    void autoZoomAndFovCycle()
    {
        Rig r;
        r.startConnected();
        QVERIFY(!r.client->state().autoZoom.has_value());
        r.client->setAutoZoom(false);
        QTRY_COMPARE(r.client->deviceState().autoZoom, std::optional<bool>(false));
        r.client->cycleFov();
        QTRY_COMPARE(r.client->deviceState().fov, Fov::Wide86);
        r.client->cycleFov();
        QTRY_COMPARE(r.client->deviceState().fov, Fov::Medium78);
        r.client->setFov(Fov::Unknown);  // ignored
        // 78° reads as zoom 1.15x; a step goes on from there.
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldZoom));
        QCOMPARE(r.client->state().zoom, zoomForFov(Fov::Medium78));
        r.client->stepZoom(0.5);
        QTRY_VERIFY(std::abs(r.fake->truth().zoom - (zoomForFov(Fov::Medium78) + 0.5)) < 1e-9);
        // refresh() re-reads at once: a change made behind the app's back shows up.
        CameraState t = r.fake->truth();
        t.zoom = 3.3;
        r.fake->setTruth(t);
        r.client->refresh();
        QTRY_COMPARE(r.client->deviceState().zoom, 3.3);
    }

    void unplugResetsAndReplugRecovers()
    {
        FakeBackend::Options o;
        o.latencyMs = 50;
        Rig r(o);
        r.startConnected();
        QSignalSpy conn(r.client.get(), &CameraClient::connectionChanged);
        r.client->setZoom(3.9);
        r.fake->unplug();
        QTRY_VERIFY(!r.client->isConnected());
        QVERIFY(!r.client->isPending(CameraClient::FieldZoom));
        QVERIFY(!r.client->state().connected);
        r.fake->plug();
        QTRY_VERIFY(r.client->isConnected());
        QCOMPARE(conn.size(), 2);
        // Fields the camera cannot report start unknown again.
        QVERIFY(!r.client->state().autoZoom.has_value());
    }

    void shutdownIsQuickEvenWithSlowCamera()
    {
        struct DyingFake : FakeBackend {
            std::atomic<bool> *gone;
            DyingFake(Options o, std::atomic<bool> *g) : FakeBackend(o), gone(g) {}
            ~DyingFake() override { *gone = true; }
        };
        std::atomic<bool> backendGone{false};
        FakeBackend::Options o;
        o.latencyMs = 1000;
        auto client = std::make_unique<CameraClient>(std::make_unique<DyingFake>(o, &backendGone));
        client->start();
        QTest::qWait(100);  // the worker is now inside a 1 s call (then another)
        QElapsedTimer t;
        t.start();
        const bool clean = client->shutdown(300);
        QVERIFY(t.elapsed() < 800);
        QVERIFY(!clean);  // stuck call: worker left behind, caller not blocked
        QVERIFY(client->shutdown());  // second call is a no-op
        client.reset();
        // The abandoned worker cleans up after itself once the call returns:
        // controller and backend deleted on their own thread, thread ended.
        QTRY_VERIFY_WITH_TIMEOUT(backendGone.load(), 5000);
    }

    void nothingReachesTheCameraAfterShutdown()
    {
        // The backend is deleted by shutdown(), so count its calls outside it.
        struct CountingFake : FakeBackend {
            std::atomic<int> *n;
            explicit CountingFake(std::atomic<int> *c) : n(c) {}
            Result setZoom(double z) override { ++*n; return FakeBackend::setZoom(z); }
            Result aim(double y, double p) override { ++*n; return FakeBackend::aim(y, p); }
        };
        std::atomic<int> calls{0};
        CameraClient client(std::make_unique<CountingFake>(&calls));
        client.start();
        QTRY_VERIFY(client.isConnected());
        QVERIFY(client.shutdown());
        client.setZoom(2);  // still "connected" as far as the UI knows
        client.aim(5, 5);
        QTest::qWait(100);
        QCOMPARE(calls.load(), 0);
    }

    void stuckWorkerIsNotRespondingThenRecovers()
    {
        Rig r;
        r.client->setStuckTimeoutMs(300);
        r.startConnected();
        QSignalSpy resp(r.client.get(), &CameraClient::respondingChanged);
        QVERIFY(r.client->isResponding());
        r.fake->setLatency(1200);
        r.client->setZoom(3.0);
        QTRY_VERIFY_WITH_TIMEOUT(!r.client->isResponding(), 1500);
        QCOMPARE(resp.first().at(0).toBool(), false);
        QVERIFY(!r.client->isPending(CameraClient::FieldZoom));
        r.fake->setLatency(0);
        QTRY_VERIFY_WITH_TIMEOUT(r.client->isResponding(), 3000);
        QTRY_COMPARE(r.client->deviceState().zoom, 3.0);  // the request still went through
    }

    void pendingAndConfirmedAreSeparate()
    {
        FakeBackend::Options o;
        o.latencyMs = 100;
        o.modeSwitchMs = 200;
        Rig r(o);
        CameraState t = r.fake->truth();
        t.mode = TrackMode::Off;
        r.fake->setTruth(t);
        r.startConnected();
        QCOMPARE(r.client->trackingPhase(), CameraClient::TrackingPhase::Settled);
        r.client->setZoom(3.0);
        QCOMPARE(r.client->state().zoom, 3.0);          // shown
        QCOMPARE(r.client->requestedState().zoom, 3.0);  // asked for
        QCOMPARE(r.client->deviceState().zoom, 1.4);     // what the camera says
        r.client->setTrackMode(TrackMode::Group);
        QCOMPARE(r.client->trackingPhase(), CameraClient::TrackingPhase::Starting);
        QTRY_COMPARE(r.client->trackingPhase(), CameraClient::TrackingPhase::Settled);
        QCOMPARE(r.client->deviceState().mode, TrackMode::Group);
        r.client->setTracking(false);
        QCOMPARE(r.client->trackingPhase(), CameraClient::TrackingPhase::Stopping);
        QTRY_COMPARE(r.client->trackingPhase(), CameraClient::TrackingPhase::Settled);
        QTRY_COMPARE(r.client->deviceState().zoom, 3.0);
    }

    void refusalIsSignalled()
    {
        FakeBackend::Options o;
        o.personInView = false;
        Rig r(o);
        r.startConnected();
        QSignalSpy refused(r.client.get(), &CameraClient::trackingRefused);
        r.client->setTrackMode(TrackMode::CloseUp);
        QTRY_COMPARE(refused.size(), 1);
        QCOMPARE(refused.first().at(0).value<TrackMode>(), TrackMode::CloseUp);
        QCOMPARE(r.client->trackingPhase(), CameraClient::TrackingPhase::Settled);
    }

    void slowConfirmationIsNotARefusal()
    {
        // The camera takes a while but gets there, reporting "Switching" meanwhile.
        FakeBackend::Options o;
        o.modeSwitchMs = 1200;
        Rig r(o);
        r.startConnected();
        QSignalSpy refused(r.client.get(), &CameraClient::trackingRefused);
        r.client->setTrackMode(TrackMode::Group);
        QTRY_COMPARE_WITH_TIMEOUT(r.client->deviceState().mode, TrackMode::Group, 4000);
        QVERIFY(refused.isEmpty());
    }

    void shutdownBeforeStart()
    {
        Rig r;
        QSignalSpy msgs(r.client.get(), &CameraClient::message);
        QVERIFY(r.client->shutdown());  // the backend is gone after this
        QVERIFY(!r.client->isSearching());
        r.client->setZoom(2);  // guarded: not connected, and says so
        QCOMPARE(msgs.size(), 1);
        QVERIFY(msgs.first().at(0).toString().contains("No camera is connected"));
    }
};

QTEST_GUILESS_MAIN(TestClient)
#include "test_client.moc"
