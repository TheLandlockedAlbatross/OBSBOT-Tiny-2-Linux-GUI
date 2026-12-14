#pragma once
// Camera settings that are one number each (image, AI, gimbal, device), in
// one table, so that the backends, the worker, the client and the UI treat
// them all the same way: a value, a range, a group, whether the camera can
// read it back, and the capability flags of the connected camera.
//
// Values are in the units the user sees (degrees, kelvin, steps); backends
// translate to and from the device's encoding.

#include <QList>
#include <QMetaType>
#include <QString>
#include <array>
#include <bitset>
#include <optional>

namespace obsbot {

enum class ControlGroup { Image, Ai, Gimbal, Device };

enum class Control : int {
    // ---- Image, UVC controls on the video node (V4L2) ----
    Brightness,               // 0..100
    Contrast,                 // 0..100
    Saturation,               // 0..100
    Hue,                      // 0..100
    Sharpness,                // 0..100
    WhiteBalanceAuto,         // 0/1
    WhiteBalanceTemperature,  // 2000..10000 K, step 100; only while WhiteBalanceAuto is off
    ExposureMode,             // ExposureModeValue
    ExposureTime,             // 1..2500 in 100 µs units; only in manual exposure
    Gain,                     // 1..64; only in manual exposure
    ExposureCompensation,     // -9..+9 thirds of a stop (-3..+3 EV)
    LowLightFrameRate,        // 0/1: let the frame rate drop in low light
    AntiFlicker,              // 0 off, 1 50 Hz, 2 60 Hz
    FocusAuto,                // 0/1 continuous autofocus
    FocusPosition,            // 0..100; only while FocusAuto is off
    // ---- Image, vendor protocol (SDK) ----
    Hdr,                      // 0/1
    FaceExposure,             // 0/1 exposure follows faces
    FaceFocus,                // 0/1 focus follows faces
    MirrorImage,              // 0/1 the camera flips its picture horizontally
    // ---- AI ----
    TrackingSpeed,            // TrackingSpeedValue
    GestureSelect,            // 0/1 select/deselect a target with a gesture
    GestureZoom,              // 0/1 zoom gesture
    GestureDynamicZoom,       // 0/1 dynamic zoom gesture
    GestureDynamicZoomMirror, // 0/1 dynamic zoom gesture direction mirrored
    GestureZoomFactor,        // read only: zoom the zoom gesture goes to, x100 (100..400)
    HandSide,                 // read only: 0 right hand, 1 left hand (hand tracking)
    ZoneTracking,             // 0/1 track only inside the zone below
    ZoneYawMin,               // -120..120 degrees
    ZoneYawMax,               // -120..120 degrees
    ZonePitchMin,             // -90..90 degrees
    ZonePitchMax,             // -90..90 degrees
    ZoneAutoSelect,           // 0/1 pick a target in the zone automatically
    VoiceHiTiny,              // 0/1 voice command "Hi Tiny"
    VoiceSleep,               // 0/1 "Sleep Tiny"
    VoiceTrack,               // 0/1 "Track me"
    VoiceUnlock,              // 0/1 "Unlock me"
    VoiceZoomIn,              // 0/1 "Zoom in"
    VoiceZoomOut,             // 0/1 "Zoom out"
    VoicePreset,              // 0/1 "Preset position 1/2/3"
    VoiceLanguage,            // 0 Chinese, 1 English
    VoiceZoomFactor,          // 0..100: zoom the voice zoom-in goes to (0 = 1x, 100 = 4x)
    // ---- Gimbal ----
    YawReverse,               // 0/1 reverse the pan direction of manual control
    // ---- Device ----
    BootMode,                 // int(TrackMode): tracking mode at power-on
    AutoSleep,                // seconds idle before sleeping, 0 = never
    SleepMicrophone,          // 0/1 microphone stays on while asleep
    AudioAutoGain,            // 0/1
    NoiseCancellation,        // read only
    LedLevel,                 // read only: status light brightness 0..3
    SleepBackground,          // 0..2 image shown while asleep
    SleepBackgroundMirror,    // 0/1
    Orientation,              // read only: 0 landscape, 1 portrait
    FrameRate,                // read only: current video frame rate
    Count
};
inline constexpr int kControlCount = int(Control::Count);
using ControlSet = std::bitset<kControlCount>;

enum class ControlKind { Toggle, Range, Choice };
// Where a control is driven.
enum class ControlSource { V4l2, SdkStatus, SdkAiStatus, SdkQuery };

namespace exposure {
inline constexpr int Auto = 0, Manual = 1, AperturePriority = 3;
}
namespace trackspeed {
inline constexpr int Standard = 0, Headroom = 1, Motion = 2;
}

struct ControlChoice {
    int value = 0;
    QString label;
};

struct ControlSpec {
    Control id = Control::Count;
    ControlGroup group = ControlGroup::Image;
    ControlKind kind = ControlKind::Toggle;
    ControlSource source = ControlSource::SdkStatus;
    QString key;     // stable name for settings files and the CLI, e.g. "white-balance-temperature"
    QString label;   // English, for the UI
    QString unit;    // "K", "°", "s", ... or empty
    int min = 0, max = 1, step = 1, def = 0;  // defaults when the camera does not say
    QList<ControlChoice> choices;             // ControlKind::Choice only
    bool writable = true;                     // false: the Tiny 2 only reports it
    // Persists in the camera across a power cycle, as far as is known: "yes",
    // "no" or "unknown". Documentation only.
    QString persists;
};

// What the connected camera says about a control.
struct ControlCaps {
    bool supported = false;  // the camera has it
    bool readable = false;   // its value can be read back
    bool writable = false;   // it can be changed
    int min = 0, max = 0, step = 1, def = 0;
    bool operator==(const ControlCaps &) const = default;
};
using ControlCapsArray = std::array<ControlCaps, kControlCount>;
using ControlValues = std::array<std::optional<int>, kControlCount>;

const ControlSpec &controlSpec(Control c);
QList<Control> controlsInGroup(ControlGroup g);
QList<Control> allControls();
ControlSet controlsFrom(ControlSource s);
ControlSet allControlSet();
std::optional<Control> controlFromKey(const QString &key);
QString controlGroupLabel(ControlGroup g);
// Label of a value of a Choice or Toggle control ("On", "60 Hz", ...).
QString controlValueLabel(Control c, int value);

// Capability flags from the static table: used when the camera does not
// report ranges itself (SDK controls) and by the simulated camera.
ControlCaps defaultCaps(Control c);

// The value the camera would end up with: clamped to the range and snapped to
// the step; for Choice controls, nothing if the value is not a choice.
std::optional<int> normaliseControlValue(Control c, int value, const ControlCaps &caps);

// The automatic setting that makes `c` ineffective while it is on, if any
// (white balance temperature needs auto white balance off, and so on), and
// whether `c` takes effect given the current values.
std::optional<Control> governingControl(Control c);
bool controlTakesEffect(Control c, const ControlValues &values);

// Settings that are slow to read (one camera round trip each): read on
// connect and after they are changed, not on every settings poll.
ControlSet slowControls();
// The shortest time between two writes of a setting the camera can take, in
// ms (0: none). HDR: a second switch within 3 s is read back at once and then
// undone by the camera when the first one completes (measured on a Tiny 2;
// the SDK header recommends 3 s).
int controlMinIntervalMs(Control c);

}  // namespace obsbot

Q_DECLARE_METATYPE(obsbot::Control)
