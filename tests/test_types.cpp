#include "CameraTypes.h"
#include "Command.h"

#include <QtTest>
#include <cmath>

using namespace obsbot;

class TestTypes : public QObject {
    Q_OBJECT
private slots:
    // Any Qt warning is a failure unless a test expects it.
    void init() { QTest::failOnWarning(); }
    void zoomRatioMapsToOneToFour()
    {
        QCOMPARE(zoomFromRatio(0), 1.0);
        QCOMPARE(zoomFromRatio(100), 4.0);
        QVERIFY(std::abs(zoomFromRatio(13) - 1.39) < 1e-9);
        QCOMPARE(zoomFromRatio(-5), 1.0);
        QCOMPARE(zoomFromRatio(250), 4.0);
    }
    void normalisedZoomIsOneToTwo()
    {
        QCOMPARE(normalisedZoom(1.0), 1.0);
        QCOMPARE(normalisedZoom(4.0), 2.0);
        QCOMPARE(normalisedZoom(2.5), 1.5);
        QCOMPARE(normalisedZoom(9.0), 2.0);
        QCOMPARE(normalisedZoom(0.0), 1.0);
    }
    void clampsHandleNaNAndRange()
    {
        QCOMPARE(clampZoom(std::nan("")), kZoomMin);
        QCOMPARE(clampYaw(std::nan("")), 0.0);
        QCOMPARE(clampPitch(std::nan("")), 0.0);
        QCOMPARE(clampYaw(500), kYawMax);
        QCOMPARE(clampPitch(-500), kPitchMin);
    }
    void modeRoundTrip_data()
    {
        QTest::addColumn<int>("mode");
        for (TrackMode m : {TrackMode::Off, TrackMode::FullBody, TrackMode::UpperBody, TrackMode::CloseUp,
                            TrackMode::Headless, TrackMode::LowerBody, TrackMode::Group, TrackMode::Hand,
                            TrackMode::Whiteboard, TrackMode::Desk})
            QTest::newRow(qPrintable(trackModeLabel(m))) << int(m);
    }
    void modeRoundTrip()
    {
        QFETCH(int, mode);
        const SdkMode s = toSdkMode(TrackMode(mode));
        QCOMPARE(int(fromSdkMode(s.mode, s.sub)), mode);
    }
    void sdkModeNumbers()
    {
        QCOMPARE(toSdkMode(TrackMode::UpperBody), (SdkMode{2, 1}));
        QCOMPARE(toSdkMode(TrackMode::Group), (SdkMode{1, 0}));
        QCOMPARE(toSdkMode(TrackMode::Unknown), (SdkMode{0, 0}));
        QCOMPARE(fromSdkMode(6, 0), TrackMode::Switching);
        QCOMPARE(fromSdkMode(42, 0), TrackMode::Unknown);
        QCOMPARE(fromSdkMode(2, 99), TrackMode::FullBody);
    }
    void trackingPredicates()
    {
        QVERIFY(!isTracking(TrackMode::Off));
        QVERIFY(!isTracking(TrackMode::Unknown));
        QVERIFY(isTracking(TrackMode::UpperBody));
        QVERIFY(isTracking(TrackMode::Switching));
        QVERIFY(isSelectable(TrackMode::Desk));
        QVERIFY(!isSelectable(TrackMode::Switching));
        QVERIFY(!isSelectable(TrackMode::Off));
        // Values from outside the enum (a corrupt settings file) are neither.
        QVERIFY(!isSelectable(TrackMode(99)));
        QVERIFY(!isSelectable(TrackMode(-1)));
        QVERIFY(!isTracking(TrackMode(99)));
    }
    void labelsAreEnglishAndNonEmpty()
    {
        for (int m = int(TrackMode::Unknown); m <= int(TrackMode::Switching); ++m)
            QVERIFY(!trackModeLabel(TrackMode(m)).isEmpty());
        QCOMPARE(runStateLabel(RunState::Asleep), QStringLiteral("Asleep"));
        QCOMPARE(runStateLabel(RunState::Awake), QStringLiteral("Awake"));
        QCOMPARE(runStateLabel(RunState::Privacy), QStringLiteral("Privacy"));
        QCOMPARE(runStateLabel(RunState::Unknown), QStringLiteral("Unknown"));
        QCOMPARE(fovLabel(Fov::Medium78), QStringLiteral("78°"));
        QCOMPARE(fovLabel(Fov::Unknown), QStringLiteral("—"));
    }
    void fovCycles()
    {
        QCOMPARE(nextFov(Fov::Unknown), Fov::Wide86);
        QCOMPARE(nextFov(Fov::Wide86), Fov::Medium78);
        QCOMPARE(nextFov(Fov::Medium78), Fov::Narrow65);
        QCOMPARE(nextFov(Fov::Narrow65), Fov::Wide86);
    }
    void commandChannels()
    {
        Command c;
        c.kind = Command::Aim;
        QCOMPARE(c.channel(), Command::ChGimbal);
        c.kind = Command::Recentre;
        QCOMPARE(c.channel(), Command::ChGimbal);
        c.kind = Command::SetZoom;
        QCOMPARE(c.channel(), Command::ChZoom);
        c.kind = Command::SetTrackMode;
        QCOMPARE(c.channel(), Command::ChMode);
        c.kind = Command::SetAwake;
        QCOMPARE(c.channel(), Command::ChRun);
        c.kind = Command::SetFov;
        QCOMPARE(c.channel(), Command::ChFov);
        c.kind = Command::SetAutoZoom;
        QCOMPARE(c.channel(), Command::ChAutoZoom);
        c.kind = Command::Refresh;
        QCOMPARE(c.channel(), Command::ChRefresh);
    }
};

QTEST_GUILESS_MAIN(TestTypes)
#include "test_types.moc"
