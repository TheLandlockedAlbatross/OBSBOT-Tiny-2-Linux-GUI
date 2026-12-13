#pragma once
// Lives on the camera worker thread. Owns the backend, polls the camera, runs
// commands one at a time, and reports the camera's real state. It never sends
// anything to the camera on its own: connecting only reads.

#include "Command.h"
#include "ICameraBackend.h"

#include <QObject>
#include <atomic>
#include <memory>

class QTimer;

namespace obsbot {

class CameraController : public QObject {
    Q_OBJECT
public:
    struct Timing {
        int connectedPollMs = 350;
        int searchPollMs = 750;
        int afterCommandMs = 120;
        int failuresBeforeLost = 3;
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
    void commandFinished(const obsbot::Command &cmd, bool ok, const QString &error);

private:
    void onDevicesChanged();
    bool readInto(CameraState &s);
    void lose();
    void publish(const CameraState &s);
    void scheduleQuickPoll();
    Result run(const Command &cmd);

    std::unique_ptr<ICameraBackend> m_backend;
    Timing m_timing;
    QTimer *m_timer = nullptr;
    QTimer *m_quick = nullptr;
    CameraState m_state;
    int m_failures = 0;
    bool m_running = false;
    std::shared_ptr<std::atomic<bool>> m_alive = std::make_shared<std::atomic<bool>>(false);
};

}  // namespace obsbot
