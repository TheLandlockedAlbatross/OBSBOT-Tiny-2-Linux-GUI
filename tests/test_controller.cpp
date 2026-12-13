// CameraController against the fake backend, on the test thread.
#include "CameraController.h"
#include "DeviceEventRelay.h"
#include "FakeBackend.h"

#include <QSignalSpy>
#include <QtTest>
#include <atomic>
#include <thread>

using namespace obsbot;

class TestController : public QObject {
    Q_OBJECT

    struct Rig {
        FakeBackend *fake;
        std::unique_ptr<CameraController> ctl;
        explicit Rig(FakeBackend::Options o = {})
        {
            auto b = std::make_unique<FakeBackend>(o);
            fake = b.get();
            ctl = std::make_unique<CameraController>(std::move(b));
            CameraController::Timing t;
            t.connectedPollMs = 30;
            t.searchPollMs = 30;
            t.afterCommandMs = 5;
            ctl->setTiming(t);
        }
    };

    static Command cmd(Command::Kind k)
    {
        static quint64 id = 1;
        Command c;
        c.kind = k;
        c.id = id++;
        return c;
    }

private slots:
    // Any Qt warning is a failure unless a test expects it.
    void init() { QTest::failOnWarning(); }
    void initTestCase()
    {
        qRegisterMetaType<obsbot::CameraState>();
        qRegisterMetaType<obsbot::Command>();
    }

    void connectingOnlyReads()
    {
        Rig r;
        QSignalSpy states(r.ctl.get(), &CameraController::stateChanged);
        r.ctl->start();
        QTRY_VERIFY(!states.isEmpty());
        const auto s = states.last().at(0).value<CameraState>();
        QVERIFY(s.connected);
        QCOMPARE(s.mode, TrackMode::UpperBody);
        QCOMPARE(s.run, RunState::Awake);
        QVERIFY(s.gimbalKnown);
        QCOMPARE(s.yaw, 12.0);
        QVERIFY(!s.fovReported);
        QCOMPARE(s.fov, Fov::Unknown);
        QVERIFY(!s.autoZoom.has_value());
        QTest::qWait(200);  // several polls
        // The camera's mode must never be touched just because we connected.
        QCOMPARE(r.fake->setterCallCount(), 0);
        QCOMPARE(r.fake->truth().mode, TrackMode::UpperBody);
    }

    void commandsReachTheCamera()
    {
        Rig r;
        QSignalSpy done(r.ctl.get(), &CameraController::commandFinished);
        r.ctl->start();
        QTRY_VERIFY(r.fake->findDevice().has_value());
        QTest::qWait(50);

        Command c = cmd(Command::SetTrackMode);
        c.mode = TrackMode::Group;
        r.ctl->execute(c);
        c = cmd(Command::SetZoom);
        c.value = 2.5;
        r.ctl->execute(c);
        c = cmd(Command::Aim);
        c.value = 20;
        c.value2 = -10;
        r.ctl->execute(c);
        r.ctl->execute(cmd(Command::Recentre));
        c = cmd(Command::SetAwake);
        c.flag = false;
        r.ctl->execute(c);
        c = cmd(Command::SetAwake);
        c.flag = true;
        r.ctl->execute(c);
        r.ctl->execute(cmd(Command::Refresh));

        QCOMPARE(done.size(), 7);
        for (const auto &args : done) QVERIFY(args.at(1).toBool());
        QCOMPARE(r.fake->calls(), (QStringList{"setTrackMode:Group", "setZoom:2.50", "aim:20.0,-10.0", "recentre",
                                               "setAwake:0", "setAwake:1"}));
        const CameraState t = r.fake->truth();
        QCOMPARE(t.zoom, 2.5);
        QCOMPARE(t.yaw, 0.0);
        QCOMPARE(t.run, RunState::Awake);
    }

    void unreportedFieldsRememberWhatWasSet()
    {
        Rig r;
        QSignalSpy states(r.ctl.get(), &CameraController::stateChanged);
        r.ctl->start();
        QTRY_VERIFY(!states.isEmpty());
        Command c = cmd(Command::SetFov);
        c.fov = Fov::Narrow65;
        r.ctl->execute(c);
        c = cmd(Command::SetAutoZoom);
        c.flag = true;
        r.ctl->execute(c);
        const auto s = states.last().at(0).value<CameraState>();
        QCOMPARE(s.fov, Fov::Narrow65);
        QCOMPARE(s.autoZoom, std::optional<bool>(true));
    }

    void reportedFovComesFromCamera()
    {
        FakeBackend::Options o;
        o.reportsFov = true;
        Rig r(o);
        QSignalSpy states(r.ctl.get(), &CameraController::stateChanged);
        r.ctl->start();
        QTRY_VERIFY(!states.isEmpty());
        QVERIFY(states.last().at(0).value<CameraState>().fovReported);
        QCOMPARE(states.last().at(0).value<CameraState>().fov, Fov::Wide86);
    }

    void gimbalMoveCanStopTrackingFirst()
    {
        Rig r;
        r.ctl->start();
        QTRY_VERIFY(r.fake->findDevice().has_value());
        QTest::qWait(40);
        Command c = cmd(Command::Aim);
        c.value = -15;
        c.value2 = 5;
        c.stopTrackingFirst = true;
        r.ctl->execute(c);
        QCOMPARE(r.fake->calls(), (QStringList{"setTrackMode:Off", "aim:-15.0,5.0"}));
        QCOMPARE(r.fake->truth().mode, TrackMode::Off);
    }

    void failuresAreExplainedInPlainWords()
    {
        Rig r;
        QSignalSpy done(r.ctl.get(), &CameraController::commandFinished);
        r.ctl->start();
        QTRY_VERIFY(r.fake->findDevice().has_value());
        QTest::qWait(40);
        r.fake->failNextCalls(2, -3);
        Command c = cmd(Command::SetZoom);
        c.value = 3;
        r.ctl->execute(c);
        QCOMPARE(done.last().at(1).toBool(), false);
        const QString msg = done.last().at(2).toString();
        QVERIFY2(msg.contains("did not change zoom"), qPrintable(msg));
        QVERIFY(msg.contains("did not answer in time"));
        QVERIFY(msg.contains("unplug"));

        // stopTrackingFirst failing on the mode change is reported too.
        c = cmd(Command::Recentre);
        c.stopTrackingFirst = true;
        r.ctl->execute(c);
        QCOMPARE(done.last().at(1).toBool(), false);
        QCOMPARE(r.fake->calls().last(), QStringLiteral("setTrackMode:Off"));
    }

    void describeFailureCoversEveryKind()
    {
        CameraState s;
        Command c;
        c.kind = Command::SetZoom;
        QVERIFY(CameraController::describeFailure(c, Result::failure(-1), s).contains("No camera is connected"));
        s.connected = true;
        s.run = RunState::Asleep;
        QVERIFY(CameraController::describeFailure(c, Result::failure(-1), s).contains("asleep"));
        s.run = RunState::Awake;
        const std::pair<Command::Kind, const char *> kinds[] = {
            {Command::SetTrackMode, "tracking"}, {Command::SetAutoZoom, "auto-zoom"},
            {Command::SetFov, "field of view"},  {Command::Aim, "did not move"},
            {Command::Recentre, "recentre"},     {Command::SetAwake, "sleep"},
            {Command::Refresh, "read"}};
        for (const auto &[k, text] : kinds) {
            c.kind = k;
            const QString m = CameraController::describeFailure(c, Result::failure(-4), s);
            QVERIFY2(m.contains(QLatin1String(text)), qPrintable(m));
            QVERIFY(m.contains("busy"));
        }
        c.kind = Command::SetTrackMode;
        c.mode = TrackMode::Group;
        QVERIFY(CameraController::describeFailure(c, Result::failure(-1), s).contains("group tracking"));
        c.kind = Command::SetAwake;
        c.flag = true;
        QVERIFY(CameraController::describeFailure(c, Result::failure(-1), s).contains("wake"));
    }

    void commandWhileDisconnectedFails()
    {
        FakeBackend::Options o;
        o.plugged = false;
        Rig r(o);
        QSignalSpy done(r.ctl.get(), &CameraController::commandFinished);
        r.ctl->start();
        r.ctl->execute(cmd(Command::Recentre));
        QCOMPARE(done.size(), 1);
        QVERIFY(!done.last().at(1).toBool());
        QVERIFY(done.last().at(2).toString().contains("Plug"));
        QCOMPARE(r.fake->setterCallCount(), 0);
    }

    void hotplug()
    {
        Rig r;
        QSignalSpy states(r.ctl.get(), &CameraController::stateChanged);
        r.ctl->start();
        QTRY_VERIFY(!states.isEmpty() && states.last().at(0).value<CameraState>().connected);
        r.fake->unplug();
        QTRY_VERIFY(!states.last().at(0).value<CameraState>().connected);
        r.fake->plug();
        QTRY_VERIFY(states.last().at(0).value<CameraState>().connected);
        QCOMPARE(r.fake->setterCallCount(), 0);
    }

    void repeatedReadFailuresMeanLost()
    {
        Rig r;
        QSignalSpy states(r.ctl.get(), &CameraController::stateChanged);
        r.ctl->start();
        QTRY_VERIFY(!states.isEmpty() && states.last().at(0).value<CameraState>().connected);
        r.fake->failReads(true);
        QTRY_VERIFY(!states.last().at(0).value<CameraState>().connected);
        r.fake->failReads(false);
        QTRY_VERIFY(states.last().at(0).value<CameraState>().connected);
    }

    void stopIsIdempotentAndRejectsCommands()
    {
        Rig r;
        QSignalSpy done(r.ctl.get(), &CameraController::commandFinished);
        r.ctl->start();
        r.ctl->start();
        r.ctl->stop();
        r.ctl->stop();
        QSignalSpy states(r.ctl.get(), &CameraController::stateChanged);
        QSignalSpy polls(r.ctl.get(), &CameraController::pollCompleted);
        r.ctl->execute(cmd(Command::SetZoom));
        QVERIFY(!done.last().at(1).toBool());
        QVERIFY(done.last().at(2).toString().contains("shutting down"));
        r.ctl->pollNow();  // stopped: no camera access, nothing reported
        QTest::qWait(100);
        QVERIFY(states.isEmpty());
        QVERIFY(polls.isEmpty());
        QCOMPARE(r.fake->setterCallCount(), 0);
    }

    void modeSwitchIsReportedWhileItHappens()
    {
        FakeBackend::Options o;
        o.modeSwitchMs = 150;
        Rig r(o);
        QSignalSpy states(r.ctl.get(), &CameraController::stateChanged);
        r.ctl->start();
        QTRY_VERIFY(!states.isEmpty());
        Command c = cmd(Command::SetTrackMode);
        c.mode = TrackMode::CloseUp;
        r.ctl->execute(c);
        QTRY_COMPARE(states.last().at(0).value<CameraState>().mode, TrackMode::Switching);
        QTRY_COMPARE(states.last().at(0).value<CameraState>().mode, TrackMode::CloseUp);
    }

    void detectionDelay()
    {
        FakeBackend::Options o;
        o.detectDelayMs = 150;
        Rig r(o);
        QSignalSpy states(r.ctl.get(), &CameraController::stateChanged);
        r.ctl->start();
        QTest::qWait(60);
        QVERIFY(states.isEmpty());
        QTRY_VERIFY(!states.isEmpty());
    }

    void everyPollIsAHeartbeat()
    {
        Rig r;
        QSignalSpy polls(r.ctl.get(), &CameraController::pollCompleted);
        r.ctl->start();
        QTRY_VERIFY(polls.size() >= 3);  // even when nothing changes
        QVERIFY(polls.last().at(0).toBool());
        r.fake->unplug();
        QTRY_VERIFY(!polls.last().at(0).toBool());
    }

    void unresponsiveCameraIsReportedOnce()
    {
        Rig r;
        r.fake->failReads(true);
        QSignalSpy states(r.ctl.get(), &CameraController::stateChanged);
        r.ctl->start();
        QTRY_VERIFY(!states.isEmpty());
        QTest::qWait(300);
        QCOMPARE(states.size(), 1);
        const auto s = states.last().at(0).value<CameraState>();
        QVERIFY(!s.connected);
        QVERIFY(s.unresponsive);
        QCOMPARE(s.info.serial, r.fake->truth().info.serial);
        r.fake->failReads(false);
        QTRY_VERIFY(states.last().at(0).value<CameraState>().connected);
        QVERIFY(!states.last().at(0).value<CameraState>().unresponsive);
    }

    void plugEventsCarryTheSerial()
    {
        Rig r;
        QSignalSpy events(r.ctl.get(), &CameraController::deviceEvent);
        r.ctl->start();
        r.fake->unplug();
        r.fake->plug();
        QCOMPARE(events.size(), 2);
        QCOMPARE(events.at(0).at(0).toString(), r.fake->truth().info.serial);
        QVERIFY(!events.at(0).at(1).toBool());
        QVERIFY(events.at(1).at(1).toBool());
        r.ctl->stop();
        r.fake->unplug();  // after stop: not forwarded
        QCOMPARE(events.size(), 2);
    }

    // Finding 9: a plug event racing with the receiver's destruction. clear()
    // must wait for a delivery in progress, and nothing is delivered after it.
    void relayNeverDeliversAfterClear()
    {
        for (int round = 0; round < 50; ++round) {
            auto relay = std::make_shared<DeviceEventRelay>();
            auto target = std::make_unique<std::atomic<int>>(0);
            std::atomic<int> *t = target.get();
            relay->set([t](const QString &, bool) {
                t->fetch_add(1);
                std::this_thread::sleep_for(std::chrono::microseconds(50));
                t->fetch_add(1);
            });
            std::atomic<bool> go{true};
            std::thread sdk([relay, &go]() {
                while (go) relay->notify(QStringLiteral("SN"), true);
            });
            std::this_thread::sleep_for(std::chrono::microseconds(200));
            relay->clear();
            const int seen = t->load();
            QCOMPARE(seen % 2, 0);  // no delivery was cut in half
            std::this_thread::sleep_for(std::chrono::microseconds(300));
            QCOMPARE(t->load(), seen);  // nothing after clear()
            target.reset();             // the receiver is gone; the thread goes on
            std::this_thread::sleep_for(std::chrono::microseconds(100));
            go = false;
            sdk.join();
        }
    }
};

QTEST_GUILESS_MAIN(TestController)
#include "test_controller.moc"
