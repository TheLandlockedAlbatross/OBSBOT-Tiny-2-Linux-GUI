#include "Jog.h"

#include "Theme.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

using namespace obsbot;

// ---- Jogger -------------------------------------------------------------------

Jogger::Jogger(CameraClient *client, QObject *parent) : QObject(parent), m_client(client)
{
    m_holdTimer.setSingleShot(true);
    m_holdTimer.setInterval(kHoldDelayMs);
    connect(&m_holdTimer, &QTimer::timeout, this, [this]() {
        if (m_held.isEmpty()) return;
        m_speedMode = true;
        update();
    });
    // The camera stopped by itself (the tilt limit, or renewals missed): the
    // hold is over; pressing again starts a new one.
    connect(m_client, &CameraClient::gimbalSpeedStopped, this, [this](bool) {
        m_held.clear();
        m_vector = false;
        m_speedMode = false;
        m_holdTimer.stop();
        update();
    });
}

void Jogger::setSigns(int yawSign, int pitchSign)
{
    m_yawSign = yawSign < 0 ? -1 : 1;
    m_pitchSign = pitchSign < 0 ? -1 : 1;
}

void Jogger::press(int source, int dx, int dy, bool fast)
{
    if (m_held.contains(source)) return;  // a key repeating
    m_held.insert(source, {dx, dy, fast});
    if (m_speedMode) {
        update();  // already moving: add this direction
        return;
    }
    const double step = fast ? kFastStepDeg : kStepDeg;
    m_client->nudgeAim(dx * step * m_yawSign, dy * step * m_pitchSign);
    m_holdTimer.start();
}

void Jogger::release(int source)
{
    if (!m_held.remove(source)) return;
    if (m_held.isEmpty()) m_holdTimer.stop();
    update();
}

void Jogger::setVector(double sx, double sy)
{
    m_vx = std::clamp(sx, -1.0, 1.0);
    m_vy = std::clamp(sy, -1.0, 1.0);
    m_vector = m_vx != 0.0 || m_vy != 0.0;
    update();
}

void Jogger::stop()
{
    m_held.clear();
    m_vector = false;
    m_speedMode = false;
    m_holdTimer.stop();
    update();
}

void Jogger::update()
{
    int dx = 0, dy = 0;
    bool fast = false;
    for (const Held &h : std::as_const(m_held)) {
        dx += h.dx;
        dy += h.dy;
        fast = fast || h.fast;
    }
    dx = std::clamp(dx, -1, 1);
    dy = std::clamp(dy, -1, 1);
    double yaw = 0, pitch = 0;
    if (m_speedMode && (dx || dy)) {
        const double v = fast ? kFastSpeed : kSpeed;
        yaw = dx * v * m_yawSign;
        pitch = dy * v * m_pitchSign;
    } else if (m_vector) {
        yaw = m_vx * kGimbalSpeedMax * m_yawSign;
        pitch = m_vy * kGimbalSpeedMax * m_pitchSign;
    }
    if (yaw != 0.0 || pitch != 0.0) {
        m_client->setGimbalSpeed(yaw, pitch);
    } else {
        if (m_held.isEmpty()) m_speedMode = false;
        m_client->stopGimbal();
    }
    const bool moving = m_client->isGimbalMoving();
    if (moving != m_wasMoving) {
        m_wasMoving = moving;
        emit movingChanged(moving);
    }
}

// ---- JogPad -------------------------------------------------------------------

JogPad::JogPad(Jogger *jogger, QWidget *parent) : QWidget(parent), m_jogger(jogger)
{
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setCursor(Qt::CrossCursor);
    setToolTip(QStringLiteral("Hold to move the camera that way; further from the centre is faster. Letting go "
                              "stops it. With focus, hold the arrow keys."));
    setAccessibleName(QStringLiteral("Move by holding"));
    connect(m_jogger, &Jogger::movingChanged, this, [this]() { update(); });
}

QRectF JogPad::area() const
{
    return QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5);
}

QPointF JogPad::vectorAt(const QPointF &pos) const
{
    const QRectF a = area();
    const double nx = (pos.x() - a.center().x()) / (a.width() / 2.0);
    const double ny = (a.center().y() - pos.y()) / (a.height() / 2.0);  // up is positive
    const double mag = std::hypot(nx, ny);
    if (mag < kDeadZone) return {};
    const double m = std::pow(std::clamp((std::min(mag, 1.0) - kDeadZone) / (1.0 - kDeadZone), 0.0, 1.0), 1.5);
    return {std::clamp(nx / mag * m, -1.0, 1.0), std::clamp(ny / mag * m, -1.0, 1.0)};
}

void JogPad::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF a = area();
    const bool on = isEnabled();
    QPainterPath frame;
    frame.addRoundedRect(a, 8, 8);
    p.fillPath(frame, on ? theme::surface2() : theme::surface());
    p.setPen(QPen(hasFocus() ? theme::focus() : on ? theme::line() : theme::border(), hasFocus() ? 2 : 1,
                  on ? Qt::SolidLine : Qt::DashLine));
    p.drawPath(frame);

    const QPointF c = a.center();
    p.setPen(QPen(theme::border(), 1));
    p.drawLine(QPointF(a.left() + 8, c.y()), QPointF(a.right() - 8, c.y()));
    p.drawLine(QPointF(c.x(), a.top() + 8), QPointF(c.x(), a.bottom() - 8));
    p.setPen(QPen(on ? theme::line() : theme::border(), 1));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(c, a.width() / 2 * kDeadZone, a.height() / 2 * kDeadZone);

    // Arrow heads at the four edges.
    p.setPen(Qt::NoPen);
    p.setBrush(on ? theme::muted() : theme::dim());
    auto tri = [&p](QPointF tip, QPointF b1, QPointF b2) {
        QPainterPath t;
        t.moveTo(tip);
        t.lineTo(b1);
        t.lineTo(b2);
        t.closeSubpath();
        p.drawPath(t);
    };
    tri({a.left() + 8, c.y()}, {a.left() + 15, c.y() - 5}, {a.left() + 15, c.y() + 5});
    tri({a.right() - 8, c.y()}, {a.right() - 15, c.y() - 5}, {a.right() - 15, c.y() + 5});
    tri({c.x(), a.top() + 8}, {c.x() - 5, a.top() + 15}, {c.x() + 5, a.top() + 15});
    tri({c.x(), a.bottom() - 8}, {c.x() - 5, a.bottom() - 15}, {c.x() + 5, a.bottom() - 15});

    if (m_holding && on) {
        p.setPen(QPen(theme::text(), 2));
        p.drawLine(c, m_at);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(Qt::white));
        p.drawEllipse(m_at, 6, 6);
        const QPointF v = vectorAt(m_at);
        const double speed = std::hypot(v.x(), v.y()) * kGimbalSpeedMax;
        p.setPen(theme::text());
        QFont f = font();
        f.setPixelSize(12);
        p.setFont(f);
        p.drawText(a.adjusted(10, 6, -10, -6), Qt::AlignRight | Qt::AlignTop,
                   speed > 0 ? QStringLiteral("%1°/s").arg(qRound(speed)) : QStringLiteral("Stopped"));
    }
}

void JogPad::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton) return QWidget::mousePressEvent(e);
    m_holding = true;
    m_at = e->position();
    const QPointF v = vectorAt(m_at);
    m_jogger->setVector(v.x(), v.y());
    update();
}

void JogPad::mouseMoveEvent(QMouseEvent *e)
{
    if (!m_holding) return;
    m_at = e->position();
    const QPointF v = vectorAt(m_at);
    m_jogger->setVector(v.x(), v.y());
    update();
}

void JogPad::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton) letGo();
}

void JogPad::focusOutEvent(QFocusEvent *e)
{
    letGo();
    QWidget::focusOutEvent(e);
}

void JogPad::hideEvent(QHideEvent *e)
{
    letGo();
    QWidget::hideEvent(e);
}

void JogPad::letGo()
{
    if (!m_holding) return;
    m_holding = false;
    m_jogger->setVector(0, 0);
    update();
}
