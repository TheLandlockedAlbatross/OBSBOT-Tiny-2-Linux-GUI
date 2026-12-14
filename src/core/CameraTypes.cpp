#include "CameraTypes.h"

#include <algorithm>
#include <cmath>

namespace obsbot {

double clampZoom(double x)
{
    if (std::isnan(x)) return kZoomMin;
    return std::clamp(x, kZoomMin, kZoomMax);
}
double clampGimbalSpeed(double d)
{
    return std::isnan(d) ? 0.0 : std::clamp(d, -kGimbalSpeedMax, kGimbalSpeedMax);
}
double clampYaw(double d) { return std::isnan(d) ? 0.0 : std::clamp(d, kYawMin, kYawMax); }
double clampPitch(double d) { return std::isnan(d) ? 0.0 : std::clamp(d, kPitchMin, kPitchMax); }

double zoomFromRatio(int ratio)
{
    return clampZoom(1.0 + std::clamp(ratio, 0, 100) * 3.0 / 100.0);
}

double normalisedZoom(double x)
{
    return 1.0 + (clampZoom(x) - 1.0) / 3.0;
}

SdkMode toSdkMode(TrackMode m)
{
    using namespace sdkmode;
    switch (m) {
    case TrackMode::FullBody: return {Human, SubNormal};
    case TrackMode::UpperBody: return {Human, SubUpper};
    case TrackMode::CloseUp: return {Human, SubCloseUp};
    case TrackMode::Headless: return {Human, SubHeadHide};
    case TrackMode::LowerBody: return {Human, SubLower};
    case TrackMode::Group: return {Group, 0};
    case TrackMode::Hand: return {Hand, 0};
    case TrackMode::Whiteboard: return {Whiteboard, 0};
    case TrackMode::Desk: return {Desk, 0};
    case TrackMode::Off:
    case TrackMode::Unknown:
    case TrackMode::Switching: break;
    }
    return {None, 0};
}

TrackMode fromSdkMode(int mode, int sub)
{
    using namespace sdkmode;
    switch (mode) {
    case None: return TrackMode::Off;
    case Group: return TrackMode::Group;
    case Hand: return TrackMode::Hand;
    case Whiteboard: return TrackMode::Whiteboard;
    case Desk: return TrackMode::Desk;
    case Switching: return TrackMode::Switching;
    case Human:
        switch (sub) {
        case SubNormal: return TrackMode::FullBody;
        case SubUpper: return TrackMode::UpperBody;
        case SubCloseUp: return TrackMode::CloseUp;
        case SubHeadHide: return TrackMode::Headless;
        case SubLower: return TrackMode::LowerBody;
        default: return TrackMode::FullBody;
        }
    default: return TrackMode::Unknown;
    }
}

bool isTracking(TrackMode m)
{
    return m == TrackMode::Switching || isSelectable(m);
}

bool isSelectable(TrackMode m)
{
    switch (m) {
    case TrackMode::FullBody:
    case TrackMode::UpperBody:
    case TrackMode::CloseUp:
    case TrackMode::Headless:
    case TrackMode::LowerBody:
    case TrackMode::Group:
    case TrackMode::Hand:
    case TrackMode::Whiteboard:
    case TrackMode::Desk: return true;
    case TrackMode::Unknown:
    case TrackMode::Off:
    case TrackMode::Switching: break;
    }
    return false;
}

QString trackModeLabel(TrackMode m)
{
    switch (m) {
    case TrackMode::Unknown: return QStringLiteral("Unknown");
    case TrackMode::Off: return QStringLiteral("Off");
    case TrackMode::FullBody: return QStringLiteral("Full body");
    case TrackMode::UpperBody: return QStringLiteral("Upper body");
    case TrackMode::CloseUp: return QStringLiteral("Close-up");
    case TrackMode::Headless: return QStringLiteral("Head hidden");
    case TrackMode::LowerBody: return QStringLiteral("Lower body");
    case TrackMode::Group: return QStringLiteral("Group");
    case TrackMode::Hand: return QStringLiteral("Hand");
    case TrackMode::Whiteboard: return QStringLiteral("Whiteboard");
    case TrackMode::Desk: return QStringLiteral("Desk");
    case TrackMode::Switching: return QStringLiteral("Switching");
    }
    return {};
}

QString runStateLabel(RunState r)
{
    switch (r) {
    case RunState::Awake: return QStringLiteral("Awake");
    case RunState::Asleep: return QStringLiteral("Asleep");
    case RunState::Privacy: return QStringLiteral("Privacy");
    case RunState::Unknown: break;
    }
    return QStringLiteral("Unknown");
}

QString fovLabel(Fov f)
{
    switch (f) {
    case Fov::Wide86: return QStringLiteral("86°");
    case Fov::Medium78: return QStringLiteral("78°");
    case Fov::Narrow65: return QStringLiteral("65°");
    case Fov::Unknown: break;
    }
    return QStringLiteral("—");
}

Fov nextFov(Fov f)
{
    switch (f) {
    case Fov::Wide86: return Fov::Medium78;
    case Fov::Medium78: return Fov::Narrow65;
    case Fov::Narrow65:
    case Fov::Unknown: break;
    }
    return Fov::Wide86;
}

double zoomForFov(Fov f)
{
    // Measured on a Tiny 2 (firmware 6.0.10.1): status zoom 0 / 5 / 15 of 100.
    switch (f) {
    case Fov::Medium78: return zoomFromRatio(5);
    case Fov::Narrow65: return zoomFromRatio(15);
    case Fov::Wide86:
    case Fov::Unknown: break;
    }
    return 1.0;
}

Fov fovForZoom(double zoom)
{
    for (Fov f : {Fov::Wide86, Fov::Medium78, Fov::Narrow65})
        if (std::abs(zoom - zoomForFov(f)) < 0.015) return f;
    return Fov::Unknown;
}

QString failureKindLabel(FailureKind k)
{
    switch (k) {
    case FailureKind::Error: return QStringLiteral("error");
    case FailureKind::Refused: return QStringLiteral("refused");
    case FailureKind::Unsupported: return QStringLiteral("unsupported");
    case FailureKind::Inactive: return QStringLiteral("inactive");
    case FailureKind::NotReady: return QStringLiteral("not ready");
    }
    return {};
}

}  // namespace obsbot
