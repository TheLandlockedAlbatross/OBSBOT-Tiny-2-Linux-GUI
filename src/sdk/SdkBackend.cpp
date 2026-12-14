#include "SdkBackend.h"

#include "SdkStatusMapping.h"

#include <dev/devs.hpp>

#include <QDebug>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace obsbot {

SdkBackend::SdkBackend()
    : m_v4l2(std::make_unique<SystemV4l2Device>(), []() { return V4l2Controls::findTiny2Node(); })
{
}
SdkBackend::~SdkBackend() = default;

Result SdkBackend::check(int rc, const char *what)
{
    if (rc == RM_RET_OK) return Result::success();
    qWarning("obsbot: %s failed (%d)", what, rc);
    return Result::failure(rc, QString::fromLatin1(what));
}

void SdkBackend::start(DevicesChanged onDevicesChanged)
{
    Devices &devs = Devices::get();  // starts the SDK's detection thread
    devs.setEnableMdnsScan(false);
    // The caller's callback is itself safe to call after the caller is gone
    // (it goes through a relay the caller clears), so the SDK may keep it.
    devs.setDevChangedCallback(
        [cb = std::move(onDevicesChanged)](std::string sn, bool added, void *) {
            if (cb) cb(QString::fromStdString(sn), added);
        },
        nullptr);
}

void SdkBackend::stop()
{
    Devices::get().setDevChangedCallback([](std::string, bool, void *) {}, nullptr);
    m_dev.reset();
    m_sn.clear();
}

std::optional<DeviceInfo> SdkBackend::findDevice()
{
    const auto list = Devices::get().getDevList();
    std::vector<std::shared_ptr<Device>> devs;
    std::vector<sdk::DeviceCandidate> cands;
    for (const auto &d : list) {
        if (!d) continue;
        devs.push_back(d);
        cands.push_back({QString::fromStdString(d->devSn()), d->productType(), d->isInited()});
    }
    const int i = sdk::selectDevice(cands, QString::fromStdString(m_sn));
    if (i < 0) {
        m_dev.reset();
        m_sn.clear();
        return std::nullopt;
    }
    if (m_dev && cands[size_t(i)].serial == QString::fromStdString(m_sn)) return m_info;
    m_dev = devs[size_t(i)];
    m_sn = m_dev->devSn();
    m_info = {};
    m_info.model = sdk::modelName(m_dev->productType());
    m_info.firmware = QString::fromStdString(m_dev->devVersion());
    m_info.serial = QString::fromStdString(m_sn);
    m_info.name = QString::fromStdString(m_dev->devName());
    return m_info;
}

Result SdkBackend::readStatus(CameraState &state)
{
    if (!m_dev) return Result::failure(-1, QStringLiteral("no device"));
    Device::CameraStatus st;
    std::memset(&st, 0, sizeof(st));
    Result r = check(m_dev->cameraGetCameraStatusU(st), "cameraGetCameraStatusU");
    if (r.ok) sdk::applyTinyStatus(st, state);
    return r;
}

Result SdkBackend::readGimbal(double &yaw, double &pitch)
{
    if (!m_dev) return Result::failure(-1, QStringLiteral("no device"));
    Device::AiGimbalStateInfo g;
    std::memset(&g, 0, sizeof(g));
    int rc = m_dev->aiGetGimbalStateR(&g);
    if (rc != RM_RET_OK) return Result::failure(rc, QStringLiteral("aiGetGimbalStateR"));
    yaw = g.yaw_motor;
    pitch = g.pitch_motor;
    return Result::success();
}

void SdkBackend::requestFreshStatus()
{
    if (m_dev) m_dev->nextRefreshDevStatus();
}

Result SdkBackend::setTrackMode(TrackMode mode)
{
    if (!m_dev) return Result::failure(-1);
    const SdkMode m = toSdkMode(mode);
    return check(m_dev->cameraSetAiModeU(static_cast<Device::AiWorkModeType>(m.mode), m.sub), "cameraSetAiModeU");
}

Result SdkBackend::setZoom(double zoom)
{
    if (!m_dev) return Result::failure(-1);
    return check(m_dev->cameraSetZoomAbsoluteR(float(normalisedZoom(zoom))), "cameraSetZoomAbsoluteR");
}

Result SdkBackend::setAutoZoom(bool on)
{
    if (!m_dev) return Result::failure(-1);
    return check(m_dev->aiSetAiAutoZoomR(on), "aiSetAiAutoZoomR");
}

Result SdkBackend::setFov(Fov fov)
{
    if (!m_dev) return Result::failure(-1);
    return check(m_dev->cameraSetFovU(sdk::fovToSdk(fov)), "cameraSetFovU");
}

Result SdkBackend::aim(double yaw, double pitch)
{
    if (!m_dev) return Result::failure(-1);
    return check(m_dev->aiSetGimbalMotorAngleR(float(pitch), float(yaw), 0.0f), "aiSetGimbalMotorAngleR");
}

Result SdkBackend::recentre()
{
    if (!m_dev) return Result::failure(-1);
    return check(m_dev->gimbalRstPosR(), "gimbalRstPosR");
}

Result SdkBackend::setAwake(bool awake)
{
    if (!m_dev) return Result::failure(-1);
    return check(m_dev->cameraSetDevRunStatusR(awake ? Device::DevStatusRun : Device::DevStatusSleep),
                 "cameraSetDevRunStatusR");
}

// ---- settings ----------------------------------------------------------------

void SdkBackend::readCapabilities(ControlCapsArray &caps)
{
    caps = {};
    if (!m_dev) return;
    sdk::tiny2SdkCaps(caps);
    m_v4l2.readCapabilities(caps);
}

Result SdkBackend::readControls(const ControlSet &which, CameraState &state)
{
    if (!m_dev) return Result::failure(-1, QStringLiteral("no device"));
    Result result = Result::success();
    auto note = [&result](const Result &r) {
        if (!r.ok) result = r;
    };

    if ((which & controlsFrom(ControlSource::SdkStatus)).any()) {
        Device::CameraStatus st;
        std::memset(&st, 0, sizeof(st));
        Result r = check(m_dev->cameraGetCameraStatusU(st), "cameraGetCameraStatusU");
        if (r.ok) {
            CameraState tmp = state;
            sdk::applyTinyStatus(st, tmp);
            for (int i = 0; i < kControlCount; ++i)
                if (which.test(size_t(i)) && controlSpec(Control(i)).source == ControlSource::SdkStatus)
                    state.controls[size_t(i)] = tmp.controls[size_t(i)];
        }
        note(r);
    }
    const ControlSet ai = which & controlsFrom(ControlSource::SdkAiStatus);
    if (ai.any()) {
        Device::AiStatus a;
        std::memset(&a, 0, sizeof(a));
        Result r = check(m_dev->aiGetAiStatusR(&a), "aiGetAiStatusR");
        if (r.ok) sdk::applyAiStatus(a, ai, state.controls);
        note(r);
    }
    auto zone = [&](Control c, auto getter) {
        if (!which.test(size_t(c))) return;
        float deg = 0;
        // id 0: the current value (-1 would be the default).
        Result r = check((m_dev.get()->*getter)(deg, 0, nullptr, nullptr, Device::Block), "aiGetLimitedZoneTrack");
        if (r.ok) state.controls[size_t(c)] = int(std::lround(deg));
        note(r);
    };
    zone(Control::ZoneYawMin, &Device::aiGetLimitedZoneTrackYawMinR);
    zone(Control::ZoneYawMax, &Device::aiGetLimitedZoneTrackYawMaxR);
    zone(Control::ZonePitchMin, &Device::aiGetLimitedZoneTrackPitchMinR);
    zone(Control::ZonePitchMax, &Device::aiGetLimitedZoneTrackPitchMaxR);
    if (which.test(size_t(Control::ZoneAutoSelect))) {
        bool on = false;
        Result r = check(m_dev->aiGetLimitedZoneTrackAutoSelectR(on), "aiGetLimitedZoneTrackAutoSelectR");
        if (r.ok) state.controls[size_t(Control::ZoneAutoSelect)] = on ? 1 : 0;
        note(r);
    }
    note(m_v4l2.read(which & controlsFrom(ControlSource::V4l2), state.controls));
    return result;
}

Result SdkBackend::setControl(Control c, int value)
{
    if (!m_dev) return Result::failure(-1);
    if (controlSpec(c).source == ControlSource::V4l2) return m_v4l2.set(c, value);
    return setSdkControl(c, value);
}

Result SdkBackend::setSdkControl(Control c, int v)
{
    Device &d = *m_dev;
    auto voice = [&](Device::AudioCtrlCmdType cmd) { return check(d.cameraSetAudioCtrlStateU(cmd, v), "cameraSetAudioCtrlStateU"); };
    auto gesture = [&](int g) { return check(d.aiSetGestureCtrlIndividualR(g, v != 0), "aiSetGestureCtrlIndividualR"); };
    switch (c) {
    case Control::Hdr:
        return check(d.cameraSetWdrR(v ? Device::DevWdrModeDol2TO1 : Device::DevWdrModeNone), "cameraSetWdrR");
    case Control::FaceExposure: return check(d.cameraSetFaceAER(v ? 1 : 0), "cameraSetFaceAER");
    case Control::FaceFocus: return check(d.cameraSetFaceFocusR(v != 0), "cameraSetFaceFocusR");
    case Control::MirrorImage: return check(d.cameraSetImageFlipHorizonU(v ? 1 : 0), "cameraSetImageFlipHorizonU");
    case Control::TrackingSpeed:
        return check(d.aiSetTrackingModeR(static_cast<Device::AiVerticalTrackType>(v)), "aiSetTrackingModeR");
    case Control::GestureSelect: return gesture(0);
    case Control::GestureZoom: return gesture(1);
    case Control::GestureDynamicZoom: return gesture(2);
    case Control::GestureDynamicZoomMirror: return gesture(3);
    case Control::ZoneTracking: return check(d.aiSetZoneTrackStateR(v != 0), "aiSetZoneTrackStateR");
    case Control::ZoneYawMin: return check(d.aiSetLimitedZoneTrackYawMinR(float(v)), "aiSetLimitedZoneTrackYawMinR");
    case Control::ZoneYawMax: return check(d.aiSetLimitedZoneTrackYawMaxR(float(v)), "aiSetLimitedZoneTrackYawMaxR");
    case Control::ZonePitchMin:
        return check(d.aiSetLimitedZoneTrackPitchMinR(float(v)), "aiSetLimitedZoneTrackPitchMinR");
    case Control::ZonePitchMax:
        return check(d.aiSetLimitedZoneTrackPitchMaxR(float(v)), "aiSetLimitedZoneTrackPitchMaxR");
    case Control::ZoneAutoSelect:
        return check(d.aiSetLimitedZoneTrackAutoSelectR(v != 0), "aiSetLimitedZoneTrackAutoSelectR");
    case Control::VoiceHiTiny: return voice(Device::AudioCtrlHiTiny);
    case Control::VoiceSleep: return voice(Device::AudioCtrlSleepTiny);
    case Control::VoiceTrack: return voice(Device::AudioCtrlTrack);
    case Control::VoiceUnlock: return voice(Device::AudioCtrlUnlock);
    case Control::VoiceZoomIn: return voice(Device::AudioCtrlZoomIn);
    case Control::VoiceZoomOut: return voice(Device::AudioCtrlZoomOut);
    case Control::VoicePreset: return voice(Device::AudioCtrlPreset);
    case Control::VoiceLanguage: return voice(Device::AudioCtrlLanguage);
    case Control::VoiceZoomFactor: return voice(Device::AudioCtrlZoomFactor);
    case Control::YawReverse: return check(d.aiSetGimbalYawDirReverseR(v != 0), "aiSetGimbalYawDirReverseR");
    case Control::BootMode: {
        const SdkMode m = toSdkMode(TrackMode(v));
        return check(d.cameraSetBootModeU(static_cast<Device::AiWorkModeType>(m.mode),
                                          static_cast<Device::AiSubModeType>(m.sub)),
                     "cameraSetBootModeU");
    }
    case Control::AutoSleep: return check(d.cameraSetSuspendTimeU(v), "cameraSetSuspendTimeU");
    case Control::SleepMicrophone:
        return check(d.cameraSetMicrophoneDuringSleepU(v ? 1 : 0), "cameraSetMicrophoneDuringSleepU");
    case Control::AudioAutoGain: return check(d.cameraSetAudioAutoGainU(v != 0), "cameraSetAudioAutoGainU");
    case Control::SleepBackground: return check(d.cameraSetResourceActionU(0, v), "cameraSetResourceActionU");
    case Control::SleepBackgroundMirror:
        return check(d.cameraSetResourceActionU(2, v ? 1 : 0), "cameraSetResourceActionU");
    default: break;
    }
    return Result::unsupported();
}

// ---- gimbal speed ----------------------------------------------------------------

Result SdkBackend::gimbalSpeed(double yawSpeed, double pitchSpeed)
{
    if (!m_dev) return Result::failure(-1);
    const sdk::SdkSpeed s = sdk::sdkGimbalSpeed(yawSpeed, pitchSpeed);
    return check(m_dev->aiSetGimbalSpeedCtrlR(s.pitch, s.pan, 0.0), "aiSetGimbalSpeedCtrlR");
}

Result SdkBackend::gimbalStop()
{
    if (!m_dev) return Result::failure(-1);
    return check(m_dev->aiSetGimbalStop(), "aiSetGimbalStop");
}

// ---- presets and boot position ---------------------------------------------------

Result SdkBackend::readCameraPresets(QList<CameraPreset> &out)
{
    if (!m_dev) return Result::failure(-1);
    Device::DevDataArray ids;
    std::memset(&ids, 0, sizeof(ids));
    Result r = check(m_dev->aiGetGimbalPresetListR(&ids), "aiGetGimbalPresetListR");
    if (!r.ok) return r;
    QList<CameraPreset> list;
    const int n = std::clamp<int>(ids.len, 0, 16);
    for (int i = 0; i < n; ++i) {
        const int id = ids.data_int32[i];
        Device::PresetPosInfo info;
        std::memset(&info, 0, sizeof(info));
        r = check(m_dev->aiGetGimbalPresetInfoWithIdR(&info, id), "aiGetGimbalPresetInfoWithIdR");
        if (!r.ok) return r;
        Device::DevDataArray name;
        std::memset(&name, 0, sizeof(name));
        // The name is in its own record (the info's name field comes back empty).
        const QString n2 = m_dev->aiGetGimbalPresetNameWithIdR(&name, id) == RM_RET_OK ? sdk::nameFromSdk(name) : QString();
        info.id = id;
        list.append(sdk::presetFromSdk(info, n2));
    }
    out = list;
    return Result::success();
}

Result SdkBackend::storeCameraPreset(const CameraPreset &p)
{
    if (!m_dev) return Result::failure(-1);
    // "Add" overwrites a preset with the same id.
    Device::PresetPosInfo info = sdk::presetToSdk(p);
    return check(m_dev->aiAddGimbalPresetR(&info), "aiAddGimbalPresetR");
}

Result SdkBackend::deleteCameraPreset(int id)
{
    if (!m_dev) return Result::failure(-1);
    return check(m_dev->aiDelGimbalPresetR(id), "aiDelGimbalPresetR");
}

Result SdkBackend::renameCameraPreset(int id, const QString &name)
{
    if (!m_dev) return Result::failure(-1);
    return check(m_dev->aiSetGimbalPresetNameWithIdR(sdk::nameToSdk(name), id), "aiSetGimbalPresetNameWithIdR");
}

Result SdkBackend::gotoCameraPreset(int id)
{
    if (!m_dev) return Result::failure(-1);
    return check(m_dev->aiTrgGimbalPresetR(id), "aiTrgGimbalPresetR");
}

Result SdkBackend::readBootPosition(GimbalPosition &out)
{
    if (!m_dev) return Result::failure(-1);
    Device::PresetPosInfo info;
    std::memset(&info, 0, sizeof(info));
    Result r = check(m_dev->aiGetGimbalBootPosR(&info), "aiGetGimbalBootPosR");
    if (r.ok) out = sdk::positionFromSdk(info);
    return r;
}

Result SdkBackend::setBootPosition(const GimbalPosition &p)
{
    if (!m_dev) return Result::failure(-1);
    // Keep the fields the app does not model (the Tiny 2 reports roll 90).
    Device::PresetPosInfo info;
    std::memset(&info, 0, sizeof(info));
    Result r = check(m_dev->aiGetGimbalBootPosR(&info), "aiGetGimbalBootPosR");
    if (!r.ok) return r;
    info.yaw = float(p.yaw);
    info.pitch = float(p.pitch);
    info.zoom = float(clampZoom(p.zoom));
    return check(m_dev->aiSetGimbalBootPosR(info), "aiSetGimbalBootPosR");
}

Result SdkBackend::gotoBootPosition()
{
    if (!m_dev) return Result::failure(-1);
    return check(m_dev->aiTrgGimbalBootPosR(false), "aiTrgGimbalBootPosR");
}

Result SdkBackend::resetBootPosition()
{
    if (!m_dev) return Result::failure(-1);
    return check(m_dev->aiRstGimbalBootPosR(), "aiRstGimbalBootPosR");
}

}  // namespace obsbot
