#pragma once
// An in-memory camera for tests and for `--fake-camera`. Thread-safe: the
// worker calls the ICameraBackend methods while tests poke the controls.

#include "ICameraBackend.h"

#include <QElapsedTimer>
#include <QMutex>
#include <QStringList>

namespace obsbot {

class FakeBackend : public ICameraBackend {
public:
    struct Options {
        int latencyMs = 0;       // every call blocks this long
        int modeSwitchMs = 0;    // reads say "Switching" this long after a mode change
        int detectDelayMs = 0;   // a plugged camera becomes visible after this long
        bool plugged = true;
        bool reportsFov = false; // like the Tiny 2, which does not report FOV
        bool personInView = true; // without one, single-person modes fall back to Off
        // Like the Tiny 2: a field of view is a crop the camera reports as
        // zoom (65° reads 1.45x), and a zoom request makes it report no FOV.
        bool fovIsCrop = true;
        // After a setting is written, reads still report the old value this
        // long (a camera that applies or reports a change late).
        int controlReadbackLagMs = 0;
    };

    FakeBackend();
    explicit FakeBackend(Options opts);

    // ---- test/simulation controls, callable from any thread ----
    void plug();
    void unplug();
    void setLatency(int ms);
    void failNextCalls(int n, int code = -3);  // next n setter calls fail
    void failReads(bool fail);                 // status/gimbal reads fail
    void setTruth(const CameraState &s);       // what the camera "really" is
    void setPersonInView(bool on);
    CameraState truth() const;                 // includes motion so far
    // Settings: what the simulated camera supports (default: a Tiny 2).
    void setCaps(Control c, const ControlCaps &caps);
    // The camera accepts the setting but keeps its value (a refusal).
    void ignoreControl(Control c, bool ignore = true);
    // The same for a whole kind of call: "setZoom", "aim", "setFov",
    // "setAwake", "setAutoZoom", "storePreset", "setBootPosition".
    void ignoreCalls(const QString &name, bool ignore = true);
    // Change a setting behind the app's back (e.g. by gesture or voice).
    void setControlTruth(Control c, int value);
    // The app is gone (killed, crashed): from now on nothing it sends reaches
    // the camera, and nobody stops it. Whatever motion the camera was given
    // goes on as the camera would carry it out on its own.
    void sever();
    double yawSpeed() const;                   // how fast it turns now, deg/s
    double pitchSpeed() const;
    // A bare speed command, like the SDK's aiSetGimbalSpeedCtrlR: the camera
    // turns until countermanded, whatever happens to the app. The app no
    // longer uses one; kept to show what it would do.
    Result gimbalSpeed(double yawSpeed, double pitchSpeed);
    QStringList calls() const;                 // setter calls, in order
    int setterCallCount() const;
    void clearCalls();

    // ---- ICameraBackend ----
    void start(DevicesChanged onDevicesChanged) override;
    void stop() override;
    std::optional<DeviceInfo> findDevice() override;
    Result readStatus(CameraState &state) override;
    Result readGimbal(double &yaw, double &pitch) override;
    void requestFreshStatus() override;
    Result setTrackMode(TrackMode mode) override;
    Result setZoom(double zoom) override;
    Result setAutoZoom(bool on) override;
    Result setFov(Fov fov) override;
    Result aim(double yaw, double pitch) override;
    Result recentre() override;
    Result setAwake(bool awake) override;
    void readCapabilities(ControlCapsArray &caps) override;
    Result readControls(const ControlSet &which, CameraState &state) override;
    Result setControl(Control c, int value) override;
    Result gimbalMoveTo(double yaw, double pitch, double yawSpeed, double pitchSpeed) override;
    Result gimbalStop() override;
    Result readCameraPresets(QList<CameraPreset> &out) override;
    Result storeCameraPreset(const CameraPreset &p) override;
    Result deleteCameraPreset(int id) override;
    Result renameCameraPreset(int id, const QString &name) override;
    Result gotoCameraPreset(int id) override;
    Result readBootPosition(GimbalPosition &out) override;
    Result setBootPosition(const GimbalPosition &p) override;
    Result gotoBootPosition() override;
    Result resetBootPosition() override;

private:
    void integrateSpeedLocked() const;
    void delay() const;
    void notify(const QString &serial, bool added);
    bool visibleLocked() const;
    Result setterPrologue(const QString &call, bool needsAwake);
    std::optional<int> reportedLocked(int control) const;

    mutable QMutex m_mutex;
    Options m_opts;
    mutable CameraState m_truth;  // mutable: motion is integrated on every look
    TrackMode m_switchTarget = TrackMode::Off;
    QElapsedTimer m_clock;
    qint64 m_switchUntil = -1;
    qint64 m_pluggedAt = 0;
    int m_failSetters = 0;
    int m_failCode = -3;
    bool m_failReads = false;
    QStringList m_calls;
    ControlCapsArray m_caps;
    ControlSet m_ignored;
    ControlValues m_lagValue{};                   // reported until m_lagUntil
    std::array<qint64, kControlCount> m_lagUntil{};
    QStringList m_ignoredCalls;
    double m_yawSpeed = 0.0, m_pitchSpeed = 0.0;
    mutable qint64 m_speedSince = 0;
    // A move to a target at a speed: it ends at the target.
    mutable bool m_moving = false;
    double m_targetYaw = 0.0, m_targetPitch = 0.0;
    double m_moveYawSpeed = 0.0, m_movePitchSpeed = 0.0;
    bool m_severed = false;
    QList<CameraPreset> m_presets;
    QMutex m_cbMutex;
    DevicesChanged m_onChanged;
};

}  // namespace obsbot
