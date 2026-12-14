#pragma once
// Plain value types describing the camera. No SDK types leak past this point:
// backends translate SDK structs into these, and the UI only sees these.

#include "Controls.h"

#include <QList>
#include <QMetaType>
#include <QString>
#include <optional>

namespace obsbot {

enum class RunState { Unknown, Awake, Asleep, Privacy };

enum class Fov { Unknown, Wide86, Medium78, Narrow65 };

// Everything the camera's AI can be doing, flattened into one list. The SDK
// splits this into a main mode plus a sub mode for human tracking.
enum class TrackMode {
    Unknown,
    Off,
    FullBody,   // human, normal
    UpperBody,  // human, upper body
    CloseUp,    // human, close-up
    Headless,   // human, head hidden
    LowerBody,  // human, lower body
    Group,
    Hand,
    Whiteboard,
    Desk,
    Switching,  // the camera is changing mode
};

struct DeviceInfo {
    QString model;     // e.g. "OBSBOT Tiny 2"
    QString firmware;  // e.g. "6.0.10.1"
    QString serial;
    QString name;      // the camera's own name, e.g. "OBSBOT_XXXXXXXXXXXXXX" (read only on a Tiny 2)
    bool operator==(const DeviceInfo &) const = default;
};

// A gimbal position with zoom: the camera's boot position and its own presets.
struct GimbalPosition {
    double yaw = 0.0;    // degrees, same convention as CameraState::yaw
    double pitch = 0.0;  // degrees, positive looks down
    double zoom = 1.0;   // 1.0 .. 4.0
    bool operator==(const GimbalPosition &) const = default;
};

// A preset position stored in the camera itself (not the app's PresetStore).
struct CameraPreset {
    int id = 0;          // the camera's slot number, 0 .. kCameraPresetSlots-1
    QString name;
    GimbalPosition position;
    bool operator==(const CameraPreset &) const = default;
};
inline constexpr int kCameraPresetSlots = 3;
inline constexpr int kCameraPresetNameMax = 63;  // bytes of UTF-8

// Why a request did not end with the camera showing the requested value.
enum class FailureKind {
    Error,        // the camera answered the command with an error or not at all
    Refused,      // the command was accepted but the camera's value did not change
    Unsupported,  // this camera does not have the feature
    Inactive,     // an automatic setting is on, so this one has no effect
    NotReady,     // no camera, asleep, or not answering: nothing was sent
};

struct CameraState {
    bool connected = false;
    DeviceInfo info;
    RunState run = RunState::Unknown;
    TrackMode mode = TrackMode::Unknown;

    bool zoomKnown = false;
    double zoom = 1.0;  // 1.0 .. 4.0

    // The Tiny 2 does not report its field of view or auto-zoom setting; these
    // hold what this app last set successfully in this session, if anything.
    Fov fov = Fov::Unknown;
    bool fovReported = false;  // true when the value came from the camera itself
    std::optional<bool> autoZoom;

    bool gimbalKnown = false;
    // Motor angles in degrees, as the SDK reports them. Checked against the
    // picture on a Tiny 2: positive yaw turns toward the left of the
    // unmirrored image, positive pitch looks down.
    double yaw = 0.0;
    double pitch = 0.0;

    int autoSleepSeconds = -1;  // -1 unknown, 0 never

    // The camera is plugged in (info is filled) but does not answer status
    // reads, so it is not treated as connected.
    bool unresponsive = false;

    // ---- settings (see Controls.h) ----
    ControlCapsArray caps{};   // what this camera supports; all unsupported until connected
    ControlValues controls{};  // last values read back; nothing = not read (yet)
    // The camera's own presets and boot position; nothing = not read (yet).
    std::optional<QList<CameraPreset>> cameraPresets;
    std::optional<GimbalPosition> bootPosition;

    bool operator==(const CameraState &) const = default;
};

// ---- Ranges ----------------------------------------------------------------
inline constexpr double kZoomMin = 1.0;
inline constexpr double kZoomMax = 4.0;
inline constexpr double kYawMin = -140.0;
inline constexpr double kYawMax = 140.0;
inline constexpr double kPitchMin = -90.0;  // straight up
// Tilting a Tiny 2 further down than about 70 degrees is its "go to sleep"
// gesture, so manual aim stops well short of that.
inline constexpr double kPitchMax = 55.0;

// Manual gimbal speed, degrees per second (the camera accepts more; this
// keeps hand control controllable).
inline constexpr double kGimbalSpeedMax = 60.0;

double clampZoom(double x);
double clampGimbalSpeed(double degPerSec);
double clampYaw(double deg);
double clampPitch(double deg);

// Status reports zoom as 0..100 for 1x..4x.
double zoomFromRatio(int ratio);
// cameraSetZoomAbsoluteR takes a normalised 1.0..2.0 for 1x..4x.
double normalisedZoom(double x);

// ---- SDK mode numbers (checked against the SDK headers in the SDK backend) -
namespace sdkmode {
inline constexpr int None = 0, Group = 1, Human = 2, Hand = 3, Whiteboard = 4, Desk = 5, Switching = 6;
inline constexpr int SubNormal = 0, SubUpper = 1, SubCloseUp = 2, SubHeadHide = 3, SubLower = 4;
}  // namespace sdkmode

struct SdkMode {
    int mode = 0;
    int sub = 0;
    bool operator==(const SdkMode &) const = default;
};
SdkMode toSdkMode(TrackMode m);
TrackMode fromSdkMode(int mode, int sub);

// Is the AI steering the gimbal (so manual aim would be fought)?
bool isTracking(TrackMode m);
// Human-tracking framings and other selectable modes. False for any value
// outside the enum (e.g. a corrupt settings file).
bool isSelectable(TrackMode m);

QString trackModeLabel(TrackMode m);
QString runStateLabel(RunState r);
QString fovLabel(Fov f);
Fov nextFov(Fov f);
QString failureKindLabel(FailureKind k);

// A narrower field of view is a crop, and the Tiny 2 reports it as zoom: after
// choosing 65° it reads zoom 1.45x (78°: 1.15x, 86°: 1x), and choosing a zoom
// makes it report no field of view. zoomForFov is the zoom the camera reports
// for a field of view; fovForZoom the field of view a reported zoom stands
// for, or Unknown if none.
double zoomForFov(Fov f);
Fov fovForZoom(double zoom);

}  // namespace obsbot

Q_DECLARE_METATYPE(obsbot::CameraState)
Q_DECLARE_METATYPE(obsbot::TrackMode)
Q_DECLARE_METATYPE(obsbot::Fov)
Q_DECLARE_METATYPE(obsbot::FailureKind)
