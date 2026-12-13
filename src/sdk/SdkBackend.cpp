#include "SdkBackend.h"

#include "SdkStatusMapping.h"

#include <dev/devs.hpp>

#include <QDebug>
#include <cstring>

namespace obsbot {

SdkBackend::SdkBackend() = default;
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

}  // namespace obsbot
