#include "FakePreviewSource.h"

#include <QLinearGradient>
#include <QPainter>
#include <QRadialGradient>

FakePreviewSource::FakePreviewSource(StateFn state, QObject *parent) : PreviewSource(parent), m_state(std::move(state))
{
    m_timer.setInterval(66);
    connect(&m_timer, &QTimer::timeout, this, &FakePreviewSource::tick);
}

void FakePreviewSource::run(bool on)
{
    if (!on) {
        m_timer.stop();
        setStatus(Status::Off);
        return;
    }
    ++m_opens;
    m_seenMatches = m_matchCount;
    if (m_busy) {
        m_timer.stop();
        setStatus(Status::Error, QStringLiteral("Another app is using the camera's video."), true);
        return;
    }
    setStatus(Status::Starting);
    m_timer.start();
    tick();
}

void FakePreviewSource::setBusy(bool busy)
{
    m_busy = busy;
}

void FakePreviewSource::tick()
{
    const obsbot::CameraState s = m_state ? m_state() : obsbot::CameraState{};
    if (!s.connected) {
        setStatus(Status::NoCamera);
        return;
    }
    if (status() != Status::Live) setStatus(Status::Live);
    QSize size(960, 540);
    size.scale(m_target.boundedTo(QSize(960, 540)), Qt::KeepAspectRatio);
    emit imageReady(render(s, size.isEmpty() ? QSize(960, 540) : size));
}

QImage FakePreviewSource::render(const obsbot::CameraState &s, const QSize &size)
{
    QImage img(size, QImage::Format_RGB32);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    const double w = size.width(), h = size.height();

    if (s.run == obsbot::RunState::Asleep) {
        img.fill(QColor(6, 6, 7));
        return img;
    }

    const double zoom = s.zoomKnown ? s.zoom : 1.0;
    // In manual mode the scene shifts opposite to where the camera points;
    // when tracking, the AI keeps the figure framed.
    const bool tracking = obsbot::isTracking(s.mode);
    const double dx = tracking ? 0.0 : s.yaw / 60.0 * w;  // positive yaw looks left
    const double dy = tracking ? 0.0 : -s.pitch / 45.0 * h;  // positive pitch looks down

    p.translate(w / 2, h / 2);
    p.scale(zoom, zoom);
    p.translate(-w / 2 + dx, -h / 2 + dy);

    // Room: wall, floor, a window and a shelf.
    QLinearGradient wall(0, -h, 0, h * 0.72);
    wall.setColorAt(0, QColor(54, 50, 47));
    wall.setColorAt(1, QColor(88, 80, 72));
    p.fillRect(QRectF(-w, -h, 3 * w, h * 1.72 + h * 0.0), wall);
    p.fillRect(QRectF(-w, h * 0.72, 3 * w, h), QColor(46, 38, 33));
    QLinearGradient win(0, h * 0.1, 0, h * 0.5);
    win.setColorAt(0, QColor(170, 196, 220));
    win.setColorAt(1, QColor(120, 150, 180));
    p.fillRect(QRectF(w * 0.06, h * 0.10, w * 0.22, h * 0.40), win);
    p.setPen(QPen(QColor(60, 56, 52), 6));
    p.drawLine(QPointF(w * 0.17, h * 0.10), QPointF(w * 0.17, h * 0.50));
    p.setPen(Qt::NoPen);
    p.fillRect(QRectF(w * 0.72, h * 0.28, w * 0.20, h * 0.03), QColor(110, 84, 60));
    p.fillRect(QRectF(w * 0.74, h * 0.20, w * 0.03, h * 0.08), QColor(150, 40, 40));
    p.fillRect(QRectF(w * 0.78, h * 0.18, w * 0.025, h * 0.10), QColor(60, 90, 120));

    // Figure.
    const double cx = w * 0.5, top = h * 0.30;
    p.setBrush(QColor(28, 28, 32));
    p.drawRoundedRect(QRectF(cx - w * 0.14, top + h * 0.24, w * 0.28, h * 0.6), w * 0.08, w * 0.08);
    QRadialGradient face(QPointF(cx - w * 0.015, top + h * 0.08), w * 0.07);
    face.setColorAt(0, QColor(222, 182, 150));
    face.setColorAt(1, QColor(170, 128, 100));
    p.setBrush(face);
    p.drawEllipse(QPointF(cx, top + h * 0.1), w * 0.062, h * 0.135);
    p.setBrush(QColor(40, 30, 26));
    p.drawChord(QRectF(cx - w * 0.066, top - h * 0.045, w * 0.132, h * 0.2), 0, 180 * 16);
    return img;
}
