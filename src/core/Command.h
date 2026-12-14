#pragma once
// A request for the camera. The UI builds these; the worker executes them in
// order. Adding a feature means: a Kind here, a backend method, a case in
// CameraController::run(), and a control in the UI. Settings that are one
// number (Controls.h) need none of that: they all go through SetControl.

#include "CameraTypes.h"

#include <QMetaType>

namespace obsbot {

struct Command {
    enum Kind {
        SetTrackMode,  // mode
        SetZoom,       // value (1..4)
        SetAutoZoom,   // flag
        SetFov,        // fov
        Aim,           // value = yaw, value2 = pitch
        Recentre,
        SetAwake,      // flag
        Refresh,       // re-read state now
        SetControl,    // control, intValue
        GimbalSpeed,   // value = yaw speed, value2 = pitch speed (deg/s); 0,0 stops
        GimbalStop,
        PresetStore,   // intValue = slot id, text = name, value/value2/value3 = yaw/pitch/zoom
        PresetDelete,  // intValue = slot id
        PresetRename,  // intValue = slot id, text = name
        PresetGoto,    // intValue = slot id
        BootPosSet,    // value/value2/value3 = yaw/pitch/zoom
        BootPosGoto,
        BootPosReset,
    };

    Kind kind = Refresh;
    quint64 id = 0;
    TrackMode mode = TrackMode::Off;
    Fov fov = Fov::Unknown;
    double value = 0.0;
    double value2 = 0.0;
    double value3 = 0.0;
    bool flag = false;
    Control control = Control::Count;
    int intValue = 0;
    QString text;
    // For gimbal moves: turn tracking off first, in the same worker step, so
    // the AI does not immediately pull the gimbal back.
    bool stopTrackingFirst = false;

    // Commands on the same channel replace each other while one is in flight.
    // Each setting has its own channel, after ChControlBase.
    enum Channel : int {
        ChMode,
        ChZoom,
        ChAutoZoom,
        ChFov,
        ChGimbal,
        ChRun,
        ChRefresh,
        ChPresets,
        ChBoot,
        ChControlBase,
        ChannelCount = ChControlBase + kControlCount
    };
    Channel channel() const
    {
        switch (kind) {
        case SetTrackMode: return ChMode;
        case SetZoom: return ChZoom;
        case SetAutoZoom: return ChAutoZoom;
        case SetFov: return ChFov;
        case Aim:
        case Recentre:
        case GimbalSpeed:
        case GimbalStop:
        case PresetGoto:
        case BootPosGoto: return ChGimbal;
        case SetAwake: return ChRun;
        case PresetStore:
        case PresetDelete:
        case PresetRename: return ChPresets;
        case BootPosSet:
        case BootPosReset: return ChBoot;
        case SetControl:
            if (int(control) >= 0 && int(control) < kControlCount) return Channel(ChControlBase + int(control));
            break;
        case Refresh: break;
        }
        return ChRefresh;
    }
    // A command that moves the gimbal (and so must turn tracking off first).
    bool movesGimbal() const
    {
        return kind == Aim || kind == Recentre || kind == GimbalSpeed || kind == PresetGoto || kind == BootPosGoto;
    }
};

}  // namespace obsbot

Q_DECLARE_METATYPE(obsbot::Command)
