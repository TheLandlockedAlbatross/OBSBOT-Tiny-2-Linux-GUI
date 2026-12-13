#pragma once
// The real camera, through the vendor SDK (libdev). Called only from the
// camera worker thread.

#include "ICameraBackend.h"

#include <memory>
#include <string>

class Device;

namespace obsbot {

class SdkBackend : public ICameraBackend {
public:
    SdkBackend();
    ~SdkBackend() override;

    void start(std::function<void()> onDevicesChanged) override;
    void stop() override;
    std::optional<DeviceInfo> findDevice() override;
    Result readStatus(CameraState &state) override;
    Result readGimbal(double &yaw, double &pitch) override;
    void requestFreshStatus() override;
    Result setTrackMode(TrackMode mode) override;
    Result setZoom(double zoom) override;
    Result setAutoZoom(bool on) override;
    Result setFov(Fov fov) override;
    Result aim(double yaw, double pitch) override;
    Result recentre() override;
    Result setAwake(bool awake) override;

private:
    static Result check(int rc, const char *what);

    std::shared_ptr<Device> m_dev;
    std::string m_sn;
    DeviceInfo m_info;
};

}  // namespace obsbot
