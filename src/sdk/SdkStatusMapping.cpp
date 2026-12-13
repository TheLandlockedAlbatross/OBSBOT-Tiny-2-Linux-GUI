#include "SdkStatusMapping.h"

namespace obsbot::sdk {

// The app's mode numbers must match the SDK's.
static_assert(sdkmode::None == Device::AiWorkModeNone);
static_assert(sdkmode::Group == Device::AiWorkModeGroup);
static_assert(sdkmode::Human == Device::AiWorkModeHuman);
static_assert(sdkmode::Hand == Device::AiWorkModeHand);
static_assert(sdkmode::Whiteboard == Device::AiWorkModeWhiteBoard);
static_assert(sdkmode::Desk == Device::AiWorkModeDesk);
static_assert(sdkmode::Switching == Device::AiWorkModeSwitching);
static_assert(sdkmode::SubNormal == Device::AiSubModeNormal);
static_assert(sdkmode::SubUpper == Device::AiSubModeUpperBody);
static_assert(sdkmode::SubCloseUp == Device::AiSubModeCloseUp);
static_assert(sdkmode::SubHeadHide == Device::AiSubModeHeadHide);
static_assert(sdkmode::SubLower == Device::AiSubModeLowerBody);

RunState runStateFromSdk(int devStatus)
{
    switch (devStatus) {
    case Device::DevStatusRun: return RunState::Awake;
    case Device::DevStatusSleep: return RunState::Asleep;
    case Device::DevStatusPrivacy: return RunState::Privacy;
    default: return RunState::Unknown;
    }
}

Fov fovFromSdk(int fov)
{
    switch (fov) {
    case Device::FovType86: return Fov::Wide86;
    case Device::FovType78: return Fov::Medium78;
    case Device::FovType65: return Fov::Narrow65;
    default: return Fov::Unknown;
    }
}

Device::FovType fovToSdk(Fov fov)
{
    switch (fov) {
    case Fov::Medium78: return Device::FovType78;
    case Fov::Narrow65: return Device::FovType65;
    case Fov::Wide86:
    case Fov::Unknown: break;
    }
    return Device::FovType86;
}

void applyTinyStatus(const Device::CameraStatus &st, CameraState &out)
{
    out.run = runStateFromSdk(st.tiny.dev_status);
    out.mode = fromSdkMode(st.tiny.ai_mode, st.tiny.ai_sub_mode);
    out.zoomKnown = true;
    out.zoom = zoomFromRatio(st.tiny.zoom_ratio);
    // The Tiny 2 reports FovTypeNull here; keep whatever the app last set.
    const Fov f = fovFromSdk(st.tiny.fov);
    out.fovReported = f != Fov::Unknown;
    if (out.fovReported) out.fov = f;
    out.autoSleepSeconds = st.tiny.auto_sleep_time;
    // st.tiny.ai_target is the struct length on the Tiny 2, not a target flag,
    // so it is deliberately not used.
}

QString modelName(ObsbotProductType type)
{
    switch (type) {
    case ObsbotProdTiny: return QStringLiteral("OBSBOT Tiny");
    case ObsbotProdTiny4k: return QStringLiteral("OBSBOT Tiny 4K");
    case ObsbotProdTiny2: return QStringLiteral("OBSBOT Tiny 2");
    case ObsbotProdTiny2Lite: return QStringLiteral("OBSBOT Tiny 2 Lite");
    case ObsbotProdTinySE: return QStringLiteral("OBSBOT Tiny SE");
    case ObsbotProdTiny3: return QStringLiteral("OBSBOT Tiny 3");
    case ObsbotProdTiny3Lite: return QStringLiteral("OBSBOT Tiny 3 Lite");
    default: return QStringLiteral("OBSBOT camera");
    }
}

bool isSupported(ObsbotProductType type)
{
    return type == ObsbotProdTiny2;
}

int selectDevice(const std::vector<DeviceCandidate> &list, const QString &currentSerial)
{
    if (!currentSerial.isEmpty()) {
        for (size_t i = 0; i < list.size(); ++i)
            if (list[i].serial == currentSerial && isSupported(list[i].type)) return int(i);
    }
    int best = -1;
    for (size_t i = 0; i < list.size(); ++i) {
        const DeviceCandidate &c = list[i];
        if (!c.inited || !isSupported(c.type) || c.serial.isEmpty()) continue;
        if (best < 0 || c.serial < list[size_t(best)].serial) best = int(i);
    }
    return best;
}

}  // namespace obsbot::sdk
