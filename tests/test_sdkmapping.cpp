#include "SdkStatusMapping.h"

#include <QtTest>
#include <cstring>

using namespace obsbot;

class TestSdkMapping : public QObject {
    Q_OBJECT
private slots:
    void tinyStatusMaps()
    {
        Device::CameraStatus st;
        std::memset(&st, 0, sizeof(st));
        st.tiny.ai_target = 37;  // really the struct length on a Tiny 2
        st.tiny.dev_status = Device::DevStatusRun;
        st.tiny.ai_mode = Device::AiWorkModeHuman;
        st.tiny.ai_sub_mode = Device::AiSubModeUpperBody;
        st.tiny.zoom_ratio = 13;
        st.tiny.fov = Device::FovTypeNull;
        st.tiny.auto_sleep_time = 0;
        CameraState s;
        s.fov = Fov::Medium78;  // set earlier by the app
        sdk::applyTinyStatus(st, s);
        QCOMPARE(s.run, RunState::Awake);
        QCOMPARE(s.mode, TrackMode::UpperBody);
        QVERIFY(s.zoomKnown);
        QVERIFY(std::abs(s.zoom - 1.39) < 1e-9);
        QVERIFY(!s.fovReported);
        QCOMPARE(s.fov, Fov::Medium78);  // kept: the camera did not report one
        QCOMPARE(s.autoSleepSeconds, 0);

        st.tiny.fov = Device::FovType65;
        st.tiny.dev_status = Device::DevStatusSleep;
        st.tiny.ai_mode = Device::AiWorkModeNone;
        sdk::applyTinyStatus(st, s);
        QVERIFY(s.fovReported);
        QCOMPARE(s.fov, Fov::Narrow65);
        QCOMPARE(s.run, RunState::Asleep);
        QCOMPARE(s.mode, TrackMode::Off);
    }
    void runStates()
    {
        QCOMPARE(sdk::runStateFromSdk(Device::DevStatusPrivacy), RunState::Privacy);
        QCOMPARE(sdk::runStateFromSdk(-1), RunState::Unknown);
        QCOMPARE(sdk::runStateFromSdk(0), RunState::Unknown);
    }
    void fovBothWays()
    {
        for (Fov f : {Fov::Wide86, Fov::Medium78, Fov::Narrow65}) QCOMPARE(sdk::fovFromSdk(sdk::fovToSdk(f)), f);
        QCOMPARE(sdk::fovToSdk(Fov::Unknown), Device::FovType86);
        QCOMPARE(sdk::fovFromSdk(3), Fov::Unknown);
    }
    void models()
    {
        QCOMPARE(sdk::modelName(ObsbotProdTiny2), QStringLiteral("OBSBOT Tiny 2"));
        QCOMPARE(sdk::modelName(ObsbotProdTiny2Lite), QStringLiteral("OBSBOT Tiny 2 Lite"));
        QCOMPARE(sdk::modelName(ObsbotProdTiny), QStringLiteral("OBSBOT Tiny"));
        QCOMPARE(sdk::modelName(ObsbotProdTiny4k), QStringLiteral("OBSBOT Tiny 4K"));
        QCOMPARE(sdk::modelName(ObsbotProdTinySE), QStringLiteral("OBSBOT Tiny SE"));
        QCOMPARE(sdk::modelName(ObsbotProdTiny3), QStringLiteral("OBSBOT Tiny 3"));
        QCOMPARE(sdk::modelName(ObsbotProdTiny3Lite), QStringLiteral("OBSBOT Tiny 3 Lite"));
        QCOMPARE(sdk::modelName(ObsbotProdMeet), QStringLiteral("OBSBOT camera"));
        QVERIFY(sdk::isSupported(ObsbotProdTiny2));
        QVERIFY(sdk::isSupported(ObsbotProdTiny2Lite));
        QVERIFY(!sdk::isSupported(ObsbotProdMeet));
    }
};

QTEST_GUILESS_MAIN(TestSdkMapping)
#include "test_sdkmapping.moc"
