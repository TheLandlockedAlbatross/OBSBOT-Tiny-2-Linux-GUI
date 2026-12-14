#include "SdkStatusMapping.h"

#include <QtTest>
#include <cstring>

using namespace obsbot;

class TestSdkMapping : public QObject {
    Q_OBJECT
private slots:
    // Any Qt warning is a failure unless a test expects it.
    void init() { QTest::failOnWarning(); }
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
        // FovTypeNull follows a zoom request (measured on a Tiny 2): no field
        // of view preset is in effect, whatever the app set before.
        QVERIFY(!s.fovReported);
        QCOMPARE(s.fov, Fov::Unknown);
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
        QVERIFY(!sdk::isSupported(ObsbotProdTiny2Lite));  // different USB id; not driven
        QVERIFY(!sdk::isSupported(ObsbotProdTinySE));
        QVERIFY(!sdk::isSupported(ObsbotProdMeet));
    }
    void selectionIsByIdentityNotListOrder()
    {
        using C = sdk::DeviceCandidate;
        const std::vector<C> list = {
            {QStringLiteral("MEET0000000001"), ObsbotProdMeet, true},
            {QStringLiteral("TINY2000000009"), ObsbotProdTiny2, true},
            {QStringLiteral("TINY2000000003"), ObsbotProdTiny2, true},
            {QStringLiteral("TINY2000000001"), ObsbotProdTiny2, false},  // not ready yet
        };
        // Nothing in use: the ready Tiny 2 with the lowest serial, wherever it is listed.
        QCOMPARE(sdk::selectDevice(list, {}), 2);
        std::vector<C> reversed(list.rbegin(), list.rend());
        QCOMPARE(reversed[size_t(sdk::selectDevice(reversed, {}))].serial, QStringLiteral("TINY2000000003"));
        // The camera in use is kept while it is listed, even if another sorts first.
        QCOMPARE(sdk::selectDevice(list, QStringLiteral("TINY2000000009")), 1);
        // ...but never a camera of another kind, even under a remembered serial.
        QCOMPARE(sdk::selectDevice(list, QStringLiteral("MEET0000000001")), 2);
        // Gone: pick again.
        QCOMPARE(sdk::selectDevice(list, QStringLiteral("GONE")), 2);
        QCOMPARE(sdk::selectDevice({{QStringLiteral("X"), ObsbotProdTiny2Lite, true}}, {}), -1);
        QCOMPARE(sdk::selectDevice({}, {}), -1);
    }
};

QTEST_GUILESS_MAIN(TestSdkMapping)
#include "test_sdkmapping.moc"
