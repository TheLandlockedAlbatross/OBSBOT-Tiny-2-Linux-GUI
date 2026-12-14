#include "SdkBackend.h"

#include "SdkCalls.h"
#include "SdkStatusMapping.h"

#include <dev/devs.hpp>

#include <QDebug>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace obsbot {

SdkBackend::SdkBackend()
    : m_v4l2(std::make_unique<SystemV4l2Device>(), []() { return V4l2Controls::findTiny2Node(); })
{
}
SdkBackend::~SdkBackend() = default;

Result SdkBackend::check(int rc, const char *what)
{
    return sdk::sdkResult(rc, what);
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
    Result r = sdk::readControls(*m_dev, which, state);
    const Result v = m_v4l2.read(which & controlsFrom(ControlSource::V4l2), state.controls);
    return v.ok ? r : v;
}

Result SdkBackend::setControl(Control c, int value)
{
    if (!m_dev) return Result::failure(-1);
    if (controlSpec(c).source == ControlSource::V4l2) return m_v4l2.set(c, value);
    return sdk::setControl(*m_dev, c, value);
}

// ---- gimbal speed ----------------------------------------------------------------

Result SdkBackend::gimbalMoveTo(double yaw, double pitch, double yawSpeed, double pitchSpeed)
{
    if (!m_dev) return Result::failure(-1);
    static const sdk::HoldCall via = sdk::holdCallFromEnv(std::getenv("OBSBOT_HOLD_CALL"));
    return sdk::gimbalMoveTo(*m_dev, via, yaw, pitch, yawSpeed, pitchSpeed);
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
    return sdk::readCameraPresets(*m_dev, out);
}

Result SdkBackend::storeCameraPreset(const CameraPreset &p)
{
    if (!m_dev) return Result::failure(-1);
    return sdk::storeCameraPreset(*m_dev, p);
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
    return sdk::readBootPosition(*m_dev, out);
}

Result SdkBackend::setBootPosition(const GimbalPosition &p)
{
    if (!m_dev) return Result::failure(-1);
    return sdk::setBootPosition(*m_dev, p);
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
