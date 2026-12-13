#pragma once
// A request for the camera. The UI builds these; the worker executes them in
// order. Adding a feature means: a Kind here, a backend method, a case in
// CameraController::run(), and a control in the UI.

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
    };

    Kind kind = Refresh;
    quint64 id = 0;
    TrackMode mode = TrackMode::Off;
    Fov fov = Fov::Unknown;
    double value = 0.0;
    double value2 = 0.0;
    bool flag = false;
    // For gimbal moves: turn tracking off first, in the same worker step, so
    // the AI does not immediately pull the gimbal back.
    bool stopTrackingFirst = false;

    // Commands on the same channel replace each other while one is in flight.
    enum Channel { ChMode, ChZoom, ChAutoZoom, ChFov, ChGimbal, ChRun, ChRefresh, ChannelCount };
    Channel channel() const
    {
        switch (kind) {
        case SetTrackMode: return ChMode;
        case SetZoom: return ChZoom;
        case SetAutoZoom: return ChAutoZoom;
        case SetFov: return ChFov;
        case Aim:
        case Recentre: return ChGimbal;
        case SetAwake: return ChRun;
        case Refresh: break;
        }
        return ChRefresh;
    }
};

}  // namespace obsbot

Q_DECLARE_METATYPE(obsbot::Command)
