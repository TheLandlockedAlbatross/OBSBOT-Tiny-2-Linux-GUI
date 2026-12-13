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
    CameraState truth() const;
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

private:
    void delay() const;
    void notify(const QString &serial, bool added);
    bool visibleLocked() const;
    Result setterPrologue(const QString &call, bool needsAwake);

    mutable QMutex m_mutex;
    Options m_opts;
    CameraState m_truth;
    TrackMode m_switchTarget = TrackMode::Off;
    QElapsedTimer m_clock;
    qint64 m_switchUntil = -1;
    qint64 m_pluggedAt = 0;
    int m_failSetters = 0;
    int m_failCode = -3;
    bool m_failReads = false;
    QStringList m_calls;
    QMutex m_cbMutex;
    DevicesChanged m_onChanged;
};

}  // namespace obsbot
