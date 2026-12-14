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

    void statusSettingsMap()
    {
        Device::CameraStatus st;
        std::memset(&st, 0, sizeof(st));
        auto &t = st.tiny;
        t.hdr = 1;
        t.face_auto_focus = 1;
        t.voice_ctrl = 0x7f & ~(1 << 3);  // all but "unlock" (bit 3)
        t.voice_ctrl_language = 1;
        t.voice_ctrl_zoom = 33;
        t.boot_mode = 0x20;
        t.auto_sleep_time = -1;  // never negative in the app
        t.sleep_micro = 1;
        t.audio_auto_gain = 1;
        t.noise_cancellation = 1;
        t.led_brightness_level = 3;
        t.bg_img_idx = 2;
        t.bg_img_mirror = 1;
        t.vertical = 0;
        t.fps = 60;
        CameraState s;
        sdk::applyTinyStatus(st, s);
        auto v = [&s](Control c) { return s.controls[size_t(c)]; };
        QCOMPARE(v(Control::Hdr), std::optional<int>(1));
        QCOMPARE(v(Control::FaceExposure), std::optional<int>(0));
        QCOMPARE(v(Control::FaceFocus), std::optional<int>(1));
        QCOMPARE(v(Control::MirrorImage), std::optional<int>(0));
        QCOMPARE(v(Control::VoiceHiTiny), std::optional<int>(1));
        QCOMPARE(v(Control::VoiceUnlock), std::optional<int>(0));
        QCOMPARE(v(Control::VoicePreset), std::optional<int>(1));
        QCOMPARE(v(Control::VoiceLanguage), std::optional<int>(1));
        QCOMPARE(v(Control::VoiceZoomFactor), std::optional<int>(33));
        QCOMPARE(v(Control::BootMode), std::optional<int>(int(TrackMode::FullBody)));
        QCOMPARE(v(Control::AutoSleep), std::optional<int>(0));
        QCOMPARE(v(Control::SleepMicrophone), std::optional<int>(1));
        QCOMPARE(v(Control::AudioAutoGain), std::optional<int>(1));
        QCOMPARE(v(Control::NoiseCancellation), std::optional<int>(1));
        QCOMPARE(v(Control::LedLevel), std::optional<int>(3));
        QCOMPARE(v(Control::SleepBackground), std::optional<int>(2));
        QCOMPARE(v(Control::SleepBackgroundMirror), std::optional<int>(1));
        QCOMPARE(v(Control::Orientation), std::optional<int>(0));
        QCOMPARE(v(Control::FrameRate), std::optional<int>(60));
        // Every status-block setting is filled, nothing else.
        for (Control c : allControls())
            QCOMPARE(s.controls[size_t(c)].has_value(), controlSpec(c).source == ControlSource::SdkStatus);
    }

    void aiSettingsMap()
    {
        Device::AiStatus ai;
        std::memset(&ai, 0, sizeof(ai));
        ai.v_track_landscape = Device::AiVerticalTrackType(2);
        ai.gesture_target = 1;
        ai.gesture_zoom = 1;
        ai.gesture_dynamic_zoom = 0;
        ai.gesture_mirror = 1;
        ai.gesture_zoom_factor = 2.0f;
        ai.hand_track_type = Device::AiHandTrackLeft;
        ai.ai_zone_track = 1;
        ai.yaw_reverse = 1;
        ControlValues v{};
        sdk::applyAiStatus(ai, controlsFrom(ControlSource::SdkAiStatus), v);
        QCOMPARE(v[size_t(Control::TrackingSpeed)], std::optional<int>(trackspeed::Motion));
        QCOMPARE(v[size_t(Control::GestureSelect)], std::optional<int>(1));
        QCOMPARE(v[size_t(Control::GestureDynamicZoom)], std::optional<int>(0));
        QCOMPARE(v[size_t(Control::GestureDynamicZoomMirror)], std::optional<int>(1));
        QCOMPARE(v[size_t(Control::GestureZoomFactor)], std::optional<int>(200));
        QCOMPARE(v[size_t(Control::HandSide)], std::optional<int>(1));
        QCOMPARE(v[size_t(Control::ZoneTracking)], std::optional<int>(1));
        QCOMPARE(v[size_t(Control::YawReverse)], std::optional<int>(1));
        // Only what was asked for.
        ControlValues only{};
        ControlSet one;
        one.set(size_t(Control::YawReverse));
        sdk::applyAiStatus(ai, one, only);
        QCOMPARE(only[size_t(Control::YawReverse)], std::optional<int>(1));
        QVERIFY(!only[size_t(Control::GestureSelect)]);
    }

    void capsForTheSdkSide()
    {
        ControlCapsArray caps{};
        sdk::tiny2SdkCaps(caps);
        QVERIFY(caps[size_t(Control::Hdr)].writable);
        QVERIFY(caps[size_t(Control::LedLevel)].supported && !caps[size_t(Control::LedLevel)].writable);
        QVERIFY(!caps[size_t(Control::Brightness)].supported);  // V4L2's job
    }

    void bootModeByte()
    {
        // Measured on a Tiny 2.
        QCOMPARE(sdk::bootModeFromByte(0x00), TrackMode::Off);
        QCOMPARE(sdk::bootModeFromByte(0x10), TrackMode::Group);
        QCOMPARE(sdk::bootModeFromByte(0x20), TrackMode::FullBody);
        QCOMPARE(sdk::bootModeFromByte(0x21), TrackMode::UpperBody);
        for (TrackMode m : {TrackMode::Off, TrackMode::Group, TrackMode::FullBody, TrackMode::UpperBody,
                            TrackMode::CloseUp, TrackMode::Desk, TrackMode::Whiteboard})
            QCOMPARE(sdk::bootModeFromByte(sdk::bootModeToByte(m)), m);
        QCOMPARE(sdk::bootModeToByte(TrackMode::UpperBody), 0x21);
    }

    void speedSigns()
    {
        // Measured: pan +20 turns toward negative yaw; pitch + looks down.
        const auto s = sdk::sdkGimbalSpeed(20, 10);
        QCOMPARE(s.pan, -20.0);
        QCOMPARE(s.pitch, 10.0);
        QCOMPARE(sdk::sdkGimbalSpeed(-999, 999).pan, kGimbalSpeedMax);
        QCOMPARE(sdk::sdkGimbalSpeed(-999, 999).pitch, kGimbalSpeedMax);
    }

    void presetRecords()
    {
        CameraPreset p{2, QStringLiteral("Desk"), {30.5, -5, 2.0}};
        const Device::PresetPosInfo r = sdk::presetToSdk(p);
        QCOMPARE(int(r.id), 2);
        QCOMPARE(r.name_len, 4);
        QCOMPARE(QByteArray(r.name, 4), QByteArray("Desk"));
        QCOMPARE(r.roll, 0.0f);
        QCOMPARE(sdk::presetFromSdk(r, QStringLiteral("Desk")), p);
        // A zoom outside 1..4 is never passed on.
        p.position.zoom = 9;
        QCOMPARE(sdk::presetToSdk(p).zoom, 4.0f);
        QCOMPARE(sdk::positionFromSdk(sdk::presetToSdk(p)).zoom, 4.0);
    }

    void presetNames()
    {
        Device::DevDataArray a;
        std::memset(&a, 0, sizeof(a));
        const QByteArray utf = QStringLiteral("Bühne").toUtf8();
        std::memcpy(a.data_int8, utf.data(), size_t(utf.size()));
        a.len = int(utf.size());
        QCOMPARE(sdk::nameFromSdk(a), QStringLiteral("Bühne"));
        a.len = 2;  // only what the length says
        QCOMPARE(sdk::nameFromSdk(a), QStringLiteral("B"));  // and no half character
        a.len = 100000;  // a bad length never reads past the buffer; stops at the terminator
        QCOMPARE(sdk::nameFromSdk(a), QStringLiteral("Bühne"));
        a.len = -4;
        QCOMPARE(sdk::nameFromSdk(a), QString());

        QCOMPARE(sdk::nameToSdk(QStringLiteral("  Desk ")), std::string("Desk"));
        const QString longAscii(100, QLatin1Char('a'));
        QCOMPARE(int(sdk::nameToSdk(longAscii).size()), kCameraPresetNameMax);
        // 62 ASCII bytes then a 2-byte character would end at 64: it is dropped whole.
        const QString edge = QString(62, QLatin1Char('a')) + QStringLiteral("é");
        QCOMPARE(sdk::nameToSdk(edge), std::string(62, 'a'));
        // 3-byte characters: 21 of them fill 63 bytes exactly.
        const QString cjk = QString(30, QChar(0x4E2D));
        QCOMPARE(QString::fromStdString(sdk::nameToSdk(cjk)), QString(21, QChar(0x4E2D)));
        // A 4-byte character cut after 61 bytes of ASCII.
        const QString emoji = QString(61, QLatin1Char('a')) + QString::fromUcs4(U"\U0001F600");
        QCOMPARE(sdk::nameToSdk(emoji), std::string(61, 'a'));
    }
};

QTEST_GUILESS_MAIN(TestSdkMapping)
#include "test_sdkmapping.moc"
