// CameraController against the fake backend, on the test thread.
#include "CameraController.h"
#include "FakeBackend.h"

#include <QSignalSpy>
#include <QtTest>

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
        r.ctl->execute(cmd(Command::SetZoom));
        QVERIFY(!done.last().at(1).toBool());
        r.ctl->pollNow();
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

    void fakeRejectsMovesWhileAsleep()
    {
        FakeBackend f;
        f.setAwake(false);
        QVERIFY(!f.aim(1, 1).ok);
        QVERIFY(!f.setZoom(2).ok);
        QVERIFY(!f.setFov(Fov::Wide86).ok);
        QVERIFY(!f.setAutoZoom(true).ok);
        QVERIFY(!f.recentre().ok);
        QVERIFY(!f.setTrackMode(TrackMode::Off).ok);
        QVERIFY(f.setAwake(true).ok);
        f.setLatency(1);
        QVERIFY(f.aim(1, 1).ok);
        f.clearCalls();
        QCOMPARE(f.setterCallCount(), 0);
        f.requestFreshStatus();
    }
};

QTEST_GUILESS_MAIN(TestController)
#include "test_controller.moc"
