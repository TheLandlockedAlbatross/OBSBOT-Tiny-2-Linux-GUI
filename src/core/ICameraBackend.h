#pragma once
// The seam between the app and the camera. Implementations are synchronous and
// may block; they are only ever called from the camera worker thread.

#include "CameraTypes.h"

#include <QString>
#include <functional>
#include <optional>

namespace obsbot {

// Result code for a feature the backend or the camera does not have.
inline constexpr int kUnsupportedCode = -100;

struct Result {
    bool ok = true;
    int code = 0;
    QString detail;  // technical detail for logs; UI text is written by the controller
    static Result success() { return {}; }
    static Result failure(int code, QString detail = {}) { return {false, code, std::move(detail)}; }
    static Result unsupported() { return {false, kUnsupportedCode, QStringLiteral("not supported")}; }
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

    // ---- settings (Controls.h) ----
    // What the connected camera supports. Called once per connection, after
    // findDevice() and before the first readControls().
    virtual void readCapabilities(ControlCapsArray &caps) { caps = {}; }
    // Read the controls in `which` that this camera can report into
    // state.controls. Controls it cannot read are left as they are.
    virtual Result readControls(const ControlSet &which, CameraState &state)
    {
        (void)which;
        (void)state;
        return Result::unsupported();
    }
    // `value` is already normalised (Controls.h normaliseControlValue).
    virtual Result setControl(Control c, int value)
    {
        (void)c;
        (void)value;
        return Result::unsupported();
    }

    // ---- hold-to-move ----
    // Go to (yaw, pitch) at about these speeds (degrees per second, magnitudes)
    // and rest there. The worker renews a target a little ahead of the camera
    // while a move is held, so if the app dies or stalls the camera stops by
    // itself at the last target: the firmware has no dead-man for a bare
    // speed command, which turns on until told otherwise (measured).
    virtual Result gimbalMoveTo(double yaw, double pitch, double yawSpeed, double pitchSpeed)
    {
        (void)yaw;
        (void)pitch;
        (void)yawSpeed;
        (void)pitchSpeed;
        return Result::unsupported();
    }
    virtual Result gimbalStop() { return Result::unsupported(); }

    // ---- the camera's own presets and boot position ----
    virtual Result readCameraPresets(QList<CameraPreset> &out)
    {
        (void)out;
        return Result::unsupported();
    }
    // Adds or overwrites the preset with p.id.
    virtual Result storeCameraPreset(const CameraPreset &p)
    {
        (void)p;
        return Result::unsupported();
    }
    virtual Result deleteCameraPreset(int id)
    {
        (void)id;
        return Result::unsupported();
    }
    virtual Result renameCameraPreset(int id, const QString &name)
    {
        (void)id;
        (void)name;
        return Result::unsupported();
    }
    virtual Result gotoCameraPreset(int id)
    {
        (void)id;
        return Result::unsupported();
    }
    virtual Result readBootPosition(GimbalPosition &out)
    {
        (void)out;
        return Result::unsupported();
    }
    virtual Result setBootPosition(const GimbalPosition &p)
    {
        (void)p;
        return Result::unsupported();
    }
    virtual Result gotoBootPosition() { return Result::unsupported(); }
    virtual Result resetBootPosition() { return Result::unsupported(); }
};

}  // namespace obsbot
