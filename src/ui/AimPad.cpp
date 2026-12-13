#include "AimPad.h"

#include "Theme.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

AimPad::AimPad(QWidget *parent) : QWidget(parent)
{
    setCursor(Qt::OpenHandCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    setToolTip(QStringLiteral("Drag to move the camera (Shift: fine). A click alone does nothing. "
                              "Double-click to recentre. Arrow keys nudge it."));
}

void AimPad::setRange(double yawMax, double pitchMax)
{
    m_yawMax = std::max(1.0, yawMax);
    setPitchRange(-std::max(1.0, pitchMax), std::max(1.0, pitchMax));
}

void AimPad::setPitchRange(double pitchMin, double pitchMax)
{
    if (pitchMax - pitchMin < 1.0) pitchMax = pitchMin + 1.0;
    m_pitchLo = pitchMin;
    m_pitchHi = pitchMax;
    updateGeometry();
    update();
}

void AimPad::setYawSign(int sign)
{
    m_yawSign = sign < 0 ? -1 : 1;
    update();
}

void AimPad::setPitchSign(int sign)
{
    m_pitchSign = sign < 0 ? -1 : 1;
    update();
}

void AimPad::setPositions(bool known, double ty, double tp, double ay, double ap)
{
    if (known == m_known && ty == m_tYaw && tp == m_tPitch && ay == m_aYaw && ap == m_aPitch) return;
    m_known = known;
    m_tYaw = ty;
    m_tPitch = tp;
    m_aYaw = ay;
    m_aPitch = ap;
    update();
}

void AimPad::setCaption(const QString &text)
{
    if (text == m_caption) return;
    m_caption = text;
    update();
}

int AimPad::heightForWidth(int w) const
{
    // Wider than this only wastes height; the pad keeps its aspect, centred.
    return std::min(kMaxHeight, int(std::round(w * (m_pitchHi - m_pitchLo) / (2 * m_yawMax))));
}

QRectF AimPad::padRect() const
{
    // Keep the pad's aspect equal to the angle ranges, centred in the widget.
    const double aspect = (m_pitchHi - m_pitchLo) / (2 * m_yawMax);
    QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
    if (r.height() > r.width() * aspect) {
        const double h = r.width() * aspect;
        r.setTop(r.center().y() - h / 2);
        r.setHeight(h);
    } else {
        const double w = r.height() / aspect;
        r.setLeft(r.center().x() - w / 2);
        r.setWidth(w);
    }
    return r;
}

QPointF AimPad::pointFor(double yaw, double pitch) const
{
    const QRectF r = padRect();
    const double x = std::clamp(m_yawSign * yaw / m_yawMax, -1.0, 1.0);
    const double top = topPitch(), bottom = bottomPitch();
    const double t = std::clamp((pitch - top) / (bottom - top), 0.0, 1.0);
    return {r.center().x() + x * r.width() / 2, r.top() + t * r.height()};
}

QPointF AimPad::anglesAt(const QPointF &pos) const
{
    const QRectF r = padRect();
    const double x = std::clamp((pos.x() - r.center().x()) / (r.width() / 2), -1.0, 1.0);
    const double t = std::clamp((pos.y() - r.top()) / r.height(), 0.0, 1.0);
    const double top = topPitch(), bottom = bottomPitch();
    return {m_yawSign * x * m_yawMax, top + t * (bottom - top)};
}

void AimPad::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool on = isEnabled();
    const QRectF r = padRect();

    QPainterPath clip;
    clip.addRoundedRect(r, 8, 8);
    p.fillPath(clip, theme::surface2());
    p.setClipPath(clip);

    // Grid every 30 degrees from straight ahead.
    p.setPen(QPen(theme::border(), 1));
    for (int d = 30; d < m_yawMax; d += 30)
        for (int s : {-1, 1}) {
            const double x = pointFor(s * d, 0).x();
            p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
        }
    for (int d = 30; d < std::max(-m_pitchLo, m_pitchHi); d += 30)
        for (int s : {-1, 1}) {
            const double pitch = s * d;
            if (pitch <= m_pitchLo || pitch >= m_pitchHi) continue;
            const double y = pointFor(0, pitch).y();
            p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
        }
    p.setPen(QPen(theme::track(), 1));
    const QPointF centre = pointFor(0, 0);
    p.drawLine(QPointF(centre.x(), r.top()), QPointF(centre.x(), r.bottom()));
    p.drawLine(QPointF(r.left(), centre.y()), QPointF(r.right(), centre.y()));
    p.setClipping(false);
    p.setPen(QPen(on ? theme::line() : theme::border(), 1));
    p.setBrush(Qt::NoBrush);
    p.drawPath(clip);

    QFont f = font();
    f.setPixelSize(11);
    p.setFont(f);
    p.setPen(on ? theme::muted() : theme::dim());
    if (!m_caption.isEmpty()) p.drawText(r.adjusted(8, 0, -8, -5), Qt::AlignLeft | Qt::AlignBottom, m_caption);
    // The edge nearest the sleep gesture is the camera's limit, not the pad's.
    const QString limit = QStringLiteral("%1° %2 limit")
                              .arg(qRound(std::abs(bottomPitch())))
                              .arg(bottomPitch() > 0 ? QStringLiteral("down") : QStringLiteral("up"));
    p.drawText(r.adjusted(8, 0, -8, -5), Qt::AlignRight | Qt::AlignBottom, limit);

    if (!m_known) {
        p.setPen(on ? theme::muted() : theme::dim());
        f.setPixelSize(12);
        p.setFont(f);
        p.drawText(r, Qt::AlignCenter, QStringLiteral("Position not known yet"));
        return;
    }

    const QPointF actual = pointFor(m_aYaw, m_aPitch);
    const QPointF target = pointFor(m_tYaw, m_tPitch);
    const bool pending = std::hypot(target.x() - actual.x(), target.y() - actual.y()) > 3.0;

    if (pending && on) {
        p.setPen(QPen(theme::accent(), 1.5, Qt::DashLine));
        p.drawLine(actual, target);
        p.setPen(QPen(theme::accent(), 2));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(target, 9, 9);
    }
    p.setPen(QPen(theme::bg(), 2));
    p.setBrush(on ? QColor(Qt::white) : theme::dim());
    p.drawEllipse(actual, 6.5, 6.5);
}

void AimPad::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton) return;
    m_pressed = true;
    m_dragging = false;
    m_pressPos = e->position();
    // Start from where the camera is going (or is), so a drag moves it by the
    // drag, wherever on the pad it starts.
    m_startYaw = m_known ? m_tYaw : 0.0;
    m_startPitch = m_known ? m_tPitch : 0.0;
}

void AimPad::mouseMoveEvent(QMouseEvent *e)
{
    if (!m_pressed) return;
    const QPointF d = e->position() - m_pressPos;
    if (!m_dragging && std::hypot(d.x(), d.y()) < kDeadZone) return;
    if (!m_dragging) {
        m_dragging = true;
        setCursor(Qt::ClosedHandCursor);
    }
    const QRectF r = padRect();
    const double fine = (e->modifiers() & Qt::ShiftModifier) ? kFineFactor : 1.0;
    const double degPerPxX = 2 * m_yawMax / std::max(1.0, r.width());
    const double degPerPxY = (bottomPitch() - topPitch()) / std::max(1.0, r.height());
    const double yaw = std::clamp(m_startYaw + m_yawSign * d.x() * degPerPxX * fine, -m_yawMax, m_yawMax);
    const double pitch = std::clamp(m_startPitch + d.y() * degPerPxY * fine, m_pitchLo, m_pitchHi);
    emit aimRequested(yaw, pitch);
}

void AimPad::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton) return;
    m_pressed = false;
    m_dragging = false;
    setCursor(Qt::OpenHandCursor);
}

void AimPad::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton) return;
    m_pressed = false;
    m_dragging = false;
    emit recentreRequested();
}
