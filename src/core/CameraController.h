#pragma once
// Lives on the camera worker thread. Owns the backend, polls the camera, runs
// commands one at a time, and reports the camera's real state. It never sends
// anything to the camera on its own: connecting only reads.

#include "Command.h"
#include "ICameraBackend.h"

#include <QObject>
#include <array>
#include <memory>

class QTimer;

namespace obsbot {

class DeviceEventRelay;

class CameraController : public QObject {
    Q_OBJECT
public:
    struct Timing {
        int connectedPollMs = 350;
        int searchPollMs = 750;
        int afterCommandMs = 120;
        int failuresBeforeLost = 3;
        // Settings (image, AI) are re-read every this many connected polls
        // (they change rarely, and reading them costs camera round trips).
        int settingsEveryPolls = 6;
        // A gimbal speed move stops unless renewed within this time, so a
        // stuck or closed UI never leaves the camera turning.
        int speedDeadmanMs = 600;
        // While a move is held, the worker reads the gimbal this often, checks
        // the tilt against the downward limit (kPitchMax) and renews the
        // camera's target.
        int speedGuardMs = 100;
        // The target is this far ahead of the camera, in time at the held
        // speed: how far it goes on by itself if the app dies or stalls.
        int speedLookaheadMs = 250;
        // Scales the settings' minimum write intervals (controlMinIntervalMs);
        // tests shorten them.
        double settingIntervalScale = 1.0;
    };

    explicit CameraController(std::unique_ptr<ICameraBackend> backend, QObject *parent = nullptr);
    ~CameraController() override;

    void setTiming(const Timing &t) { m_timing = t; }
    ICameraBackend *backend() const { return m_backend.get(); }

    // Plain-language explanation of a failed command, for the status line.
    static QString describeFailure(const Command &cmd, const Result &r, const CameraState &state);

public slots:
    void start();
    void stop();
    void execute(const obsbot::Command &cmd);
    void pollNow();

signals:
    void stateChanged(const obsbot::CameraState &state);
    // `code` is the backend's result code (0 when ok; kUnsupportedCode when
    // the camera does not have the feature).
    void commandFinished(const obsbot::Command &cmd, bool ok, const QString &error, int code);
    // After every poll, whether or not anything changed: a heartbeat for the
    // UI thread, and the moment a fresh status read (ok) is available.
    void pollCompleted(bool ok);
    // A camera was plugged in or removed. Emitted from the backend's thread
    // as soon as the backend says so, even while this worker is busy.
    void deviceEvent(const QString &serial, bool added);
    // A gimbal speed move was stopped by the worker: it was not renewed in
    // time (atLimit false) or the camera reached the downward tilt limit.
    void gimbalSpeedStopped(bool atLimit);

private:
    void onDevicesChanged();
    bool readInto(CameraState &s);
    void lose(bool unresponsive = false, const DeviceInfo &info = {});
    void publish(const CameraState &s);
    void scheduleQuickPoll();
    Result run(const Command &cmd);
    Result runSpeed(const Command &cmd);
    void stopSpeed(bool notify, bool atLimit);
    void speedGuard();
    Result sendStep(double yaw, double pitch);
    void readExtras(CameraState &s, bool presets, bool boot);
    void afterCommand(const Command &cmd, const Result &r, CameraState &s);

    std::unique_ptr<ICameraBackend> m_backend;
    Timing m_timing;
    QTimer *m_timer = nullptr;
    QTimer *m_quick = nullptr;
    QTimer *m_deadman = nullptr;
    QTimer *m_guard = nullptr;
    CameraState m_state;
    int m_failures = 0;
    int m_pollsSinceSettings = 0;
    // When each setting was last written (steady clock ms; for minimum intervals).
    std::array<qint64, kControlCount> m_lastWrite{};
    bool m_speedActive = false;
    double m_speedYaw = 0.0, m_speedPitch = 0.0;
    double m_holdYaw = 0.0, m_holdPitch = 0.0;  // an axis not moving stays here
    bool m_running = false;
    std::shared_ptr<DeviceEventRelay> m_relay;
};

}  // namespace obsbot
