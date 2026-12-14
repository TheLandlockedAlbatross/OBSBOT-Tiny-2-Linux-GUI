#pragma once
// Translate SDK structs into the app's CameraState. Header-only use of the SDK
// (no libdev symbols), so the tests can exercise it without a camera.

#include "CameraTypes.h"

#include <dev/dev.hpp>

#include <vector>

namespace obsbot::sdk {

// Fill run state, tracking mode, zoom, fov, auto-sleep and the settings that
// come with the status block (Controls.h, ControlSource::SdkStatus) from a
// Tiny-family status block.
void applyTinyStatus(const Device::CameraStatus &st, CameraState &out);
// Fill the settings in `which` that the AI status block reports.
void applyAiStatus(const Device::AiStatus &ai, const ControlSet &which, ControlValues &out);
// Capability flags of a Tiny 2 for the settings the SDK drives (V4L2 ones
// are left alone).
void tiny2SdkCaps(ControlCapsArray &caps);

// The boot mode byte: AI mode in the high nibble, sub-mode in the low one
// (measured: Off 0x00, Group 0x10, Full body 0x20, Upper body 0x21).
TrackMode bootModeFromByte(int byte);
int bootModeToByte(TrackMode m);

// The SDK's speed call takes (pitch, pan) with pan positive turning toward
// negative yaw (measured); the app uses the angle signs for both.
struct SdkSpeed {
    double pitch = 0.0;
    double pan = 0.0;
};
SdkSpeed sdkGimbalSpeed(double yawSpeed, double pitchSpeed);

// Preset position records.
CameraPreset presetFromSdk(const Device::PresetPosInfo &p, const QString &name);
Device::PresetPosInfo presetToSdk(const CameraPreset &p);
GimbalPosition positionFromSdk(const Device::PresetPosInfo &p);
// A name from a DevDataArray (bytes, not necessarily terminated).
QString nameFromSdk(const Device::DevDataArray &a);
// UTF-8, cut to kCameraPresetNameMax bytes on a character boundary.
std::string nameToSdk(const QString &name);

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
