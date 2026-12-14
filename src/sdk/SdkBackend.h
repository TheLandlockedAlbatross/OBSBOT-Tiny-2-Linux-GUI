#pragma once
// The real camera, through the vendor SDK (libdev). Called only from the
// camera worker thread.

#include "ICameraBackend.h"
#include "V4l2Controls.h"

#include <memory>
#include <string>

class Device;

namespace obsbot {

class SdkBackend : public ICameraBackend {
public:
    SdkBackend();  // image settings through the Tiny 2's own video node
    ~SdkBackend() override;

    void start(DevicesChanged onDevicesChanged) override;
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
    void readCapabilities(ControlCapsArray &caps) override;
    Result readControls(const ControlSet &which, CameraState &state) override;
    Result setControl(Control c, int value) override;
    Result gimbalSpeed(double yawSpeed, double pitchSpeed) override;
    Result gimbalStop() override;
    Result readCameraPresets(QList<CameraPreset> &out) override;
    Result storeCameraPreset(const CameraPreset &p) override;
    Result deleteCameraPreset(int id) override;
    Result renameCameraPreset(int id, const QString &name) override;
    Result gotoCameraPreset(int id) override;
    Result readBootPosition(GimbalPosition &out) override;
    Result setBootPosition(const GimbalPosition &p) override;
    Result gotoBootPosition() override;
    Result resetBootPosition() override;

private:
    static Result check(int rc, const char *what);
    Result setSdkControl(Control c, int value);
    V4l2Controls m_v4l2;

    std::shared_ptr<Device> m_dev;
    std::string m_sn;
    DeviceInfo m_info;
};

}  // namespace obsbot
