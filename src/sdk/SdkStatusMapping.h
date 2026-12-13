#pragma once
// Translate SDK structs into the app's CameraState. Header-only use of the SDK
// (no libdev symbols), so the tests can exercise it without a camera.

#include "CameraTypes.h"

#include <dev/dev.hpp>

namespace obsbot::sdk {

// Fill run state, tracking mode, zoom, fov and auto-sleep from a Tiny-family
// status block.
void applyTinyStatus(const Device::CameraStatus &st, CameraState &out);

RunState runStateFromSdk(int devStatus);
Fov fovFromSdk(int fov);  // Fov::Unknown when the camera does not report it
Device::FovType fovToSdk(Fov fov);
QString modelName(ObsbotProductType type);
bool isSupported(ObsbotProductType type);

}  // namespace obsbot::sdk
