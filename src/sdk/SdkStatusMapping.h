#pragma once
// Translate SDK structs into the app's CameraState. Header-only use of the SDK
// (no libdev symbols), so the tests can exercise it without a camera.

#include "CameraTypes.h"

#include <dev/dev.hpp>

#include <vector>

namespace obsbot::sdk {

// Fill run state, tracking mode, zoom, fov and auto-sleep from a Tiny-family
// status block.
void applyTinyStatus(const Device::CameraStatus &st, CameraState &out);

RunState runStateFromSdk(int devStatus);
Fov fovFromSdk(int fov);  // Fov::Unknown when the camera does not report it
Device::FovType fovToSdk(Fov fov);
QString modelName(ObsbotProductType type);
// The cameras this app drives: the Tiny 2 (USB 3564:fef8) only.
bool isSupported(ObsbotProductType type);

// What the SDK says about one camera, for choosing which one to drive.
struct DeviceCandidate {
    QString serial;
    ObsbotProductType type = ObsbotProdButt;
    bool inited = false;
};
// Index of the camera to drive, or -1. The camera already in use is kept while
// it is listed; otherwise the initialised Tiny 2 with the lowest serial, so the
// choice does not depend on the SDK's list order.
int selectDevice(const std::vector<DeviceCandidate> &list, const QString &currentSerial);

}  // namespace obsbot::sdk
