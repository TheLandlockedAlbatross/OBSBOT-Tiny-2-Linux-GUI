#pragma once
// Which SDK call drives each setting, preset and boot position action, and how
// its arguments are built. Written as templates over the device type so the
// tests can run them against a recording stand-in for libdev's Device; the
// app instantiates them with the real Device in SdkBackend.cpp.

#include "CameraTypes.h"
#include "ICameraBackend.h"
#include "SdkStatusMapping.h"

#include <dev/dev.hpp>

#include <QtGlobal>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace obsbot::sdk {

// An SDK return code as a Result; failures are logged.
inline Result sdkResult(int rc, const char *what)
{
    if (rc == RM_RET_OK) return Result::success();
    qWarning("obsbot: %s failed (%d)", what, rc);
    return Result::failure(rc, QString::fromLatin1(what));
}

// Settings the status block does not carry are written here; the V4L2 ones
// are not (V4l2Controls). Unsupported for anything else.
template <class Dev>
Result setControl(Dev &d, Control c, int v)
{
    auto voice = [&](Device::AudioCtrlCmdType cmd) {
        return sdkResult(d.cameraSetAudioCtrlStateU(cmd, v), "cameraSetAudioCtrlStateU");
    };
    // Gesture switches by index (measured): 0 select target, 1 zoom,
    // 2 dynamic zoom, 3 dynamic zoom mirrored.
    auto gesture = [&](int g) {
        return sdkResult(d.aiSetGestureCtrlIndividualR(g, v != 0), "aiSetGestureCtrlIndividualR");
    };
    switch (c) {
    case Control::Hdr:
        return sdkResult(d.cameraSetWdrR(v ? Device::DevWdrModeDol2TO1 : Device::DevWdrModeNone), "cameraSetWdrR");
    case Control::FaceExposure: return sdkResult(d.cameraSetFaceAER(v ? 1 : 0), "cameraSetFaceAER");
    case Control::FaceFocus: return sdkResult(d.cameraSetFaceFocusR(v != 0), "cameraSetFaceFocusR");
    case Control::MirrorImage:
        return sdkResult(d.cameraSetImageFlipHorizonU(v ? 1 : 0), "cameraSetImageFlipHorizonU");
    case Control::TrackingSpeed:
        // Read back as AiStatus.v_track_landscape (measured).
        return sdkResult(d.aiSetTrackingModeR(static_cast<Device::AiVerticalTrackType>(v)), "aiSetTrackingModeR");
    case Control::GestureSelect: return gesture(0);
    case Control::GestureZoom: return gesture(1);
    case Control::GestureDynamicZoom: return gesture(2);
    case Control::GestureDynamicZoomMirror: return gesture(3);
    case Control::ZoneTracking: return sdkResult(d.aiSetZoneTrackStateR(v != 0), "aiSetZoneTrackStateR");
    case Control::ZoneYawMin:
        return sdkResult(d.aiSetLimitedZoneTrackYawMinR(float(v)), "aiSetLimitedZoneTrackYawMinR");
    case Control::ZoneYawMax:
        return sdkResult(d.aiSetLimitedZoneTrackYawMaxR(float(v)), "aiSetLimitedZoneTrackYawMaxR");
    case Control::ZonePitchMin:
        return sdkResult(d.aiSetLimitedZoneTrackPitchMinR(float(v)), "aiSetLimitedZoneTrackPitchMinR");
    case Control::ZonePitchMax:
        return sdkResult(d.aiSetLimitedZoneTrackPitchMaxR(float(v)), "aiSetLimitedZoneTrackPitchMaxR");
    case Control::ZoneAutoSelect:
        return sdkResult(d.aiSetLimitedZoneTrackAutoSelectR(v != 0), "aiSetLimitedZoneTrackAutoSelectR");
    case Control::VoiceHiTiny: return voice(Device::AudioCtrlHiTiny);
    case Control::VoiceSleep: return voice(Device::AudioCtrlSleepTiny);
    case Control::VoiceTrack: return voice(Device::AudioCtrlTrack);
    case Control::VoiceUnlock: return voice(Device::AudioCtrlUnlock);
    case Control::VoiceZoomIn: return voice(Device::AudioCtrlZoomIn);
    case Control::VoiceZoomOut: return voice(Device::AudioCtrlZoomOut);
    case Control::VoicePreset: return voice(Device::AudioCtrlPreset);
    case Control::VoiceLanguage: return voice(Device::AudioCtrlLanguage);
    case Control::VoiceZoomFactor: return voice(Device::AudioCtrlZoomFactor);
    case Control::YawReverse: return sdkResult(d.aiSetGimbalYawDirReverseR(v != 0), "aiSetGimbalYawDirReverseR");
    case Control::BootMode: {
        const SdkMode m = toSdkMode(TrackMode(v));
        return sdkResult(d.cameraSetBootModeU(static_cast<Device::AiWorkModeType>(m.mode),
                                              static_cast<Device::AiSubModeType>(m.sub)),
                         "cameraSetBootModeU");
    }
    case Control::AutoSleep: return sdkResult(d.cameraSetSuspendTimeU(v), "cameraSetSuspendTimeU");
    case Control::SleepMicrophone:
        return sdkResult(d.cameraSetMicrophoneDuringSleepU(v ? 1 : 0), "cameraSetMicrophoneDuringSleepU");
    case Control::AudioAutoGain: return sdkResult(d.cameraSetAudioAutoGainU(v != 0), "cameraSetAudioAutoGainU");
    // Resource actions (measured): 0 picks the sleep background, 2 mirrors it.
    case Control::SleepBackground: return sdkResult(d.cameraSetResourceActionU(0, v), "cameraSetResourceActionU");
    case Control::SleepBackgroundMirror:
        return sdkResult(d.cameraSetResourceActionU(2, v ? 1 : 0), "cameraSetResourceActionU");
    default: break;
    }
    return Result::unsupported();
}

// The SDK-side settings in `which` (status block, AI status, limited zone).
// Every source is tried; the result is the last failure, if any.
template <class Dev>
Result readControls(Dev &d, const ControlSet &which, CameraState &state)
{
    Result result = Result::success();
    auto note = [&result](const Result &r) {
        if (!r.ok) result = r;
    };
    if ((which & controlsFrom(ControlSource::SdkStatus)).any()) {
        Device::CameraStatus st;
        std::memset(&st, 0, sizeof(st));
        const Result r = sdkResult(d.cameraGetCameraStatusU(st), "cameraGetCameraStatusU");
        if (r.ok) {
            CameraState tmp = state;
            applyTinyStatus(st, tmp);
            for (Control c : allControls())
                if (which.test(size_t(c)) && controlSpec(c).source == ControlSource::SdkStatus)
                    state.controls[size_t(c)] = tmp.controls[size_t(c)];
        }
        note(r);
    }
    const ControlSet ai = which & controlsFrom(ControlSource::SdkAiStatus);
    if (ai.any()) {
        Device::AiStatus a;
        std::memset(&a, 0, sizeof(a));
        const Result r = sdkResult(d.aiGetAiStatusR(&a), "aiGetAiStatusR");
        if (r.ok) applyAiStatus(a, ai, state.controls);
        note(r);
    }
    auto zone = [&](Control c, auto getter) {
        if (!which.test(size_t(c))) return;
        float deg = 0;
        // id 0: the current value (-1 would be the default).
        const Result r = sdkResult((d.*getter)(deg, 0, nullptr, nullptr, Device::Block), "aiGetLimitedZoneTrack");
        if (r.ok) state.controls[size_t(c)] = int(std::lround(deg));
        note(r);
    };
    zone(Control::ZoneYawMin, &Dev::aiGetLimitedZoneTrackYawMinR);
    zone(Control::ZoneYawMax, &Dev::aiGetLimitedZoneTrackYawMaxR);
    zone(Control::ZonePitchMin, &Dev::aiGetLimitedZoneTrackPitchMinR);
    zone(Control::ZonePitchMax, &Dev::aiGetLimitedZoneTrackPitchMaxR);
    if (which.test(size_t(Control::ZoneAutoSelect))) {
        bool on = false;
        const Result r = sdkResult(d.aiGetLimitedZoneTrackAutoSelectR(on), "aiGetLimitedZoneTrackAutoSelectR");
        if (r.ok) state.controls[size_t(Control::ZoneAutoSelect)] = on ? 1 : 0;
        note(r);
    }
    return result;
}

// Which SDK call carries a held move's look-ahead target. Both end at the
// target by themselves; neither is a bare speed command, which the camera
// runs until told otherwise.
enum class HoldCall {
    // gimbalSetSpeedPositionR: target and reference speed (yaw within 120).
    SpeedPosition,
    // aiSetGimbalMotorAngleR: target only, at the camera's own speed (the
    // call `aim` uses).
    MotorAngle,
};

// OBSBOT_HOLD_CALL=angle picks MotorAngle; anything else SpeedPosition.
inline HoldCall holdCallFromEnv(const char *value)
{
    return value && std::strcmp(value, "angle") == 0 ? HoldCall::MotorAngle : HoldCall::SpeedPosition;
}

inline constexpr double kSpeedPositionYawMax = 120.0;  // the call's documented range
inline constexpr double kSpeedPositionSpeedMin = 1.0;  // a still axis is held, not left free
inline constexpr double kSpeedPositionSpeedMax = 90.0;

template <class Dev>
Result gimbalMoveTo(Dev &d, HoldCall via, double yaw, double pitch, double yawSpeed, double pitchSpeed)
{
    yaw = clampYaw(yaw);
    pitch = clampPitch(pitch);
    if (via == HoldCall::MotorAngle)
        return sdkResult(d.aiSetGimbalMotorAngleR(float(pitch), float(yaw), 0.0f), "aiSetGimbalMotorAngleR");
    auto speed = [](double s) {
        return float(std::clamp(std::abs(s), kSpeedPositionSpeedMin, kSpeedPositionSpeedMax));
    };
    yaw = std::clamp(yaw, -kSpeedPositionYawMax, kSpeedPositionYawMax);
    return sdkResult(d.gimbalSetSpeedPositionR(0.0f, float(pitch), float(yaw), 0.0f, speed(pitchSpeed), speed(yawSpeed)),
                     "gimbalSetSpeedPositionR");
}

template <class Dev>
Result readCameraPresets(Dev &d, QList<CameraPreset> &out)
{
    Device::DevDataArray ids;
    std::memset(&ids, 0, sizeof(ids));
    Result r = sdkResult(d.aiGetGimbalPresetListR(&ids), "aiGetGimbalPresetListR");
    if (!r.ok) return r;
    QList<CameraPreset> list;
    const int n = std::clamp<int>(ids.len, 0, int(sizeof(ids.data_int32) / sizeof(ids.data_int32[0])));
    for (int i = 0; i < n; ++i) {
        const int id = ids.data_int32[i];
        Device::PresetPosInfo info;
        std::memset(&info, 0, sizeof(info));
        r = sdkResult(d.aiGetGimbalPresetInfoWithIdR(&info, id), "aiGetGimbalPresetInfoWithIdR");
        if (!r.ok) return r;
        // The name is in its own record (the info's name comes back empty,
        // measured); a preset without one is still listed.
        Device::DevDataArray name;
        std::memset(&name, 0, sizeof(name));
        const QString text = d.aiGetGimbalPresetNameWithIdR(&name, id) == RM_RET_OK ? nameFromSdk(name) : QString();
        info.id = id;
        list.append(presetFromSdk(info, text));
    }
    std::sort(list.begin(), list.end(), [](const CameraPreset &a, const CameraPreset &b) { return a.id < b.id; });
    out = list;
    return Result::success();
}

template <class Dev>
Result storeCameraPreset(Dev &d, const CameraPreset &p)
{
    // "Add" overwrites a preset with the same id (measured).
    Device::PresetPosInfo info = presetToSdk(p);
    return sdkResult(d.aiAddGimbalPresetR(&info), "aiAddGimbalPresetR");
}

template <class Dev>
Result readBootPosition(Dev &d, GimbalPosition &out)
{
    Device::PresetPosInfo info;
    std::memset(&info, 0, sizeof(info));
    const Result r = sdkResult(d.aiGetGimbalBootPosR(&info), "aiGetGimbalBootPosR");
    if (r.ok) out = positionFromSdk(info);
    return r;
}

template <class Dev>
Result setBootPosition(Dev &d, const GimbalPosition &p)
{
    // Keep the fields the app does not model (the Tiny 2 reports roll 90).
    Device::PresetPosInfo info;
    std::memset(&info, 0, sizeof(info));
    const Result r = sdkResult(d.aiGetGimbalBootPosR(&info), "aiGetGimbalBootPosR");
    if (!r.ok) return r;
    info.yaw = float(p.yaw);
    info.pitch = float(p.pitch);
    info.zoom = float(clampZoom(p.zoom));
    return sdkResult(d.aiSetGimbalBootPosR(info), "aiSetGimbalBootPosR");
}

}  // namespace obsbot::sdk
