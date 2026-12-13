#pragma once
// A synthetic picture for --fake-camera: a figure in a room that moves with the
// simulated gimbal and zoom, so the UI can be judged without a camera.

#include "CameraTypes.h"
#include "PreviewSource.h"

#include <QTimer>

#include <functional>

class FakePreviewSource : public PreviewSource {
    Q_OBJECT
public:
    using StateFn = std::function<obsbot::CameraState()>;
    explicit FakePreviewSource(StateFn state, QObject *parent = nullptr);
    // Pretend another app holds the video. Like the real device, this is only
    // noticed when the preview (re)opens it; it is not polled.
    void setBusy(bool busy);
    int openCount() const { return m_opens; }
    // Pretend this many matching cameras are plugged in (noticed at the next open).
    void setMatchingDevices(int n) { m_matchCount = n; }
    int matchingDevices() const override { return m_seenMatches; }  // how often the "device" was opened

    static QImage render(const obsbot::CameraState &s, const QSize &size);

protected:
    void run(bool on) override;

private:
    void tick();
    int m_opens = 0;
    int m_matchCount = 1;
    int m_seenMatches = 1;
    StateFn m_state;
    QTimer m_timer;
    bool m_busy = false;
};
