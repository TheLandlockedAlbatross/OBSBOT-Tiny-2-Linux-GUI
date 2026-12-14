// Phase 2 features through the worker and the client, against the fake
// camera: settings (pending / confirmed / refused), capability flags, gimbal
// speed with its dead-man stop and tilt limit, the camera's own presets and
// boot position, per-field failure signals, and the FOV-as-zoom model.
#include "CameraClient.h"
#include "FakeBackend.h"

#include <QSignalSpy>
#include <QtTest>

using namespace obsbot;

class TestFeatures : public QObject {
    Q_OBJECT

    struct Rig {
        FakeBackend *fake;
        std::unique_ptr<CameraClient> client;
        explicit Rig(FakeBackend::Options o = {}, int holdMs = 1500, CameraController::Timing t = timing())
        {
            auto b = std::make_unique<FakeBackend>(o);
            fake = b.get();
            client = std::make_unique<CameraClient>(std::move(b));
            client->setControllerTiming(t);
            client->setHoldTimeoutMs(holdMs);
        }
        static CameraController::Timing timing()
        {
            CameraController::Timing t;
            t.connectedPollMs = 25;
            t.searchPollMs = 25;
            t.afterCommandMs = 5;
            t.failuresBeforeLost = 1000;
            t.settingsEveryPolls = 4;
            t.speedDeadmanMs = 200;
            t.speedGuardMs = 20;
            return t;
        }
        void startConnected()
        {
            client->start();
            QTRY_VERIFY(client->isConnected());
            QTRY_VERIFY(client->cameraPresetsKnown());
        }
    };

    static QList<FailureKind> kinds(const QSignalSpy &spy, int arg = 1)
    {
        QList<FailureKind> out;
        for (const auto &e : spy) out << e.at(arg).value<FailureKind>();
        return out;
    }

private slots:
    void init() { QTest::failOnWarning(); }

    // ---- connecting ----
    void connectReadsEverythingAndWritesNothing()
    {
        Rig r;
        r.fake->setControlTruth(Control::Brightness, 61);
        r.fake->setControlTruth(Control::ZoneYawMin, -90);
        CameraState t = r.fake->truth();
        t.bootPosition = GimbalPosition{45, 0, 1.4};
        r.fake->setTruth(t);
        r.startConnected();
        const CameraState &s = r.client->deviceState();
        QCOMPARE(s.controls[size_t(Control::Brightness)], std::optional<int>(61));
        QCOMPARE(s.controls[size_t(Control::ZoneYawMin)], std::optional<int>(-90));  // a slow one, read once
        QCOMPARE(s.controls[size_t(Control::Hdr)], std::optional<int>(0));
        QCOMPARE(s.bootPosition, std::optional<GimbalPosition>(GimbalPosition{45, 0, 1.4}));
        QVERIFY(r.client->isSupported(Control::Brightness));
        QVERIFY(r.client->isWritable(Control::Brightness));
        QVERIFY(r.client->isSupported(Control::LedLevel));
        QVERIFY(!r.client->isWritable(Control::LedLevel));
        QCOMPARE(r.client->deviceState().info.name, QStringLiteral("OBSBOT_FAKE00000000001"));
        QTest::qWait(300);  // many polls, settings polls included
        QCOMPARE(r.fake->setterCallCount(), 0);
    }

    void disconnectedMeansNoCapabilities()
    {
        FakeBackend::Options o;
        o.plugged = false;
        Rig r(o);
        r.client->start();
        QTest::qWait(100);
        QVERIFY(!r.client->isSupported(Control::Brightness));
        QVERIFY(!r.client->canSetControl(Control::Brightness));
        QCOMPARE(r.client->controlValue(Control::Brightness), std::nullopt);
        QCOMPARE(r.client->controlValue(Control::Count), std::nullopt);
        QCOMPARE(r.client->deviceControlValue(Control(-3)), std::nullopt);
        QVERIFY(!r.client->isPending(Control::Count));
        QVERIFY(!r.client->controlCaps(Control::Count).supported);
        QSignalSpy failed(r.client.get(), &CameraClient::controlFailed);
        r.client->setControl(Control::Brightness, 10);
        QCOMPARE(kinds(failed), QList<FailureKind>{FailureKind::NotReady});
        QCOMPARE(r.fake->setterCallCount(), 0);
    }

    void changesBehindTheAppsBackShowUp()
    {
        Rig r;
        r.startConnected();
        r.fake->setControlTruth(Control::Saturation, 70);  // V4L2: settings poll
        r.fake->setControlTruth(Control::VoiceSleep, 0);   // status block: every poll
        r.fake->setControlTruth(Control::GestureZoom, 0);  // AI status: settings poll
        QTRY_COMPARE(r.client->controlValue(Control::Saturation), std::optional<int>(70));
        QTRY_COMPARE(r.client->controlValue(Control::VoiceSleep), std::optional<int>(0));
        QTRY_COMPARE(r.client->controlValue(Control::GestureZoom), std::optional<int>(0));
        QCOMPARE(r.fake->setterCallCount(), 0);
    }

    // ---- setting a value ----
    void settingIsPendingThenConfirmed()
    {
        FakeBackend::Options o;
        o.latencyMs = 60;
        Rig r(o);
        r.startConnected();
        QSignalSpy confirmed(r.client.get(), &CameraClient::controlConfirmed);
        r.client->setControl(Control::WhiteBalanceAuto, 0);
        QCOMPARE(r.client->controlValue(Control::WhiteBalanceAuto), std::optional<int>(0));  // shown at once
        QVERIFY(r.client->isPending(Control::WhiteBalanceAuto));
        QCOMPARE(r.client->deviceControlValue(Control::WhiteBalanceAuto), std::optional<int>(1));
        QTRY_VERIFY(!r.client->isPending(Control::WhiteBalanceAuto));
        QCOMPARE(r.client->deviceControlValue(Control::WhiteBalanceAuto), std::optional<int>(0));
        QCOMPARE(confirmed.size(), 1);
        QCOMPARE(confirmed.first().at(0).value<Control>(), Control::WhiteBalanceAuto);
        QCOMPARE(confirmed.first().at(1).toInt(), 0);
        // Now the temperature takes effect; values are snapped to the camera's step.
        QVERIFY(r.client->controlTakesEffect(Control::WhiteBalanceTemperature));
        r.client->setControl(Control::WhiteBalanceTemperature, 3456);
        QCOMPARE(r.client->controlValue(Control::WhiteBalanceTemperature), std::optional<int>(3500));
        QTRY_COMPARE(r.client->deviceControlValue(Control::WhiteBalanceTemperature), std::optional<int>(3500));
        QVERIFY(r.fake->calls().contains(QStringLiteral("setControl:white-balance-temperature=3500")));
    }

    void dragIsCoalescedPerControl()
    {
        FakeBackend::Options o;
        o.latencyMs = 50;
        Rig r(o);
        r.startConnected();
        r.fake->clearCalls();
        for (int v = 0; v <= 100; v += 2) {
            r.client->setControl(Control::Brightness, v);
            r.client->setControl(Control::Contrast, 100 - v);  // a separate channel: neither starves
            QTest::qWait(2);
        }
        QTRY_VERIFY_WITH_TIMEOUT(!r.client->isPending(Control::Brightness) && !r.client->isPending(Control::Contrast), 5000);
        const QStringList calls = r.fake->calls();
        QVERIFY2(calls.size() <= 10, qPrintable(calls.join(' ')));
        QCOMPARE(r.client->deviceControlValue(Control::Brightness), std::optional<int>(100));
        QCOMPARE(r.client->deviceControlValue(Control::Contrast), std::optional<int>(0));
        QVERIFY(r.client->replacedCommandCount() > 60);
    }

    void refusedSettingIsReportedAndReverts()
    {
        Rig r(FakeBackend::Options{}, 300);
        r.startConnected();
        r.fake->ignoreControl(Control::Hdr);
        QSignalSpy failed(r.client.get(), &CameraClient::controlFailed);
        QSignalSpy msgs(r.client.get(), &CameraClient::message);
        r.client->setControl(Control::Hdr, 1);
        QCOMPARE(r.client->controlValue(Control::Hdr), std::optional<int>(1));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.first().at(0).value<Control>(), Control::Hdr);
        QCOMPARE(failed.first().at(1).value<FailureKind>(), FailureKind::Refused);
        QVERIFY(failed.first().at(2).toString().contains("hdr at Off"));
        QVERIFY(!msgs.isEmpty() && msgs.last().at(1).toBool());
        QCOMPARE(r.client->controlValue(Control::Hdr), std::optional<int>(0));  // back to the camera's
        QVERIFY(!r.client->isPending(Control::Hdr));
    }

    void failedSettingIsAnError()
    {
        Rig r;
        r.startConnected();
        r.fake->failNextCalls(1, -4);
        QSignalSpy failed(r.client.get(), &CameraClient::controlFailed);
        r.client->setControl(Control::Sharpness, 80);
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.first().at(1).value<FailureKind>(), FailureKind::Error);
        QVERIFY(failed.first().at(2).toString().contains("sharpness"));
        QVERIFY(failed.first().at(2).toString().contains("busy"));
        QCOMPARE(r.client->controlValue(Control::Sharpness), std::optional<int>(50));
    }

    void unsupportedSettingsAreNotSent()
    {
        Rig r;
        ControlCaps none;  // this camera has no hue
        r.fake->setCaps(Control::Hue, none);
        r.startConnected();
        QVERIFY(!r.client->isSupported(Control::Hue));
        QCOMPARE(r.client->controlValue(Control::Hue), std::nullopt);
        QSignalSpy failed(r.client.get(), &CameraClient::controlFailed);
        r.client->setControl(Control::Hue, 10);
        r.client->setControl(Control::LedLevel, 1);  // read only on a Tiny 2
        QCOMPARE(kinds(failed), (QList<FailureKind>{FailureKind::Unsupported, FailureKind::Unsupported}));
        QVERIFY(failed.at(0).at(2).toString().contains("does not have hue"));
        QVERIFY(failed.at(1).at(2).toString().contains("can only be read"));
        QVERIFY(!r.client->isPending(Control::Hue));
        QCOMPARE(r.fake->setterCallCount(), 0);
        // Invalid choices are refused before anything is sent.
        r.client->setControl(Control::ExposureMode, 2);
        QCOMPARE(kinds(failed).last(), FailureKind::Refused);
        QCOMPARE(r.fake->setterCallCount(), 0);
    }

    void workerRefusesWhatTheCameraLacks()
    {
        // The worker checks too (the client's view may be stale).
        auto b = std::make_unique<FakeBackend>();
        FakeBackend *fake = b.get();
        CameraController ctl(std::move(b));
        QSignalSpy done(&ctl, &CameraController::commandFinished);
        ctl.start();
        fake->setCaps(Control::Gain, ControlCaps{});
        Command c;
        c.kind = Command::SetControl;
        c.id = 1;
        c.control = Control::LedLevel;
        c.intValue = 1;
        ctl.execute(c);
        QCOMPARE(done.last().at(1).toBool(), false);
        QCOMPARE(done.last().at(3).toInt(), kUnsupportedCode);
        QVERIFY(done.last().at(2).toString().contains("does not support"));
        c.control = Control::Count;
        ctl.execute(c);
        QCOMPARE(done.last().at(3).toInt(), kUnsupportedCode);
        c.control = Control::ExposureMode;
        c.intValue = 2;  // not a choice
        ctl.execute(c);
        QCOMPARE(done.last().at(1).toBool(), false);
        QCOMPARE(done.last().at(3).toInt(), -5);
        QCOMPARE(fake->setterCallCount(), 0);
        ctl.stop();
    }

    void inactiveSettingsAreExplained()
    {
        Rig r;
        r.startConnected();
        QSignalSpy failed(r.client.get(), &CameraClient::controlFailed);
        QVERIFY(!r.client->controlTakesEffect(Control::FocusPosition));  // autofocus is on
        r.client->setControl(Control::FocusPosition, 40);
        r.client->setControl(Control::Gain, 10);  // automatic exposure
        QCOMPARE(kinds(failed), (QList<FailureKind>{FailureKind::Inactive, FailureKind::Inactive}));
        QVERIFY(failed.at(0).at(2).toString().contains("autofocus"));
        QVERIFY(failed.at(1).at(2).toString().contains("automatic exposure"));
        QCOMPARE(r.fake->setterCallCount(), 0);
        r.client->setControl(Control::ExposureMode, exposure::Manual);
        QTRY_VERIFY(r.client->controlTakesEffect(Control::Gain));
        r.client->setControl(Control::Gain, 10);
        QTRY_COMPARE(r.client->deviceControlValue(Control::Gain), std::optional<int>(10));
    }

    void settingsWorkWhileAsleep()
    {
        Rig r;
        CameraState t = r.fake->truth();
        t.run = RunState::Asleep;
        r.fake->setTruth(t);
        r.startConnected();
        QVERIFY(!r.client->canControl());
        QVERIFY(r.client->canSetControl(Control::AutoSleep));
        r.client->setControl(Control::AutoSleep, 600);
        QTRY_COMPARE(r.client->deviceControlValue(Control::AutoSleep), std::optional<int>(600));
        r.client->setControl(Control::BootMode, int(TrackMode::Group));
        QTRY_COMPARE(r.client->deviceControlValue(Control::BootMode), std::optional<int>(int(TrackMode::Group)));
    }

    // ---- not answering (phase 1 leftover) ----
    void notAnsweringMeansNoControlAndNothingQueued()
    {
        FakeBackend::Options o;
        Rig r(o);
        r.client->setStuckTimeoutMs(150);
        r.startConnected();
        QVERIFY(r.client->canControl());
        r.fake->setLatency(1200);
        r.client->setZoom(2.0);  // the worker is now stuck in this call
        QTRY_VERIFY(!r.client->isResponding());
        QVERIFY(!r.client->canControl());
        QVERIFY(!r.client->canSetControl(Control::Brightness));
        r.fake->clearCalls();
        QSignalSpy msgs(r.client.get(), &CameraClient::message);
        QSignalSpy failed(r.client.get(), &CameraClient::controlFailed);
        r.client->aim(30, 0);
        r.client->setControl(Control::Brightness, 70);
        r.client->setGimbalSpeed(20, 0);
        QVERIFY(!r.client->isGimbalMoving());
        QCOMPARE(kinds(failed), QList<FailureKind>{FailureKind::NotReady});
        QVERIFY(msgs.size() >= 2);
        QVERIFY(msgs.first().at(0).toString().contains("not answering"));
        r.fake->setLatency(0);
        QTRY_VERIFY(r.client->isResponding());
        QTest::qWait(150);
        // Nothing that was asked while it hung reaches the camera afterwards.
        for (const QString &c : r.fake->calls()) QVERIFY2(!c.startsWith("aim") && !c.startsWith("setControl"), qPrintable(c));
    }

    // ---- per-field failure signals ----
    void fieldFailuresAreSignalled()
    {
        FakeBackend::Options o;
        o.reportsFov = true;  // as the Tiny 2 does: a FOV refusal is visible
        Rig r(o, 300);
        CameraState t = r.fake->truth();
        t.mode = TrackMode::Off;  // so an aim is one field, not aim plus tracking
        r.fake->setTruth(t);
        r.startConnected();
        QSignalSpy failed(r.client.get(), &CameraClient::fieldFailed);
        r.fake->ignoreCalls(QStringLiteral("setZoom"));
        r.client->setZoom(3.0);
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.at(0).at(0).value<CameraClient::Field>(), CameraClient::FieldZoom);
        QCOMPARE(failed.at(0).at(1).value<FailureKind>(), FailureKind::Refused);
        QCOMPARE(failed.at(0).at(2).toString(), QStringLiteral("The camera did not change zoom."));

        r.fake->failNextCalls(1, -3);
        r.client->aim(20, 5);
        QTRY_COMPARE(failed.size(), 2);
        QCOMPARE(failed.at(1).at(0).value<CameraClient::Field>(), CameraClient::FieldAim);
        QCOMPARE(failed.at(1).at(1).value<FailureKind>(), FailureKind::Error);
        QVERIFY(failed.at(1).at(2).toString().startsWith("The camera did not move."));

        r.fake->ignoreCalls(QStringLiteral("aim"));
        r.client->aim(-20, 5);
        QTRY_COMPARE(failed.size(), 3);
        QCOMPARE(failed.at(2).at(1).value<FailureKind>(), FailureKind::Refused);
        QVERIFY(failed.at(2).at(2).toString().contains("did not move"));

        r.fake->ignoreCalls(QStringLiteral("setAwake"));
        r.client->setAwake(false);
        QTRY_COMPARE(failed.size(), 4);
        QCOMPARE(failed.at(3).at(0).value<CameraClient::Field>(), CameraClient::FieldRun);
        QCOMPARE(failed.at(3).at(2).toString(), QStringLiteral("The camera did not go to sleep."));

        r.fake->ignoreCalls(QStringLiteral("setFov"));
        r.client->setFov(Fov::Narrow65);
        QTRY_COMPARE(failed.size(), 5);
        // The zoom that goes with a FOV change has no refusal of its own.
        QCOMPARE(failed.at(4).at(0).value<CameraClient::Field>(), CameraClient::FieldFov);
        QTest::qWait(400);
        QCOMPARE(failed.size(), 5);
    }

    void refusedTrackingIsAFieldFailureToo()
    {
        FakeBackend::Options o;
        o.personInView = false;
        Rig r(o, 300);
        r.startConnected();
        QSignalSpy failed(r.client.get(), &CameraClient::fieldFailed);
        r.client->setTrackMode(TrackMode::CloseUp);
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.first().at(0).value<CameraClient::Field>(), CameraClient::FieldMode);
        QCOMPARE(failed.first().at(1).value<FailureKind>(), FailureKind::Refused);
        QVERIFY(failed.first().at(2).toString().contains("needs to see a person"));
    }

    // ---- FOV is a crop the camera reports as zoom ----
    void fovChangesTheReportedZoom()
    {
        FakeBackend::Options o;
        o.reportsFov = true;  // the Tiny 2 reports 86/78/65, or "none" after a zoom of one's own
        Rig r(o);
        r.startConnected();
        QSignalSpy failed(r.client.get(), &CameraClient::fieldFailed);
        r.client->setZoom(1.0);
        QTRY_COMPARE(r.client->deviceState().zoom, 1.0);
        r.client->setFov(Fov::Narrow65);
        // Shown at once, consistently: 65° and the zoom it reads as.
        QCOMPARE(r.client->state().fov, Fov::Narrow65);
        QVERIFY(std::abs(r.client->state().zoom - 1.45) < 1e-9);
        QVERIFY(r.client->isPending(CameraClient::FieldZoom));
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldZoom) && !r.client->isPending(CameraClient::FieldFov));
        QVERIFY(std::abs(r.client->deviceState().zoom - 1.45) < 1e-9);
        QCOMPARE(r.client->deviceState().fov, Fov::Narrow65);
        // A zoom of one's own means no field of view preset is in effect.
        r.client->setZoom(2.0);
        QTRY_COMPARE(r.client->deviceState().fov, Fov::Unknown);
        QVERIFY(failed.isEmpty());
    }

    // ---- gimbal speed ----
    void speedMoveRunsWhileRenewedAndStops()
    {
        Rig r;
        r.startConnected();
        r.client->setTrackMode(TrackMode::Off);
        QTRY_COMPARE(r.client->deviceState().mode, TrackMode::Off);
        const double yaw0 = r.client->deviceState().yaw;
        QSignalSpy stopped(r.client.get(), &CameraClient::gimbalSpeedStopped);
        r.client->setSpeedRenewMs(60);
        r.client->setGimbalSpeed(40, 0);
        QVERIFY(r.client->isGimbalMoving());
        QTRY_COMPARE(r.fake->yawSpeed(), 40.0);
        QTest::qWait(500);  // well past the 200 ms dead-man time: renewals keep it going
        QCOMPARE(r.fake->yawSpeed(), 40.0);
        QVERIFY(stopped.isEmpty());
        QTRY_VERIFY(r.client->deviceState().yaw > yaw0 + 10);
        r.client->stopGimbal();
        QVERIFY(!r.client->isGimbalMoving());
        QTRY_COMPARE(r.fake->yawSpeed(), 0.0);
        QVERIFY(r.fake->calls().contains(QStringLiteral("gimbalStop")));
        QVERIFY(stopped.isEmpty());
        // Speed 0 is a stop; stopping when nothing moves sends nothing.
        r.fake->clearCalls();
        r.client->stopGimbal();
        r.client->setGimbalSpeed(0, 0);
        QTest::qWait(50);
        QCOMPARE(r.fake->setterCallCount(), 0);
    }

    void deadManStopsTheCameraWhenRenewalsStop()
    {
        Rig r;
        r.startConnected();
        r.client->setTrackMode(TrackMode::Off);
        QTRY_COMPARE(r.client->deviceState().mode, TrackMode::Off);
        QSignalSpy stopped(r.client.get(), &CameraClient::gimbalSpeedStopped);
        r.client->setSpeedRenewMs(100000);  // the UI "hangs": no renewals
        r.client->setGimbalSpeed(-30, -10);
        QTRY_COMPARE(r.fake->yawSpeed(), -30.0);
        QTRY_COMPARE_WITH_TIMEOUT(r.fake->yawSpeed(), 0.0, 1000);
        QTRY_COMPARE(stopped.size(), 1);
        QCOMPARE(stopped.first().at(0).toBool(), false);
    }

    void tiltingDownStopsAtTheLimit()
    {
        Rig r;
        CameraState t = r.fake->truth();
        t.mode = TrackMode::Off;
        t.pitch = 40;
        r.fake->setTruth(t);
        r.startConnected();
        QSignalSpy stopped(r.client.get(), &CameraClient::gimbalSpeedStopped);
        QSignalSpy msgs(r.client.get(), &CameraClient::message);
        r.client->setSpeedRenewMs(50);
        r.client->setGimbalSpeed(0, 50);
        QTRY_COMPARE(stopped.size(), 1);
        QCOMPARE(stopped.first().at(0).toBool(), true);
        QVERIFY(!r.client->isGimbalMoving());
        QCOMPARE(r.fake->pitchSpeed(), 0.0);
        QVERIFY2(r.fake->truth().pitch <= kPitchMax + 2.0, qPrintable(QString::number(r.fake->truth().pitch)));
        QVERIFY(msgs.last().at(0).toString().contains("sleep gesture"));
        // Already at the limit: further down does not move at all; up does.
        t = r.fake->truth();
        t.pitch = kPitchMax;
        r.fake->setTruth(t);
        QTRY_COMPARE(r.client->deviceState().pitch, kPitchMax);
        r.client->setGimbalSpeed(0, 20);
        QTRY_COMPARE(stopped.size(), 2);
        QCOMPARE(r.fake->pitchSpeed(), 0.0);
        QCOMPARE(r.fake->truth().pitch, kPitchMax);
        r.client->setGimbalSpeed(0, -20);
        QTRY_COMPARE(r.fake->pitchSpeed(), -20.0);
        r.client->stopGimbal();
        QTRY_COMPARE(r.fake->pitchSpeed(), 0.0);
    }

    // The tilt guard cannot see the tilt: a downward move must not go on blind
    // (renewals would keep it going past the sleep gesture).
    void tiltingDownStopsWhenTheTiltCannotBeRead()
    {
        Rig r;
        CameraState t = r.fake->truth();
        t.mode = TrackMode::Off;
        t.pitch = 20;
        r.fake->setTruth(t);
        r.startConnected();
        QSignalSpy stopped(r.client.get(), &CameraClient::gimbalSpeedStopped);
        r.client->setSpeedRenewMs(50);
        r.client->setGimbalSpeed(0, 10);
        QTRY_COMPARE(r.fake->pitchSpeed(), 10.0);
        r.fake->failReads(true);
        QTRY_COMPARE_WITH_TIMEOUT(r.fake->pitchSpeed(), 0.0, 1000);
        QVERIFY(!stopped.isEmpty());
        QVERIFY(!r.client->isGimbalMoving());
        r.fake->failReads(false);
        // Sideways and upward moves do not depend on the tilt reading.
        r.client->setGimbalSpeed(10, -5);
        QTRY_COMPARE(r.fake->yawSpeed(), 10.0);
        r.client->stopGimbal();
        QTRY_COMPARE(r.fake->yawSpeed(), 0.0);
    }

    // A downward move that starts close to the limit does not start at all:
    // the guard's margin applies from the first moment, on a fresh reading.
    void tiltingDownNearTheLimitDoesNotStart()
    {
        Rig r;
        CameraState t = r.fake->truth();
        t.mode = TrackMode::Off;
        t.pitch = kPitchMax - 0.5;
        r.fake->setTruth(t);
        r.startConnected();
        QSignalSpy stopped(r.client.get(), &CameraClient::gimbalSpeedStopped);
        r.fake->clearCalls();
        r.client->setGimbalSpeed(0, 45);  // 45 deg/s: one guard period is 0.9 deg
        QTRY_COMPARE(stopped.size(), 1);
        QCOMPARE(stopped.first().at(0).toBool(), true);
        for (const QString &c : r.fake->calls()) QVERIFY2(!c.startsWith(QLatin1String("gimbalSpeed")), qPrintable(c));
        QVERIFY(r.fake->truth().pitch <= kPitchMax);
    }

    // The camera stops answering while it turns: the worker gives up on it,
    // but first tells it to stop (nobody renews or stops it afterwards).
    void speedMoveIsStoppedWhenTheCameraIsGivenUp()
    {
        CameraController::Timing tm = Rig::timing();
        tm.failuresBeforeLost = 2;
        tm.speedDeadmanMs = 100000;  // only losing the camera can stop it here
        Rig r({}, 1500, tm);
        CameraState t = r.fake->truth();
        t.mode = TrackMode::Off;
        r.fake->setTruth(t);
        r.startConnected();
        r.client->setGimbalSpeed(20, 0);
        QTRY_COMPARE(r.fake->yawSpeed(), 20.0);
        r.fake->failReads(true);
        QTRY_VERIFY(!r.client->isConnected());
        QTRY_COMPARE_WITH_TIMEOUT(r.fake->yawSpeed(), 0.0, 1000);
    }

    // Hold-to-move must end on the camera's side when the app vanishes: the
    // firmware has no dead-man of its own, so a bare speed command left running
    // turns the camera to its end stop (measured: SIGKILL during `obsbot
    // speed`). Within about a second the camera has to be at rest, a few
    // degrees on, with no stop sent.
    static double restingAfter(FakeBackend *fake, double from)
    {
        QTest::qWait(1000);
        const double a = fake->truth().yaw;
        QTest::qWait(300);
        const double b = fake->truth().yaw;
        if (std::abs(b - a) > 0.2) return 1000.0;  // still turning
        return std::abs(b - from);
    }

    void heldMoveComesToRestWhenTheAppIsGone()
    {
        Rig r;
        CameraState t = r.fake->truth();
        t.mode = TrackMode::Off;
        t.yaw = 0;
        r.fake->setTruth(t);
        r.startConnected();
        r.client->setSpeedRenewMs(60);
        r.client->setGimbalSpeed(30, 0);
        QTRY_VERIFY(r.fake->truth().yaw > 3);
        const double at = r.fake->truth().yaw;
        r.fake->sever();  // SIGKILL: nothing the app sends arrives any more
        const double travel = restingAfter(r.fake, at);
        QVERIFY2(travel < 10.0, qPrintable(QStringLiteral("moved on %1 deg").arg(travel)));
    }

    void heldMoveComesToRestWhenTheWorkerStalls()
    {
        Rig r;
        CameraState t = r.fake->truth();
        t.mode = TrackMode::Off;
        t.yaw = 0;
        r.fake->setTruth(t);
        r.startConnected();
        r.client->setSpeedRenewMs(60);
        r.client->setGimbalSpeed(30, 0);
        QTRY_VERIFY(r.fake->truth().yaw > 3);
        const double at = r.fake->truth().yaw;
        r.fake->setLatency(2500);  // the worker's next camera call hangs
        const double travel = restingAfter(r.fake, at);
        r.fake->setLatency(0);
        r.client->stopGimbal();
        QVERIFY2(travel < 10.0, qPrintable(QStringLiteral("moved on %1 deg").arg(travel)));
    }

    // Near the downward limit the target itself stops at the limit, so a
    // camera left alone there rests at 55 at most.
    void heldTargetsStayInsideTheTiltLimit()
    {
        Rig r;
        CameraState t = r.fake->truth();
        t.mode = TrackMode::Off;
        t.pitch = 50;
        r.fake->setTruth(t);
        r.startConnected();
        r.client->setSpeedRenewMs(60);
        r.client->setGimbalSpeed(0, 40);
        QTRY_VERIFY(r.fake->truth().pitch > 51);
        r.fake->sever();
        QTest::qWait(600);
        QVERIFY(r.fake->truth().pitch <= kPitchMax);
        int moves = 0;
        for (const QString &c : r.fake->calls()) {
            if (!c.startsWith(QLatin1String("gimbalMoveTo:"))) continue;
            ++moves;
            const double pitch = c.section(':', 1).section('@', 0, 0).section(',', 1).toDouble();
            QVERIFY2(pitch <= kPitchMax, qPrintable(c));
        }
        QVERIFY(moves > 0);
    }

    // Without a reading there is no target to give: a new move fails.
    void heldMoveDoesNotStartBlind()
    {
        Rig r;
        CameraState t = r.fake->truth();
        t.mode = TrackMode::Off;
        r.fake->setTruth(t);
        r.startConnected();
        QSignalSpy msgs(r.client.get(), &CameraClient::message);
        r.fake->failReads(true);
        r.fake->clearCalls();
        r.client->setGimbalSpeed(20, 0);
        QTRY_VERIFY(!r.client->isGimbalMoving());
        QTRY_VERIFY(!msgs.isEmpty());
        QVERIFY(msgs.last().at(0).toString().contains("did not move"));
        for (const QString &c : r.fake->calls()) QVERIFY2(!c.startsWith(QLatin1String("gimbalMoveTo")), qPrintable(c));
    }

    void speedWhileTrackingTurnsTrackingOffFirst()
    {
        Rig r;
        r.startConnected();
        QVERIFY(isTracking(r.client->state().mode));
        QSignalSpy msgs(r.client.get(), &CameraClient::message);
        r.client->setGimbalSpeed(10, 0);
        QCOMPARE(r.client->state().mode, TrackMode::Off);
        QVERIFY(msgs.last().at(0).toString().contains("Tracking is off"));
        QTRY_COMPARE(r.fake->truth().mode, TrackMode::Off);
        // The first target: a quarter second ahead at 10 deg/s, the tilt held.
        const QString first = QStringLiteral("gimbalMoveTo:14.5,-6.0@10.0,0.0");
        QTRY_VERIFY2(r.fake->calls().contains(first), qPrintable(r.fake->calls().join(' ')));
        const QStringList calls = r.fake->calls();
        const qsizetype move = calls.indexOf(first);
        QVERIFY(calls.indexOf(QStringLiteral("setTrackMode:Off")) < move);
        r.client->stopGimbal();
        QTRY_COMPARE(r.fake->yawSpeed(), 0.0);
    }

    void aimTakesOverFromSpeedAndFailureStopsRenewals()
    {
        Rig r;
        CameraState t = r.fake->truth();
        t.mode = TrackMode::Off;
        r.fake->setTruth(t);
        r.startConnected();
        r.client->setGimbalSpeed(20, 0);
        QTRY_COMPARE(r.fake->yawSpeed(), 20.0);
        r.client->aim(0, 0);
        QVERIFY(!r.client->isGimbalMoving());
        QTRY_COMPARE(r.fake->yawSpeed(), 0.0);  // the worker stops the move before aiming
        QTRY_VERIFY(std::abs(r.client->deviceState().yaw) < 1.5);
        // A failing speed request ends the renewals and says why.
        QSignalSpy msgs(r.client.get(), &CameraClient::message);
        r.fake->failNextCalls(1, -3);
        r.client->setGimbalSpeed(20, 0);
        QTRY_VERIFY(!r.client->isGimbalMoving());
        QVERIFY(msgs.last().at(0).toString().contains("did not move"));
    }

    // ---- the camera's own presets ----
    void cameraPresetsRoundTrip()
    {
        Rig r;
        CameraState t = r.fake->truth();
        t.mode = TrackMode::Off;
        t.yaw = 30;
        t.pitch = -5;
        t.zoom = 2.0;
        r.fake->setTruth(t);
        r.startConnected();
        QVERIFY(r.client->cameraPresets().isEmpty());
        QCOMPARE(r.client->freeCameraPresetSlot(), 0);
        r.client->saveCameraPreset(0, QStringLiteral("  Desk  "));
        // Pending: shown at once.
        QCOMPARE(r.client->cameraPresets().size(), 1);
        QVERIFY(r.client->isPending(CameraClient::FieldPresets));
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldPresets));
        QCOMPARE(r.client->deviceState().cameraPresets->size(), 1);
        const CameraPreset p = r.client->cameraPresets().first();
        QCOMPARE(p.id, 0);
        QCOMPARE(p.name, QStringLiteral("Desk"));
        QCOMPARE(p.position, (GimbalPosition{30, -5, 2.0}));
        QCOMPARE(r.client->freeCameraPresetSlot(), 1);
        r.client->saveCameraPreset(2, QStringLiteral("Door"));
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldPresets));
        QCOMPARE(r.client->freeCameraPresetSlot(), 1);
        r.client->saveCameraPreset(1, QStringLiteral("Board"));
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldPresets));
        QCOMPARE(r.client->freeCameraPresetSlot(), -1);
        r.client->renameCameraPreset(2, QStringLiteral("Window"));
        QCOMPARE(r.client->cameraPresets().at(2).name, QStringLiteral("Window"));
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldPresets));
        QCOMPARE(r.client->deviceState().cameraPresets->at(2).name, QStringLiteral("Window"));

        // Go to one: the gimbal and zoom move there.
        r.client->aim(-40, 10);
        QTRY_VERIFY(std::abs(r.client->deviceState().yaw + 40) < 1.5);
        r.client->gotoCameraPreset(0);
        QCOMPARE(r.client->state().yaw, 30.0);  // pending target shown
        QTRY_VERIFY(std::abs(r.fake->truth().yaw - 30) < 1e-9);
        QCOMPARE(r.fake->truth().zoom, 2.0);

        r.client->deleteCameraPreset(1);
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldPresets));
        QCOMPARE(r.client->cameraPresets().size(), 2);
        QCOMPARE(r.client->freeCameraPresetSlot(), 1);
    }

    void cameraPresetMistakes()
    {
        Rig r(FakeBackend::Options{}, 300);
        r.startConnected();
        QSignalSpy failed(r.client.get(), &CameraClient::fieldFailed);
        r.client->saveCameraPreset(kCameraPresetSlots, QStringLiteral("x"));
        r.client->saveCameraPreset(-1, QStringLiteral("x"));
        r.client->renameCameraPreset(1, QStringLiteral("nothing there"));
        r.client->gotoCameraPreset(2);
        QCOMPARE(failed.size(), 4);
        QCOMPARE(failed.at(0).at(0).value<CameraClient::Field>(), CameraClient::FieldPresets);
        QCOMPARE(failed.at(3).at(0).value<CameraClient::Field>(), CameraClient::FieldAim);
        QCOMPARE(r.fake->setterCallCount(), 0);
        // The camera takes the command but keeps its list: a refusal.
        r.fake->ignoreCalls(QStringLiteral("storePreset"));
        r.client->saveCameraPreset(0, QStringLiteral("Desk"));
        QTRY_COMPARE(failed.size(), 5);
        QCOMPARE(failed.at(4).at(1).value<FailureKind>(), FailureKind::Refused);
        QVERIFY(r.client->cameraPresets().isEmpty());
    }

    void gotoPresetWhileTrackingTurnsTrackingOff()
    {
        Rig r;
        r.startConnected();
        r.client->saveCameraPreset(0, QStringLiteral("Desk"));
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldPresets));
        QVERIFY(isTracking(r.client->deviceState().mode));
        r.client->gotoCameraPreset(0);
        QCOMPARE(r.client->state().mode, TrackMode::Off);
        QTRY_COMPARE(r.fake->truth().mode, TrackMode::Off);
        QTRY_VERIFY(r.fake->calls().contains(QStringLiteral("gotoPreset:0")));
        const QStringList calls = r.fake->calls();
        QVERIFY(calls.indexOf(QStringLiteral("setTrackMode:Off")) >= 0);
        QVERIFY(calls.indexOf(QStringLiteral("setTrackMode:Off")) < calls.indexOf(QStringLiteral("gotoPreset:0")));
    }

    // ---- boot position ----
    void bootPositionRoundTrip()
    {
        Rig r(FakeBackend::Options{}, 300);
        CameraState t = r.fake->truth();
        t.mode = TrackMode::Off;
        t.yaw = -12;
        t.pitch = 8;
        t.zoom = 1.5;
        r.fake->setTruth(t);
        r.startConnected();
        QCOMPARE(r.client->bootPosition(), std::optional<GimbalPosition>(GimbalPosition{}));
        r.client->setBootPositionHere();
        QCOMPARE(r.client->bootPosition(), std::optional<GimbalPosition>(GimbalPosition{-12, 8, 1.5}));
        QVERIFY(r.client->isPending(CameraClient::FieldBootPosition));
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldBootPosition));
        QCOMPARE(r.fake->truth().bootPosition, std::optional<GimbalPosition>(GimbalPosition{-12, 8, 1.5}));
        r.client->aim(20, 0);
        QTRY_VERIFY(std::abs(r.client->deviceState().yaw - 20) < 1.5);
        r.client->gotoBootPosition();
        QTRY_VERIFY(std::abs(r.client->deviceState().yaw + 12) < 1.5);
        QCOMPARE(r.fake->truth().zoom, 1.5);
        r.client->resetBootPosition();
        QTRY_COMPARE(r.client->bootPosition(), std::optional<GimbalPosition>(GimbalPosition{}));
        // Exact values, kept inside the gimbal's range.
        r.client->setBootPosition({45, 0, 1.4});
        QCOMPARE(r.client->bootPosition(), std::optional<GimbalPosition>(GimbalPosition{45, 0, 1.4}));
        QTRY_COMPARE(r.fake->truth().bootPosition, std::optional<GimbalPosition>(GimbalPosition{45, 0, 1.4}));
        r.client->setBootPosition({0, 500, 9});
        QCOMPARE(r.client->bootPosition()->pitch, kPitchMax);
        QCOMPARE(r.client->bootPosition()->zoom, 4.0);
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldBootPosition));
        // Refused: reported for the boot position field.
        QSignalSpy failed(r.client.get(), &CameraClient::fieldFailed);
        r.fake->ignoreCalls(QStringLiteral("setBootPosition"));
        r.client->setBootPositionHere();
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.first().at(0).value<CameraClient::Field>(), CameraClient::FieldBootPosition);
        QCOMPARE(failed.first().at(1).value<FailureKind>(), FailureKind::Refused);
    }

    void backendWithoutTheNewFeatures()
    {
        // A backend that implements only the phase 1 calls: the interface's
        // defaults say "unsupported" and the app copes.
        struct Basic : ICameraBackend {
            void start(DevicesChanged) override {}
            void stop() override {}
            std::optional<DeviceInfo> findDevice() override
            {
                DeviceInfo i;
                i.serial = QStringLiteral("BASIC");
                return i;
            }
            Result readStatus(CameraState &s) override
            {
                s.run = RunState::Awake;
                s.mode = TrackMode::Off;
                s.zoomKnown = true;
                s.zoom = 1.0;
                return {};
            }
            Result readGimbal(double &y, double &p) override
            {
                y = p = 0;
                return {};
            }
            Result setTrackMode(TrackMode) override { return {}; }
            Result setZoom(double) override { return {}; }
            Result setAutoZoom(bool) override { return {}; }
            Result setFov(Fov) override { return {}; }
            Result aim(double, double) override { return {}; }
            Result recentre() override { return {}; }
            Result setAwake(bool) override { return {}; }
        };
        Basic b;
        ControlCapsArray caps;
        caps[0].supported = true;
        b.readCapabilities(caps);
        QVERIFY(!caps[0].supported);
        CameraState st;
        QCOMPARE(b.readControls(allControlSet(), st).code, kUnsupportedCode);
        QCOMPARE(b.setControl(Control::Hdr, 1).code, kUnsupportedCode);
        QCOMPARE(b.gimbalMoveTo(1, 1, 1, 1).code, kUnsupportedCode);
        QCOMPARE(b.gimbalStop().code, kUnsupportedCode);
        QList<CameraPreset> l;
        QCOMPARE(b.readCameraPresets(l).code, kUnsupportedCode);
        QCOMPARE(b.storeCameraPreset({}).code, kUnsupportedCode);
        QCOMPARE(b.deleteCameraPreset(0).code, kUnsupportedCode);
        QCOMPARE(b.renameCameraPreset(0, {}).code, kUnsupportedCode);
        QCOMPARE(b.gotoCameraPreset(0).code, kUnsupportedCode);
        GimbalPosition g;
        QCOMPARE(b.readBootPosition(g).code, kUnsupportedCode);
        QCOMPARE(b.setBootPosition({}).code, kUnsupportedCode);
        QCOMPARE(b.gotoBootPosition().code, kUnsupportedCode);
        QCOMPARE(b.resetBootPosition().code, kUnsupportedCode);

        CameraClient c(std::make_unique<Basic>());
        c.setControllerTiming(Rig::timing());
        c.start();
        QTRY_VERIFY(c.isConnected());
        QTest::qWait(150);
        QVERIFY(c.canControl());
        for (Control k : allControls()) QVERIFY(!c.isSupported(k));
        QVERIFY(!c.cameraPresetsKnown());
        QCOMPARE(c.bootPosition(), std::nullopt);
        QSignalSpy failed(&c, &CameraClient::fieldFailed);
        c.setGimbalSpeed(10, 0);
        QTRY_VERIFY(!c.isGimbalMoving());  // refused: renewals stop
        c.setBootPositionHere();
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.first().at(1).value<FailureKind>(), FailureKind::Unsupported);
    }

    // A change held back by the HDR interval waits longer than the time a
    // setting gets to be confirmed. The wait must not count against it: the
    // camera then gets the full time after the write to report the value.
    void heldBackChangeIsNotCalledRefused()
    {
        CameraController::Timing t = Rig::timing();
        t.settingIntervalScale = 600.0 / controlMinIntervalMs(Control::Hdr);
        FakeBackend::Options o;
        o.controlReadbackLagMs = 150;
        Rig r(o, 300, t);
        r.startConnected();
        QSignalSpy failed(r.client.get(), &CameraClient::controlFailed);
        QSignalSpy confirmed(r.client.get(), &CameraClient::controlConfirmed);
        r.client->setControl(Control::Hdr, 1);
        QTRY_COMPARE(confirmed.size(), 1);
        r.client->setControl(Control::Hdr, 0);  // waits ~600 ms, twice the 300 ms hold
        QTRY_COMPARE_WITH_TIMEOUT(confirmed.size(), 2, 3000);
        QVERIFY2(failed.isEmpty(), failed.isEmpty() ? "" : qPrintable(failed.first().at(2).toString()));
        QCOMPARE(r.client->controlValue(Control::Hdr), std::optional<int>(0));
        // A real refusal is still reported, a hold time after the write.
        r.fake->ignoreControl(Control::Brightness);
        r.client->setControl(Control::Brightness, 10);
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.first().at(1).value<FailureKind>(), FailureKind::Refused);
    }

    void hdrSwitchesAreSpacedOut()
    {
        // Regression (measured on a Tiny 2): HDR switched back within 3 s was
        // read back as switched and then undone by the camera. The worker now
        // waits out the interval; here it is scaled down to 400 ms.
        CameraController::Timing t = Rig::timing();
        t.settingIntervalScale = 400.0 / controlMinIntervalMs(Control::Hdr);
        Rig r(FakeBackend::Options{}, 1500, t);
        r.startConnected();
        QCOMPARE(controlMinIntervalMs(Control::Hdr), 3000);
        QCOMPARE(controlMinIntervalMs(Control::Brightness), 0);
        r.client->setControl(Control::Hdr, 1);
        QTRY_COMPARE(r.fake->truth().controls[size_t(Control::Hdr)], std::optional<int>(1));
        QElapsedTimer since;
        since.start();
        r.client->setControl(Control::Hdr, 0);
        r.client->setControl(Control::Brightness, 70);  // other settings are not held up
        QTRY_COMPARE(r.fake->truth().controls[size_t(Control::Brightness)], std::optional<int>(70));
        QCOMPARE(r.fake->truth().controls[size_t(Control::Hdr)], std::optional<int>(1));
        QVERIFY(r.client->isPending(Control::Hdr));
        QCOMPARE(r.client->controlValue(Control::Hdr), std::optional<int>(0));
        QTRY_COMPARE(r.fake->truth().controls[size_t(Control::Hdr)], std::optional<int>(0));
        QVERIFY2(since.elapsed() >= 300, qPrintable(QString::number(since.elapsed())));
        QTRY_VERIFY(!r.client->isPending(Control::Hdr));
        // Several changes while one waits: the 0 in between is never sent.
        r.fake->clearCalls();
        for (int v : {1, 0, 1}) r.client->setControl(Control::Hdr, v);
        QTRY_COMPARE(r.client->deviceControlValue(Control::Hdr), std::optional<int>(1));
        QTest::qWait(600);
        const QStringList calls = r.fake->calls();
        QVERIFY(!calls.isEmpty() && calls.size() <= 2);
        for (const QString &c : calls) QCOMPARE(c, QStringLiteral("setControl:hdr=1"));
        QCOMPARE(r.fake->truth().controls[size_t(Control::Hdr)], std::optional<int>(1));
    }

    void hdrWaitIsVisibleToTheUi()
    {
        // The UI says "waiting" while the worker holds an HDR switch back.
        CameraController::Timing t = Rig::timing();
        t.settingIntervalScale = 600.0 / controlMinIntervalMs(Control::Hdr);
        Rig r(FakeBackend::Options{}, 1500, t);
        r.startConnected();
        QCOMPARE(r.client->controlWaitMs(Control::Hdr), 0);
        r.client->setControl(Control::Hdr, 1);
        QVERIFY(r.client->controlWaitMs(Control::Hdr) <= 0);  // the first switch goes at once
        QTRY_VERIFY(!r.client->isPending(Control::Hdr));
        r.client->setControl(Control::Hdr, 0);
        QTRY_VERIFY(r.client->controlWaitMs(Control::Hdr) > 0);  // sent after the first finished
        const int w = r.client->controlWaitMs(Control::Hdr);
        QVERIFY2(w > 300 && w <= 600, qPrintable(QString::number(w)));
        QTest::qWait(150);
        QVERIFY(r.client->controlWaitMs(Control::Hdr) < w);  // counts down
        QTRY_VERIFY(!r.client->isPending(Control::Hdr));
        QCOMPARE(r.client->controlWaitMs(Control::Hdr), 0);
        // Other settings never wait.
        r.client->setControl(Control::Brightness, 60);
        r.client->setControl(Control::Brightness, 61);
        QTRY_VERIFY(r.client->isPending(Control::Brightness));
        QCOMPARE(r.client->controlWaitMs(Control::Brightness), 0);
    }

    void restoredPresetIsExact()
    {
        Rig r;
        r.startConnected();
        CameraPreset p{1, QStringLiteral("  Desk "), {-33.5, 12.25, 2.5}};
        r.client->restoreCameraPreset(p);
        QVERIFY(r.client->isPending(CameraClient::FieldPresets));
        QCOMPARE(r.client->cameraPresets().size(), 1);
        QCOMPARE(r.client->cameraPresets().first().name, QStringLiteral("Desk"));
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldPresets));
        const QList<CameraPreset> l = r.client->cameraPresets();
        QCOMPARE(l.size(), 1);
        QCOMPARE(l.first().id, 1);
        QCOMPARE(l.first().position.yaw, -33.5);
        QCOMPARE(l.first().position.pitch, 12.25);
        QCOMPARE(l.first().position.zoom, 2.5);
        // Out of range values are clamped like an aim; a bad slot is refused.
        r.client->restoreCameraPreset({0, QString(), {500, 90, 9}});
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldPresets));
        QCOMPARE(r.client->cameraPresets().first().position, (GimbalPosition{kYawMax, kPitchMax, kZoomMax}));
        QSignalSpy failed(r.client.get(), &CameraClient::fieldFailed);
        r.client->restoreCameraPreset({kCameraPresetSlots, QString(), {}});
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed.first().at(1).value<FailureKind>(), FailureKind::Refused);
    }

    void unsupportedPresetsAreReported()
    {
        // A backend without presets (the interface's defaults).
        struct Minimal : FakeBackend {
            Result readCameraPresets(QList<CameraPreset> &) override { return Result::unsupported(); }
            Result storeCameraPreset(const CameraPreset &) override { return Result::unsupported(); }
            Result gimbalMoveTo(double, double, double, double) override { return Result::unsupported(); }
        };
        auto b = std::make_unique<Minimal>();
        CameraClient c(std::move(b));
        CameraController::Timing t = Rig::timing();
        c.setControllerTiming(t);
        c.start();
        QTRY_VERIFY(c.isConnected());
        QTest::qWait(50);
        QVERIFY(!c.cameraPresetsKnown());
        QSignalSpy failed(&c, &CameraClient::fieldFailed);
        c.saveCameraPreset(0, QStringLiteral("x"));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.first().at(1).value<FailureKind>(), FailureKind::Unsupported);
        QVERIFY(failed.first().at(2).toString().contains("does not support"));
    }
};

QTEST_GUILESS_MAIN(TestFeatures)
#include "test_features.moc"
