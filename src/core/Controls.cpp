#include "Controls.h"

#include "CameraTypes.h"

#include <algorithm>
#include <cmath>

namespace obsbot {

namespace {

ControlSpec toggle(Control id, ControlGroup g, ControlSource src, const char *key, const char *label, int def,
                   bool writable = true)
{
    ControlSpec s;
    s.id = id;
    s.group = g;
    s.kind = ControlKind::Toggle;
    s.source = src;
    s.key = QString::fromLatin1(key);
    s.label = QString::fromUtf8(label);
    s.min = 0;
    s.max = 1;
    s.def = def;
    s.writable = writable;
    s.persists = QStringLiteral("unknown");
    return s;
}

ControlSpec range(Control id, ControlGroup g, ControlSource src, const char *key, const char *label, int min, int max,
                  int step, int def, const char *unit = "", bool writable = true)
{
    ControlSpec s = toggle(id, g, src, key, label, def, writable);
    s.kind = ControlKind::Range;
    s.min = min;
    s.max = max;
    s.step = step;
    s.unit = QString::fromUtf8(unit);
    return s;
}

ControlSpec choice(Control id, ControlGroup g, ControlSource src, const char *key, const char *label,
                   QList<ControlChoice> choices, int def, bool writable = true)
{
    ControlSpec s = toggle(id, g, src, key, label, def, writable);
    s.kind = ControlKind::Choice;
    s.choices = std::move(choices);
    s.min = s.choices.isEmpty() ? 0 : s.choices.first().value;
    s.max = s.min;
    for (const auto &c : s.choices) {
        s.min = std::min(s.min, c.value);
        s.max = std::max(s.max, c.value);
    }
    return s;
}

QList<ControlChoice> bootModeChoices()
{
    QList<ControlChoice> out;
    for (TrackMode m : {TrackMode::Off, TrackMode::FullBody, TrackMode::UpperBody, TrackMode::CloseUp,
                        TrackMode::Headless, TrackMode::LowerBody, TrackMode::Group, TrackMode::Hand,
                        TrackMode::Whiteboard, TrackMode::Desk})
        out.append({int(m), trackModeLabel(m)});
    return out;
}

std::array<ControlSpec, kControlCount> buildTable()
{
    using G = ControlGroup;
    using S = ControlSource;
    using C = Control;
    std::array<ControlSpec, kControlCount> t;
    auto put = [&t](ControlSpec s) { t[size_t(s.id)] = std::move(s); };

    put(range(C::Brightness, G::Image, S::V4l2, "brightness", "Brightness", 0, 100, 1, 50));
    put(range(C::Contrast, G::Image, S::V4l2, "contrast", "Contrast", 0, 100, 1, 50));
    put(range(C::Saturation, G::Image, S::V4l2, "saturation", "Saturation", 0, 100, 1, 50));
    put(range(C::Hue, G::Image, S::V4l2, "hue", "Hue", 0, 100, 1, 50));
    put(range(C::Sharpness, G::Image, S::V4l2, "sharpness", "Sharpness", 0, 100, 1, 50));
    put(toggle(C::WhiteBalanceAuto, G::Image, S::V4l2, "white-balance-auto", "Automatic white balance", 1));
    put(range(C::WhiteBalanceTemperature, G::Image, S::V4l2, "white-balance-temperature", "White balance", 2000,
              10000, 100, 5000, "K"));
    put(choice(C::ExposureMode, G::Image, S::V4l2, "exposure-mode", "Exposure",
               {{exposure::Auto, QStringLiteral("Automatic")},
                {exposure::Manual, QStringLiteral("Manual")},
                {exposure::AperturePriority, QStringLiteral("Aperture priority")}},
               exposure::Auto));
    put(range(C::ExposureTime, G::Image, S::V4l2, "exposure-time", "Shutter time", 1, 2500, 1, 330, "×100 µs"));
    put(range(C::Gain, G::Image, S::V4l2, "gain", "Gain (ISO)", 1, 64, 1, 1));
    put(range(C::ExposureCompensation, G::Image, S::V4l2, "exposure-compensation", "Exposure compensation", -9, 9, 1,
              0, "⅓ EV"));
    put(toggle(C::LowLightFrameRate, G::Image, S::V4l2, "low-light-frame-rate", "Lower frame rate in low light", 0));
    put(choice(C::AntiFlicker, G::Image, S::V4l2, "anti-flicker", "Anti-flicker",
               {{0, QStringLiteral("Off")}, {1, QStringLiteral("50 Hz")}, {2, QStringLiteral("60 Hz")}}, 2));
    put(toggle(C::FocusAuto, G::Image, S::V4l2, "focus-auto", "Autofocus", 1));
    put(range(C::FocusPosition, G::Image, S::V4l2, "focus", "Focus", 0, 100, 1, 0));
    put(toggle(C::Hdr, G::Image, S::SdkStatus, "hdr", "HDR", 0));
    put(toggle(C::FaceExposure, G::Image, S::SdkStatus, "face-exposure", "Face exposure", 0));
    put(toggle(C::FaceFocus, G::Image, S::SdkStatus, "face-focus", "Face focus", 1));
    put(toggle(C::MirrorImage, G::Image, S::SdkStatus, "mirror", "Mirror picture (in the camera)", 0));

    put(choice(C::TrackingSpeed, G::Ai, S::SdkAiStatus, "tracking-speed", "Tracking speed",
               {{trackspeed::Standard, QStringLiteral("Standard")},
                {trackspeed::Headroom, QStringLiteral("Headroom")},
                {trackspeed::Motion, QStringLiteral("Motion")}},
               trackspeed::Standard));
    put(toggle(C::GestureSelect, G::Ai, S::SdkAiStatus, "gesture-select", "Gesture: select target", 1));
    put(toggle(C::GestureZoom, G::Ai, S::SdkAiStatus, "gesture-zoom", "Gesture: zoom", 1));
    put(toggle(C::GestureDynamicZoom, G::Ai, S::SdkAiStatus, "gesture-dynamic-zoom", "Gesture: dynamic zoom", 1));
    put(toggle(C::GestureDynamicZoomMirror, G::Ai, S::SdkAiStatus, "gesture-dynamic-zoom-mirror",
               "Gesture: dynamic zoom direction mirrored", 0));
    put(range(C::GestureZoomFactor, G::Ai, S::SdkAiStatus, "gesture-zoom-factor", "Gesture zoom", 100, 400, 1, 200,
              "×0.01", false));
    put(choice(C::HandSide, G::Ai, S::SdkAiStatus, "hand-side", "Hand tracking follows",
               {{0, QStringLiteral("Right hand")}, {1, QStringLiteral("Left hand")}}, 0, false));
    put(toggle(C::ZoneTracking, G::Ai, S::SdkAiStatus, "zone-tracking", "Track inside a zone only", 0));
    put(range(C::ZoneYawMin, G::Ai, S::SdkQuery, "zone-yaw-min", "Zone left edge", -120, 120, 1, -100, "°"));
    put(range(C::ZoneYawMax, G::Ai, S::SdkQuery, "zone-yaw-max", "Zone right edge", -120, 120, 1, 100, "°"));
    put(range(C::ZonePitchMin, G::Ai, S::SdkQuery, "zone-pitch-min", "Zone top edge", -90, 90, 1, -30, "°"));
    put(range(C::ZonePitchMax, G::Ai, S::SdkQuery, "zone-pitch-max", "Zone bottom edge", -90, 90, 1, 30, "°"));
    put(toggle(C::ZoneAutoSelect, G::Ai, S::SdkQuery, "zone-auto-select", "Pick a target in the zone", 0));
    put(toggle(C::VoiceHiTiny, G::Ai, S::SdkStatus, "voice-hi-tiny", "Voice: “Hi Tiny”", 1));
    put(toggle(C::VoiceSleep, G::Ai, S::SdkStatus, "voice-sleep", "Voice: “Sleep Tiny”", 1));
    put(toggle(C::VoiceTrack, G::Ai, S::SdkStatus, "voice-track", "Voice: “Track me”", 1));
    put(toggle(C::VoiceUnlock, G::Ai, S::SdkStatus, "voice-unlock", "Voice: “Unlock me”", 1));
    put(toggle(C::VoiceZoomIn, G::Ai, S::SdkStatus, "voice-zoom-in", "Voice: “Zoom in”", 1));
    put(toggle(C::VoiceZoomOut, G::Ai, S::SdkStatus, "voice-zoom-out", "Voice: “Zoom out”", 1));
    put(toggle(C::VoicePreset, G::Ai, S::SdkStatus, "voice-preset", "Voice: “Preset position”", 1));
    put(choice(C::VoiceLanguage, G::Ai, S::SdkStatus, "voice-language", "Voice language",
               {{0, QStringLiteral("Chinese")}, {1, QStringLiteral("English")}}, 1));
    put(range(C::VoiceZoomFactor, G::Ai, S::SdkStatus, "voice-zoom", "Voice zoom-in level", 0, 100, 1, 33, "%"));

    put(toggle(C::YawReverse, G::Gimbal, S::SdkAiStatus, "yaw-reverse", "Reverse pan direction", 0));

    put(choice(C::BootMode, G::Device, S::SdkStatus, "boot-mode", "Tracking at power-on", bootModeChoices(),
               int(TrackMode::Off)));
    t[size_t(C::BootMode)].persists = QStringLiteral("yes");
    put(range(C::AutoSleep, G::Device, S::SdkStatus, "auto-sleep", "Sleep when idle after", 0, 32767, 1, 0, "s"));
    put(toggle(C::SleepMicrophone, G::Device, S::SdkStatus, "sleep-microphone", "Microphone on while asleep", 0));
    put(toggle(C::AudioAutoGain, G::Device, S::SdkStatus, "audio-auto-gain", "Microphone automatic gain", 1));
    put(toggle(C::NoiseCancellation, G::Device, S::SdkStatus, "noise-cancellation", "Noise cancellation", 1, false));
    put(range(C::LedLevel, G::Device, S::SdkStatus, "led-level", "Status light brightness", 0, 3, 1, 3, "", false));
    put(choice(C::SleepBackground, G::Device, S::SdkStatus, "sleep-background", "Picture while asleep",
               {{0, QStringLiteral("Image 1")}, {1, QStringLiteral("Image 2")}, {2, QStringLiteral("Image 3")}}, 0));
    put(toggle(C::SleepBackgroundMirror, G::Device, S::SdkStatus, "sleep-background-mirror",
               "Mirror the picture while asleep", 0));
    put(choice(C::Orientation, G::Device, S::SdkStatus, "orientation", "Orientation",
               {{0, QStringLiteral("Landscape")}, {1, QStringLiteral("Portrait")}}, 0, false));
    put(range(C::FrameRate, G::Device, S::SdkStatus, "frame-rate", "Frame rate", 0, 120, 1, 30, "fps", false));
    return t;
}

const std::array<ControlSpec, kControlCount> &table()
{
    static const std::array<ControlSpec, kControlCount> t = buildTable();
    return t;
}

}  // namespace

const ControlSpec &controlSpec(Control c)
{
    const int i = int(c);
    if (i < 0 || i >= kControlCount) {
        static const ControlSpec none;
        return none;
    }
    return table()[size_t(i)];
}

QList<Control> allControls()
{
    QList<Control> out;
    for (int i = 0; i < kControlCount; ++i) out.append(Control(i));
    return out;
}

QList<Control> controlsInGroup(ControlGroup g)
{
    QList<Control> out;
    for (const auto &s : table())
        if (s.group == g) out.append(s.id);
    return out;
}

ControlSet controlsFrom(ControlSource src)
{
    ControlSet out;
    for (const auto &s : table())
        if (s.source == src) out.set(size_t(s.id));
    return out;
}

ControlSet allControlSet()
{
    ControlSet s;
    s.set();
    return s;
}

ControlSet slowControls()
{
    return controlsFrom(ControlSource::SdkQuery);
}

std::optional<Control> controlFromKey(const QString &key)
{
    for (const auto &s : table())
        if (s.key == key) return s.id;
    return std::nullopt;
}

QString controlGroupLabel(ControlGroup g)
{
    switch (g) {
    case ControlGroup::Image: return QStringLiteral("Image");
    case ControlGroup::Ai: return QStringLiteral("AI");
    case ControlGroup::Gimbal: return QStringLiteral("Gimbal");
    case ControlGroup::Device: return QStringLiteral("Device");
    }
    return {};
}

QString controlValueLabel(Control c, int value)
{
    const ControlSpec &s = controlSpec(c);
    switch (s.kind) {
    case ControlKind::Toggle: return value ? QStringLiteral("On") : QStringLiteral("Off");
    case ControlKind::Choice:
        for (const auto &ch : s.choices)
            if (ch.value == value) return ch.label;
        return QStringLiteral("Unknown (%1)").arg(value);
    case ControlKind::Range: break;
    }
    return s.unit.isEmpty() ? QString::number(value) : QStringLiteral("%1 %2").arg(value).arg(s.unit);
}

ControlCaps defaultCaps(Control c)
{
    const ControlSpec &s = controlSpec(c);
    ControlCaps k;
    if (s.id == Control::Count) return k;
    k.supported = true;
    k.readable = true;
    k.writable = s.writable;
    k.min = s.min;
    k.max = s.max;
    k.step = s.step;
    k.def = s.def;
    return k;
}

std::optional<int> normaliseControlValue(Control c, int value, const ControlCaps &caps)
{
    const ControlSpec &s = controlSpec(c);
    if (s.id == Control::Count) return std::nullopt;
    if (s.kind == ControlKind::Choice) {
        for (const auto &ch : s.choices)
            if (ch.value == value) return value;
        return std::nullopt;
    }
    if (s.kind == ControlKind::Toggle) return value ? 1 : 0;
    const int lo = caps.supported ? caps.min : s.min;
    const int hi = caps.supported ? caps.max : s.max;
    const int step = std::max(1, caps.supported ? caps.step : s.step);
    if (hi < lo) return std::nullopt;
    int v = std::clamp(value, lo, hi);
    // Snap to the nearest step from the minimum, staying in range.
    const int k = int(std::lround(double(v - lo) / step));
    v = lo + k * step;
    if (v > hi) v -= step;
    return v;
}

std::optional<Control> governingControl(Control c)
{
    switch (c) {
    case Control::WhiteBalanceTemperature: return Control::WhiteBalanceAuto;
    case Control::ExposureTime:
    case Control::Gain: return Control::ExposureMode;
    case Control::FocusPosition: return Control::FocusAuto;
    default: break;
    }
    return std::nullopt;
}

int controlMinIntervalMs(Control c)
{
    return c == Control::Hdr ? 3000 : 0;
}

bool controlTakesEffect(Control c, const ControlValues &values)
{
    const auto gov = governingControl(c);
    if (!gov) return true;
    const auto v = values[size_t(*gov)];
    if (!v) return true;  // unknown: let the camera decide
    if (*gov == Control::ExposureMode) return *v == exposure::Manual;
    return *v == 0;  // the automatic mode is off
}

}  // namespace obsbot
