// Which SDK call each setting, preset and boot position action makes, and with
// which arguments (SdkCalls.h), against a recording stand-in for libdev's
// Device. The argument choices are the ones measured on a Tiny 2.
#include "SdkCalls.h"

#include <QtTest>
#include <map>

using namespace obsbot;

namespace {

struct FakeDev {
    QStringList log;
    int rc = RM_RET_OK;       // returned by every call
    int nameRc = RM_RET_OK;   // returned by the preset name getter
    Device::CameraStatus status{};
    Device::AiStatus ai{};
    float zone[4] = {-100, 100, -30, 30};
    bool autoSelect = true;
    std::map<int, Device::PresetPosInfo> presets;
    std::map<int, std::string> names;
    Device::PresetPosInfo boot{};

    int32_t rec(const QString &s)
    {
        log << s;
        return rc;
    }
    int32_t cameraSetWdrR(int32_t m) { return rec(QStringLiteral("wdr %1").arg(m)); }
    int32_t cameraSetFaceAER(int32_t v) { return rec(QStringLiteral("faceAE %1").arg(v)); }
    int32_t cameraSetFaceFocusR(bool v) { return rec(QStringLiteral("faceFocus %1").arg(v)); }
    int32_t cameraSetImageFlipHorizonU(int32_t v) { return rec(QStringLiteral("flip %1").arg(v)); }
    int32_t aiSetTrackingModeR(Device::AiVerticalTrackType v) { return rec(QStringLiteral("trackSpeed %1").arg(int(v))); }
    int32_t aiSetGestureCtrlIndividualR(int32_t g, bool v) { return rec(QStringLiteral("gesture %1 %2").arg(g).arg(v)); }
    int32_t aiSetZoneTrackStateR(bool v) { return rec(QStringLiteral("zoneTrack %1").arg(v)); }
    int32_t aiSetLimitedZoneTrackYawMinR(float v) { return rec(QStringLiteral("yawMin %1").arg(v)); }
    int32_t aiSetLimitedZoneTrackYawMaxR(float v) { return rec(QStringLiteral("yawMax %1").arg(v)); }
    int32_t aiSetLimitedZoneTrackPitchMinR(float v) { return rec(QStringLiteral("pitchMin %1").arg(v)); }
    int32_t aiSetLimitedZoneTrackPitchMaxR(float v) { return rec(QStringLiteral("pitchMax %1").arg(v)); }
    int32_t aiSetLimitedZoneTrackAutoSelectR(bool v) { return rec(QStringLiteral("autoSelect %1").arg(v)); }
    int32_t cameraSetAudioCtrlStateU(Device::AudioCtrlCmdType c, int32_t v)
    {
        return rec(QStringLiteral("voice %1 %2").arg(int(c)).arg(v));
    }
    int32_t aiSetGimbalYawDirReverseR(bool v) { return rec(QStringLiteral("yawReverse %1").arg(v)); }
    int32_t cameraSetBootModeU(Device::AiWorkModeType m, Device::AiSubModeType s)
    {
        return rec(QStringLiteral("bootMode %1 %2").arg(int(m)).arg(int(s)));
    }
    int32_t cameraSetSuspendTimeU(int32_t v) { return rec(QStringLiteral("suspend %1").arg(v)); }
    int32_t cameraSetMicrophoneDuringSleepU(int32_t v) { return rec(QStringLiteral("sleepMic %1").arg(v)); }
    int32_t cameraSetAudioAutoGainU(bool v) { return rec(QStringLiteral("agc %1").arg(v)); }
    int32_t cameraSetResourceActionU(int32_t a, int32_t v) { return rec(QStringLiteral("resource %1 %2").arg(a).arg(v)); }

    int32_t cameraGetCameraStatusU(Device::CameraStatus &st)
    {
        st = status;
        return rec(QStringLiteral("getStatus"));
    }
    int32_t aiGetAiStatusR(Device::AiStatus *a)
    {
        *a = ai;
        return rec(QStringLiteral("getAi"));
    }
    int32_t getZone(int i, float &deg, int32_t id)
    {
        deg = zone[i];
        return rec(QStringLiteral("getZone %1 id %2").arg(i).arg(id));
    }
    int32_t aiGetLimitedZoneTrackYawMinR(float &d, int32_t id, Device::RxDataCallback, void *, Device::GetMethod m)
    {
        return m == Device::Block ? getZone(0, d, id) : -9;
    }
    int32_t aiGetLimitedZoneTrackYawMaxR(float &d, int32_t id, Device::RxDataCallback, void *, Device::GetMethod)
    {
        return getZone(1, d, id);
    }
    int32_t aiGetLimitedZoneTrackPitchMinR(float &d, int32_t id, Device::RxDataCallback, void *, Device::GetMethod)
    {
        return getZone(2, d, id);
    }
    int32_t aiGetLimitedZoneTrackPitchMaxR(float &d, int32_t id, Device::RxDataCallback, void *, Device::GetMethod)
    {
        return getZone(3, d, id);
    }
    int32_t aiGetLimitedZoneTrackAutoSelectR(bool &on)
    {
        on = autoSelect;
        return rec(QStringLiteral("getAutoSelect"));
    }

    int32_t gimbalSetSpeedPositionR(float roll, float pitch, float yaw, float sRoll, float sPitch, float sYaw)
    {
        return rec(QStringLiteral("speedpos %1 %2 %3 @ %4 %5 %6").arg(roll).arg(pitch).arg(yaw).arg(sRoll).arg(sPitch).arg(sYaw));
    }
    int32_t aiSetGimbalMotorAngleR(float pitch, float yaw, float roll)
    {
        return rec(QStringLiteral("angle %1 %2 %3").arg(pitch).arg(yaw).arg(roll));
    }

    int32_t aiGetGimbalPresetListR(Device::DevDataArray *ids)
    {
        std::memset(ids, 0, sizeof(*ids));
        // Listed out of order, as the camera may.
        for (auto it = presets.rbegin(); it != presets.rend(); ++it) ids->data_int32[ids->len++] = it->first;
        return rec(QStringLiteral("presetList"));
    }
    int32_t aiGetGimbalPresetInfoWithIdR(Device::PresetPosInfo *info, int32_t id)
    {
        auto it = presets.find(id);
        if (it != presets.end()) *info = it->second;
        info->name_len = 0;  // as the Tiny 2 returns it
        info->name[0] = 0;
        return it == presets.end() ? -1 : rec(QStringLiteral("presetInfo %1").arg(id));
    }
    int32_t aiGetGimbalPresetNameWithIdR(Device::DevDataArray *name, int32_t id)
    {
        const std::string n = names[id];
        std::memcpy(name->data_int8, n.data(), n.size());
        name->len = int32_t(n.size());
        log << QStringLiteral("presetName %1").arg(id);
        return nameRc;
    }
    int32_t aiAddGimbalPresetR(Device::PresetPosInfo *info)
    {
        presets[info->id] = *info;
        names[info->id] = std::string(info->name, size_t(info->name_len));
        return rec(QStringLiteral("addPreset %1").arg(info->id));
    }
    int32_t aiGetGimbalBootPosR(Device::PresetPosInfo *info)
    {
        *info = boot;
        return rec(QStringLiteral("getBoot"));
    }
    int32_t aiSetGimbalBootPosR(const Device::PresetPosInfo &info)
    {
        boot = info;
        return rec(QStringLiteral("setBoot"));
    }
};

Device::PresetPosInfo pos(int id, float yaw, float pitch, float zoom)
{
    Device::PresetPosInfo p;
    std::memset(&p, 0, sizeof(p));
    p.id = id;
    p.yaw = yaw;
    p.pitch = pitch;
    p.zoom = zoom;
    p.roll = 90;
    return p;
}

}  // namespace

class TestSdkCalls : public QObject {
    Q_OBJECT

private slots:
    void init() { QTest::failOnWarning(); }

    void eachSettingMakesTheMeasuredCall()
    {
        const struct {
            Control c;
            int v;
            QString call;
        } cases[] = {
            {Control::Hdr, 1, QStringLiteral("wdr %1").arg(int(Device::DevWdrModeDol2TO1))},
            {Control::Hdr, 0, QStringLiteral("wdr %1").arg(int(Device::DevWdrModeNone))},
            {Control::FaceExposure, 1, "faceAE 1"},
            {Control::FaceFocus, 0, "faceFocus 0"},
            {Control::MirrorImage, 1, "flip 1"},
            {Control::TrackingSpeed, trackspeed::Motion, "trackSpeed 2"},
            {Control::GestureSelect, 1, "gesture 0 1"},
            {Control::GestureZoom, 0, "gesture 1 0"},
            {Control::GestureDynamicZoom, 1, "gesture 2 1"},
            {Control::GestureDynamicZoomMirror, 1, "gesture 3 1"},
            {Control::ZoneTracking, 1, "zoneTrack 1"},
            {Control::ZoneYawMin, -90, "yawMin -90"},
            {Control::ZoneYawMax, 90, "yawMax 90"},
            {Control::ZonePitchMin, -20, "pitchMin -20"},
            {Control::ZonePitchMax, 25, "pitchMax 25"},
            {Control::ZoneAutoSelect, 1, "autoSelect 1"},
            {Control::VoiceHiTiny, 0, QStringLiteral("voice %1 0").arg(int(Device::AudioCtrlHiTiny))},
            {Control::VoiceSleep, 1, QStringLiteral("voice %1 1").arg(int(Device::AudioCtrlSleepTiny))},
            {Control::VoiceTrack, 1, QStringLiteral("voice %1 1").arg(int(Device::AudioCtrlTrack))},
            {Control::VoiceUnlock, 1, QStringLiteral("voice %1 1").arg(int(Device::AudioCtrlUnlock))},
            {Control::VoiceZoomIn, 1, QStringLiteral("voice %1 1").arg(int(Device::AudioCtrlZoomIn))},
            {Control::VoiceZoomOut, 1, QStringLiteral("voice %1 1").arg(int(Device::AudioCtrlZoomOut))},
            {Control::VoicePreset, 1, QStringLiteral("voice %1 1").arg(int(Device::AudioCtrlPreset))},
            {Control::VoiceLanguage, 1, QStringLiteral("voice %1 1").arg(int(Device::AudioCtrlLanguage))},
            {Control::VoiceZoomFactor, 50, QStringLiteral("voice %1 50").arg(int(Device::AudioCtrlZoomFactor))},
            {Control::YawReverse, 1, "yawReverse 1"},
            {Control::BootMode, int(TrackMode::UpperBody), "bootMode 2 1"},
            {Control::BootMode, int(TrackMode::Off), "bootMode 0 0"},
            {Control::AutoSleep, 600, "suspend 600"},
            {Control::SleepMicrophone, 1, "sleepMic 1"},
            {Control::AudioAutoGain, 0, "agc 0"},
            {Control::SleepBackground, 2, "resource 0 2"},
            {Control::SleepBackgroundMirror, 1, "resource 2 1"},
        };
        for (const auto &k : cases) {
            FakeDev d;
            QVERIFY(sdk::setControl(d, k.c, k.v).ok);
            QCOMPARE(d.log, QStringList{k.call});
        }
        // Every writable SDK-side setting is covered by the cases above.
        for (Control c : allControls()) {
            const ControlSpec &s = controlSpec(c);
            if (s.source == ControlSource::V4l2 || !s.writable) continue;
            bool found = false;
            for (const auto &k : cases) found = found || k.c == c;
            QVERIFY2(found, qPrintable(s.key));
        }
    }

    void otherSettingsAreNotSdkOnes()
    {
        FakeDev d;
        QCOMPARE(sdk::setControl(d, Control::Brightness, 1).code, kUnsupportedCode);
        QCOMPARE(sdk::setControl(d, Control::LedLevel, 1).code, kUnsupportedCode);
        QVERIFY(d.log.isEmpty());
    }

    void failuresCarryTheCallName()
    {
        FakeDev d;
        d.rc = -1;
        QTest::ignoreMessage(QtWarningMsg, "obsbot: cameraSetWdrR failed (-1)");
        const Result r = sdk::setControl(d, Control::Hdr, 1);
        QVERIFY(!r.ok);
        QCOMPARE(r.code, -1);
        QCOMPARE(r.detail, QStringLiteral("cameraSetWdrR"));
    }

    void readsOnlyWhatIsAsked()
    {
        FakeDev d;
        d.status.tiny.hdr = 1;
        d.status.tiny.zoom_ratio = 50;
        d.ai.yaw_reverse = 1;
        CameraState s;
        s.zoom = 1.0;
        ControlSet which;
        which.set(size_t(Control::Hdr));
        QVERIFY(sdk::readControls(d, which, s).ok);
        QCOMPARE(d.log, QStringList{"getStatus"});
        QCOMPARE(s.controls[size_t(Control::Hdr)], std::optional<int>(1));
        QVERIFY(!s.controls[size_t(Control::FrameRate)]);  // not asked for
        QCOMPARE(s.zoom, 1.0);                              // status fields other than settings untouched

        d.log.clear();
        QVERIFY(sdk::readControls(d, allControlSet(), s).ok);
        QCOMPARE(d.log, (QStringList{"getStatus", "getAi", "getZone 0 id 0", "getZone 1 id 0", "getZone 2 id 0",
                                     "getZone 3 id 0", "getAutoSelect"}));
        QCOMPARE(s.controls[size_t(Control::YawReverse)], std::optional<int>(1));
        QCOMPARE(s.controls[size_t(Control::ZoneYawMin)], std::optional<int>(-100));
        QCOMPARE(s.controls[size_t(Control::ZonePitchMax)], std::optional<int>(30));
        QCOMPARE(s.controls[size_t(Control::ZoneAutoSelect)], std::optional<int>(1));
        QVERIFY(!s.controls[size_t(Control::Brightness)]);  // V4L2's job

        d.log.clear();
        QVERIFY(sdk::readControls(d, ControlSet{}, s).ok);
        QVERIFY(d.log.isEmpty());
    }

    void readFailureKeepsGoing()
    {
        FakeDev d;
        d.rc = -3;
        CameraState s;
        QTest::ignoreMessage(QtWarningMsg, "obsbot: cameraGetCameraStatusU failed (-3)");
        QTest::ignoreMessage(QtWarningMsg, "obsbot: aiGetAiStatusR failed (-3)");
        for (int i = 0; i < 4; ++i) QTest::ignoreMessage(QtWarningMsg, "obsbot: aiGetLimitedZoneTrack failed (-3)");
        QTest::ignoreMessage(QtWarningMsg, "obsbot: aiGetLimitedZoneTrackAutoSelectR failed (-3)");
        const Result r = sdk::readControls(d, allControlSet(), s);
        QVERIFY(!r.ok);
        QCOMPARE(d.log.size(), 7);  // every source tried
        for (Control c : allControls()) QVERIFY(!s.controls[size_t(c)]);
    }

    // A held move's target: angles in the order each call takes them, inside
    // the app's limits (55 down) and the call's own range; speeds as
    // magnitudes, a still axis given a small one.
    void holdTargetsReachTheCall()
    {
        FakeDev d;
        QVERIFY(sdk::gimbalMoveTo(d, sdk::HoldCall::SpeedPosition, 20, -10, -30, 0).ok);
        QVERIFY(sdk::gimbalMoveTo(d, sdk::HoldCall::SpeedPosition, 135, 70, 200, 45).ok);
        QVERIFY(sdk::gimbalMoveTo(d, sdk::HoldCall::MotorAngle, 135, 70, 20, 0).ok);
        QCOMPARE(d.log, (QStringList{"speedpos 0 -10 20 @ 0 1 30", "speedpos 0 55 120 @ 0 45 90", "angle 55 135 0"}));
        QCOMPARE(sdk::holdCallFromEnv(nullptr), sdk::HoldCall::SpeedPosition);
        QCOMPARE(sdk::holdCallFromEnv("speedpos"), sdk::HoldCall::SpeedPosition);
        QCOMPARE(sdk::holdCallFromEnv("angle"), sdk::HoldCall::MotorAngle);
    }

    void presetsReadWithNamesInIdOrder()
    {
        FakeDev d;
        d.presets[2] = pos(2, 10, -5, 2.0f);
        d.presets[0] = pos(0, -30, 0, 1.0f);
        d.names[2] = "Door";
        d.names[0] = "Desk";
        QList<CameraPreset> out;
        QVERIFY(sdk::readCameraPresets(d, out).ok);
        QCOMPARE(out.size(), 2);
        QCOMPARE(out[0], (CameraPreset{0, QStringLiteral("Desk"), {-30, 0, 1.0}}));
        QCOMPARE(out[1], (CameraPreset{2, QStringLiteral("Door"), {10, -5, 2.0}}));
        // A missing name leaves the preset listed, unnamed.
        d.nameRc = -1;
        QVERIFY(sdk::readCameraPresets(d, out).ok);
        QCOMPARE(out[0].name, QString());
        // A failing info call fails the read and keeps the old list.
        d.presets[1] = pos(1, 0, 0, 1);
        d.rc = -1;
        QTest::ignoreMessage(QtWarningMsg, "obsbot: aiGetGimbalPresetListR failed (-1)");
        QVERIFY(!sdk::readCameraPresets(d, out).ok);
        QCOMPARE(out.size(), 2);
    }

    void presetInfoFailureFailsTheRead()
    {
        struct Broken : FakeDev {
            int32_t aiGetGimbalPresetInfoWithIdR(Device::PresetPosInfo *, int32_t) { return -2; }
        } d;
        d.presets[0] = pos(0, 0, 0, 1);
        QList<CameraPreset> out{CameraPreset{}};
        QTest::ignoreMessage(QtWarningMsg, "obsbot: aiGetGimbalPresetInfoWithIdR failed (-2)");
        QCOMPARE(sdk::readCameraPresets(d, out).code, -2);
        QCOMPARE(out.size(), 1);
    }

    void storeThenReadBack()
    {
        FakeDev d;
        QVERIFY(sdk::storeCameraPreset(d, CameraPreset{1, QStringLiteral("Board"), {5, 3, 1.5}}).ok);
        QList<CameraPreset> out;
        QVERIFY(sdk::readCameraPresets(d, out).ok);
        QCOMPARE(out, (QList<CameraPreset>{CameraPreset{1, QStringLiteral("Board"), {5, 3, 1.5}}}));
    }

    void bootPositionKeepsRoll()
    {
        FakeDev d;
        d.boot = pos(0, 45, 0, 1.4f);
        GimbalPosition p;
        QVERIFY(sdk::readBootPosition(d, p).ok);
        QVERIFY(std::abs(p.yaw - 45) < 1e-6 && std::abs(p.zoom - 1.4) < 1e-6);
        QVERIFY(sdk::setBootPosition(d, {-12, 8, 9.0}).ok);
        QCOMPARE(d.log, (QStringList{"getBoot", "getBoot", "setBoot"}));
        QCOMPARE(d.boot.roll, 90.0f);  // kept
        QCOMPARE(d.boot.yaw, -12.0f);
        QCOMPARE(d.boot.zoom, 4.0f);   // clamped
        // Cannot read the current record: nothing is written.
        d.rc = -1;
        d.log.clear();
        QTest::ignoreMessage(QtWarningMsg, "obsbot: aiGetGimbalBootPosR failed (-1)");
        QVERIFY(!sdk::setBootPosition(d, {0, 0, 1}).ok);
        QCOMPARE(d.log, QStringList{"getBoot"});
        QTest::ignoreMessage(QtWarningMsg, "obsbot: aiGetGimbalBootPosR failed (-1)");
        p = {};
        QVERIFY(!sdk::readBootPosition(d, p).ok);
        QCOMPARE(p, GimbalPosition{});
    }
};

QTEST_GUILESS_MAIN(TestSdkCalls)
#include "test_sdkcalls.moc"
