#pragma once
// A synthetic picture for --fake-camera: a figure in a room that moves with the
// simulated gimbal and zoom, so the UI can be judged without a camera.

#include "CameraTypes.h"
#include "PreviewSource.h"

#include <functional>

class FakePreviewSource : public PreviewSource {
    Q_OBJECT
public:
    using StateFn = std::function<obsbot::CameraState()>;
    explicit FakePreviewSource(StateFn state, QObject *parent = nullptr);
    void setActive(bool on) override;
    void setBusy(bool busy);  // pretend another app holds the video

    static QImage render(const obsbot::CameraState &s, const QSize &size);

private:
    void tick();
    StateFn m_state;
    QTimer m_timer;
    bool m_busy = false;
};
