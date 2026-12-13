#pragma once
// The UI's handle on the camera. Lives on the UI thread and never blocks:
// requests go to the worker through per-channel coalescers, and the state it
// exposes is the camera's reported state with the user's just-requested
// values laid over it until the camera confirms them (or a timeout passes).

#include "CameraController.h"
#include "Coalescer.h"

#include <QObject>
#include <QThread>
#include <QTimer>
#include <array>
#include <functional>
#include <memory>

namespace obsbot {

class CameraClient : public QObject {
    Q_OBJECT
public:
    enum Field { FieldMode, FieldZoom, FieldFov, FieldAim, FieldRun, FieldAutoZoom, FieldCount };
    // What tracking is doing from the user's point of view.
    enum class TrackingPhase {
        Settled,   // the camera reports what was asked for (or nothing was asked)
        Starting,  // a tracking mode was asked for and the camera has not confirmed it
        Stopping,  // tracking off was asked for and the camera has not confirmed it
    };
    using Clock = std::function<qint64()>;

    explicit CameraClient(std::unique_ptr<ICameraBackend> backend, QObject *parent = nullptr);
    ~CameraClient() override;

    // Test hooks; call before start().
    void setClock(Clock clock) { m_clock = std::move(clock); }
    void setControllerTiming(const CameraController::Timing &t) { m_controller->setTiming(t); }
    void setHoldTimeoutMs(int ms) { m_holdMs = ms; }
    void setSearchWindowMs(int ms) { m_searchMs = ms; }
    // No word from the worker for this long means the camera is not answering.
    void setStuckTimeoutMs(int ms) { m_stuckMs = ms; }
    // A mode change counts as refused when, after the command finished, this
    // many status reads disagree and at least this long has passed.
    void setRefusalRule(int polls, int minMs)
    {
        m_refusalPolls = polls;
        m_refusalMinMs = minMs;
    }

    void start();
    // Stops the worker. Returns false if it did not stop within the timeout
    // (a stuck SDK call); the caller should then exit without waiting.
    bool shutdown(int timeoutMs = 2000);

    // What to show: the camera's state with just-requested values laid over it.
    const CameraState &state() const { return m_display; }
    // What the camera last confirmed (e.g. deviceState().zoom is the real zoom
    // while state().zoom may still be the one being asked for).
    const CameraState &deviceState() const { return m_device; }
    // The values most recently asked for (meaningful for fields that are pending).
    const CameraState &requestedState() const { return m_desired; }
    bool isConnected() const { return m_device.connected; }
    bool isPending(Field f) const { return m_holds[f].active; }
    TrackingPhase trackingPhase() const;
    // False while the camera has not answered for a while (a stuck call).
    bool isResponding() const { return m_responding; }
    bool isSearching() const;
    bool canControl() const { return m_device.connected && m_display.run != RunState::Asleep; }

    TrackMode preferredFraming() const { return m_preferred; }
    void setPreferredFraming(TrackMode m);

    // ---- requests: all return immediately ----
    void setTrackMode(TrackMode m);
    void setTracking(bool on);
    void toggleTracking();
    void setZoom(double zoom);
    void stepZoom(double delta);
    void setAutoZoom(bool on);
    void setFov(Fov fov);
    void cycleFov();
    void aim(double yaw, double pitch);
    void nudgeAim(double dYaw, double dPitch);
    void recentre();
    void setAwake(bool awake);
    void toggleAwake();
    void refresh();

    int replacedCommandCount() const;  // how many requests coalescing dropped

signals:
    void stateChanged();
    void connectionChanged(bool connected);
    void message(const QString &text, bool error);
    void commandSent(const obsbot::Command &cmd);
    // The camera did not take up the tracking mode that was asked for.
    void trackingRefused(obsbot::TrackMode wanted);
    void respondingChanged(bool responding);

private:
    void onDeviceState(const obsbot::CameraState &s);
    void onCommandFinished(const obsbot::Command &cmd, bool ok, const QString &error);
    void onPollCompleted(bool ok);
    void onDeviceEvent(const QString &serial, bool added);
    void applyDeviceState(const CameraState &s);
    void heard();
    void checkResponding();
    void checkRefusal();
    void dispatch(const Command &cmd);
    Command make(Command::Kind kind);
    void submit(const Command &cmd);
    void submitGimbal(const Command &cmd);
    bool guard(bool needsAwake);
    void hold(Field f, quint64 id, int extraMs = 0);
    bool matches(Field f) const;
    void releaseHolds();
    void modeRefused(TrackMode wanted);
    static QString modeRefusedText(TrackMode wanted);
    void recompute();
    bool channelBusy(Command::Channel ch) const;
    qint64 now() const { return m_clock(); }

    QThread *m_thread;  // deletes itself later if a camera call is stuck at exit
    CameraController *m_controller = nullptr;
    std::array<Coalescer, Command::ChannelCount> m_channels;

    CameraState m_device;
    CameraState m_desired;
    CameraState m_display;
    struct Hold {
        bool active = false;
        qint64 until = 0;
        quint64 id = 0;
        Command::Channel channel = Command::ChRefresh;
        bool sawSwitching = false;  // mode only: the camera started switching
        bool finished = false;      // mode only: the command was carried out
        qint64 finishedAt = 0;
        int mismatches = 0;         // mode only: status reads since then that disagree
    };
    std::array<Hold, FieldCount> m_holds;

    TrackMode m_preferred = TrackMode::FullBody;
    quint64 m_nextId = 1;
    Clock m_clock;
    QTimer m_holdTimer;
    QTimer m_searchTimer;
    qint64 m_startedAt = -1;
    bool m_everConnected = false;
    bool m_started = false;
    bool m_stopped = false;
    int m_holdMs = 2500;
    int m_searchMs = 6000;
    int m_stuckMs = 4000;
    int m_refusalPolls = 2;
    int m_refusalMinMs = 500;
    qint64 m_lastHeard = 0;
    bool m_responding = true;
    bool m_lostLocally = false;  // unplug seen while the worker was stuck
};

}  // namespace obsbot
