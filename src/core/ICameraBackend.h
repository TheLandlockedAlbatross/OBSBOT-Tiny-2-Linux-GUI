#pragma once
// The seam between the app and the camera. Implementations are synchronous and
// may block; they are only ever called from the camera worker thread.

#include "CameraTypes.h"

#include <QString>
#include <functional>
#include <optional>

namespace obsbot {

struct Result {
    bool ok = true;
    int code = 0;
    QString detail;  // technical detail for logs; UI text is written by the controller
    static Result success() { return {}; }
    static Result failure(int code, QString detail = {}) { return {false, code, std::move(detail)}; }
};

class ICameraBackend {
public:
    virtual ~ICameraBackend() = default;

    // Begin looking for cameras. onDevicesChanged may be called from any thread
    // whenever a camera is plugged in (added) or removed, with its serial
    // (empty if unknown). After stop() returns it must not be called again.
    using DevicesChanged = std::function<void(const QString &serial, bool added)>;
    virtual void start(DevicesChanged onDevicesChanged) = 0;
    virtual void stop() = 0;

    // A connected, ready, supported camera, or nothing. Keeps returning the same
    // camera while it stays plugged in.
    virtual std::optional<DeviceInfo> findDevice() = 0;

    // Fill run state, mode, zoom, fov (and fovReported), auto-sleep.
    virtual Result readStatus(CameraState &state) = 0;
    virtual Result readGimbal(double &yaw, double &pitch) = 0;
    // Ask the camera for fresh status soon (status reads may be cached).
    virtual void requestFreshStatus() {}

    virtual Result setTrackMode(TrackMode mode) = 0;
    virtual Result setZoom(double zoom) = 0;  // 1..4
    virtual Result setAutoZoom(bool on) = 0;
    virtual Result setFov(Fov fov) = 0;
    virtual Result aim(double yaw, double pitch) = 0;
    virtual Result recentre() = 0;
    virtual Result setAwake(bool awake) = 0;
};

}  // namespace obsbot
