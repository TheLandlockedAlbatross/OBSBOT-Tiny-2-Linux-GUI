#pragma once
// Plain value types describing the camera. No SDK types leak past this point:
// backends translate SDK structs into these, and the UI only sees these.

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
    bool operator==(const DeviceInfo &) const = default;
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

double clampZoom(double x);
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

}  // namespace obsbot

Q_DECLARE_METATYPE(obsbot::CameraState)
Q_DECLARE_METATYPE(obsbot::TrackMode)
Q_DECLARE_METATYPE(obsbot::Fov)
