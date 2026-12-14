#include "SdkStatusMapping.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace obsbot::sdk {

// The app's mode numbers must match the SDK's.
static_assert(sdkmode::None == Device::AiWorkModeNone);
static_assert(sdkmode::Group == Device::AiWorkModeGroup);
static_assert(sdkmode::Human == Device::AiWorkModeHuman);
static_assert(sdkmode::Hand == Device::AiWorkModeHand);
static_assert(sdkmode::Whiteboard == Device::AiWorkModeWhiteBoard);
static_assert(sdkmode::Desk == Device::AiWorkModeDesk);
static_assert(sdkmode::Switching == Device::AiWorkModeSwitching);
static_assert(sdkmode::SubNormal == Device::AiSubModeNormal);
static_assert(sdkmode::SubUpper == Device::AiSubModeUpperBody);
static_assert(sdkmode::SubCloseUp == Device::AiSubModeCloseUp);
static_assert(sdkmode::SubHeadHide == Device::AiSubModeHeadHide);
static_assert(sdkmode::SubLower == Device::AiSubModeLowerBody);

RunState runStateFromSdk(int devStatus)
{
    switch (devStatus) {
    case Device::DevStatusRun: return RunState::Awake;
    case Device::DevStatusSleep: return RunState::Asleep;
    case Device::DevStatusPrivacy: return RunState::Privacy;
    default: return RunState::Unknown;
    }
}

Fov fovFromSdk(int fov)
{
    switch (fov) {
    case Device::FovType86: return Fov::Wide86;
    case Device::FovType78: return Fov::Medium78;
    case Device::FovType65: return Fov::Narrow65;
    default: return Fov::Unknown;
    }
}

Device::FovType fovToSdk(Fov fov)
{
    switch (fov) {
    case Fov::Medium78: return Device::FovType78;
    case Fov::Narrow65: return Device::FovType65;
    case Fov::Wide86:
    case Fov::Unknown: break;
    }
    return Device::FovType86;
}

void applyTinyStatus(const Device::CameraStatus &st, CameraState &out)
{
    out.run = runStateFromSdk(st.tiny.dev_status);
    out.mode = fromSdkMode(st.tiny.ai_mode, st.tiny.ai_sub_mode);
    out.zoomKnown = true;
    out.zoom = zoomFromRatio(st.tiny.zoom_ratio);
    // A field of view is reported after one was chosen; after a zoom request
    // the Tiny 2 reports FovTypeNull (measured), which means "no field of
    // view preset in effect": the zoom is the user's.
    const Fov f = fovFromSdk(st.tiny.fov);
    out.fovReported = f != Fov::Unknown;
    out.fov = f;
    out.autoSleepSeconds = st.tiny.auto_sleep_time;
    // st.tiny.ai_target is the struct length on the Tiny 2, not a target flag,
    // so it is deliberately not used.

    const auto &t = st.tiny;
    auto put = [&out](Control c, int v) { out.controls[size_t(c)] = v; };
    put(Control::Hdr, t.hdr ? 1 : 0);
    put(Control::FaceExposure, t.face_ae ? 1 : 0);
    put(Control::FaceFocus, t.face_auto_focus ? 1 : 0);
    put(Control::MirrorImage, t.image_flip_hor ? 1 : 0);
    // Bit n of voice_ctrl is AudioCtrlCmdType n (measured; the header's
    // comment lists a different order).
    const Control voice[] = {Control::VoiceHiTiny, Control::VoiceSleep,  Control::VoiceTrack, Control::VoiceUnlock,
                             Control::VoiceZoomIn, Control::VoiceZoomOut, Control::VoicePreset};
    for (int bit = 0; bit < 7; ++bit) put(voice[bit], (t.voice_ctrl >> bit) & 1);
    put(Control::VoiceLanguage, t.voice_ctrl_language);
    put(Control::VoiceZoomFactor, t.voice_ctrl_zoom);
    put(Control::BootMode, int(bootModeFromByte(t.boot_mode)));
    put(Control::AutoSleep, std::max<int>(0, t.auto_sleep_time));
    put(Control::SleepMicrophone, t.sleep_micro ? 1 : 0);
    put(Control::AudioAutoGain, t.audio_auto_gain ? 1 : 0);
    put(Control::NoiseCancellation, t.noise_cancellation ? 1 : 0);
    put(Control::LedLevel, t.led_brightness_level);
    put(Control::SleepBackground, t.bg_img_idx);
    put(Control::SleepBackgroundMirror, t.bg_img_mirror ? 1 : 0);
    put(Control::Orientation, t.vertical ? 1 : 0);
    put(Control::FrameRate, t.fps);
}

void applyAiStatus(const Device::AiStatus &ai, const ControlSet &which, ControlValues &out)
{
    auto put = [&](Control c, int v) {
        if (which.test(size_t(c))) out[size_t(c)] = v;
    };
    // The tracking speed is read back here (v_track_landscape), not from
    // the status block's ai_tracker_speed, which stays 0 (measured).
    put(Control::TrackingSpeed, int(ai.v_track_landscape));
    put(Control::GestureSelect, ai.gesture_target ? 1 : 0);
    put(Control::GestureZoom, ai.gesture_zoom ? 1 : 0);
    put(Control::GestureDynamicZoom, ai.gesture_dynamic_zoom ? 1 : 0);
    put(Control::GestureDynamicZoomMirror, ai.gesture_mirror ? 1 : 0);
    put(Control::GestureZoomFactor, int(std::lround(ai.gesture_zoom_factor * 100.0f)));
    put(Control::HandSide, ai.hand_track_type == Device::AiHandTrackLeft ? 1 : 0);
    put(Control::ZoneTracking, ai.ai_zone_track ? 1 : 0);
    put(Control::YawReverse, ai.yaw_reverse ? 1 : 0);
}

void tiny2SdkCaps(ControlCapsArray &caps)
{
    for (Control c : allControls()) {
        if (controlSpec(c).source == ControlSource::V4l2) continue;
        caps[size_t(c)] = defaultCaps(c);
    }
    // Anti-flicker "auto" (3) is refused by the Tiny 2 (measured), and the
    // V4L2 control has 0..2; nothing to add here.
}

TrackMode bootModeFromByte(int byte)
{
    return fromSdkMode((byte >> 4) & 0x0f, byte & 0x0f);
}

int bootModeToByte(TrackMode m)
{
    const SdkMode s = toSdkMode(m);
    return (s.mode << 4) | (s.sub & 0x0f);
}

SdkSpeed sdkGimbalSpeed(double yawSpeed, double pitchSpeed)
{
    return {clampGimbalSpeed(pitchSpeed), -clampGimbalSpeed(yawSpeed)};
}

GimbalPosition positionFromSdk(const Device::PresetPosInfo &p)
{
    return {double(p.yaw), double(p.pitch), clampZoom(p.zoom)};
}

CameraPreset presetFromSdk(const Device::PresetPosInfo &p, const QString &name)
{
    return {int(p.id), name, positionFromSdk(p)};
}

Device::PresetPosInfo presetToSdk(const CameraPreset &p)
{
    Device::PresetPosInfo out;
    std::memset(&out, 0, sizeof(out));
    out.id = p.id;
    out.yaw = float(p.position.yaw);
    out.pitch = float(p.position.pitch);
    out.roll = 0.0f;
    out.zoom = float(clampZoom(p.position.zoom));
    const std::string n = nameToSdk(p.name);
    std::memcpy(out.name, n.data(), n.size());
    out.name_len = int32_t(n.size());
    return out;
}

namespace {
// Drop half a UTF-8 character left at the end by a byte limit.
void trimPartialUtf8(QByteArray &b)
{
    if (b.isEmpty()) return;
    qsizetype i = b.size() - 1;
    while (i > 0 && (uchar(b[i]) & 0xC0) == 0x80) --i;
    const uchar lead = uchar(b[i]);
    const int need = lead < 0x80 ? 1 : (lead >> 5) == 6 ? 2 : (lead >> 4) == 14 ? 3 : 4;
    if (b.size() - i < need) b.truncate(i);
}
}  // namespace

QString nameFromSdk(const Device::DevDataArray &a)
{
    const int len = std::clamp<int>(a.len, 0, int(sizeof(a.data_int8)));
    const char *p = reinterpret_cast<const char *>(a.data_int8);
    int n = 0;
    while (n < len && p[n]) ++n;
    QByteArray b(p, n);
    trimPartialUtf8(b);
    return QString::fromUtf8(b);
}

std::string nameToSdk(const QString &name)
{
    QByteArray b = name.trimmed().toUtf8();
    if (b.size() > kCameraPresetNameMax) {
        b.truncate(kCameraPresetNameMax);
        trimPartialUtf8(b);
    }
    return b.toStdString();
}

QString modelName(ObsbotProductType type)
{
    switch (type) {
    case ObsbotProdTiny: return QStringLiteral("OBSBOT Tiny");
    case ObsbotProdTiny4k: return QStringLiteral("OBSBOT Tiny 4K");
    case ObsbotProdTiny2: return QStringLiteral("OBSBOT Tiny 2");
    case ObsbotProdTiny2Lite: return QStringLiteral("OBSBOT Tiny 2 Lite");
    case ObsbotProdTinySE: return QStringLiteral("OBSBOT Tiny SE");
    case ObsbotProdTiny3: return QStringLiteral("OBSBOT Tiny 3");
    case ObsbotProdTiny3Lite: return QStringLiteral("OBSBOT Tiny 3 Lite");
    default: return QStringLiteral("OBSBOT camera");
    }
}

bool isSupported(ObsbotProductType type)
{
    return type == ObsbotProdTiny2;
}

int selectDevice(const std::vector<DeviceCandidate> &list, const QString &currentSerial)
{
    if (!currentSerial.isEmpty()) {
        for (size_t i = 0; i < list.size(); ++i)
            if (list[i].serial == currentSerial && isSupported(list[i].type)) return int(i);
    }
    int best = -1;
    for (size_t i = 0; i < list.size(); ++i) {
        const DeviceCandidate &c = list[i];
        if (!c.inited || !isSupported(c.type) || c.serial.isEmpty()) continue;
        if (best < 0 || c.serial < list[size_t(best)].serial) best = int(i);
    }
    return best;
}

}  // namespace obsbot::sdk
