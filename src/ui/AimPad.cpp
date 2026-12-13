#include "AimPad.h"

#include "Theme.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

AimPad::AimPad(QWidget *parent) : QWidget(parent)
{
    setCursor(Qt::CrossCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    setToolTip(QStringLiteral("Click or drag to aim the camera. Double-click to recentre. Arrow keys nudge it."));
}

void AimPad::setRange(double yawMax, double pitchMax)
{
    m_yawMax = std::max(1.0, yawMax);
    m_pitchMax = std::max(1.0, pitchMax);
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
    return int(std::round(w * m_pitchMax / m_yawMax));
}

QRectF AimPad::padRect() const
{
    // Keep the pad's aspect equal to the angle ranges, centred in the widget.
    const double aspect = m_pitchMax / m_yawMax;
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
    const double y = std::clamp(m_pitchSign * pitch / m_pitchMax, -1.0, 1.0);
    return {r.center().x() + x * r.width() / 2, r.center().y() - y * r.height() / 2};
}

QPointF AimPad::anglesAt(const QPointF &pos) const
{
    const QRectF r = padRect();
    const double x = std::clamp((pos.x() - r.center().x()) / (r.width() / 2), -1.0, 1.0);
    const double y = std::clamp((r.center().y() - pos.y()) / (r.height() / 2), -1.0, 1.0);
    return {m_yawSign * x * m_yawMax, m_pitchSign * y * m_pitchMax};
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

    // Grid every 30 degrees.
    QColor grid = theme::border();
    p.setPen(QPen(grid, 1));
    for (int d = 30; d < m_yawMax; d += 30)
        for (int s : {-1, 1}) {
            const double x = pointFor(m_yawSign * s * d, 0).x();
            p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
        }
    for (int d = 30; d < m_pitchMax; d += 30)
        for (int s : {-1, 1}) {
            const double y = pointFor(0, m_pitchSign * s * d).y();
            p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
        }
    QColor axis = theme::surface3().lighter(150);
    p.setPen(QPen(axis, 1));
    p.drawLine(QPointF(r.center().x(), r.top()), QPointF(r.center().x(), r.bottom()));
    p.drawLine(QPointF(r.left(), r.center().y()), QPointF(r.right(), r.center().y()));
    p.setClipping(false);
    p.setPen(QPen(theme::border(), 1));
    p.setBrush(Qt::NoBrush);
    p.drawPath(clip);

    if (!m_caption.isEmpty()) {
        QFont f = font();
        f.setPixelSize(11);
        p.setFont(f);
        p.setPen(on ? theme::muted() : theme::dim());
        p.drawText(r.adjusted(8, 0, -8, -5), Qt::AlignLeft | Qt::AlignBottom, m_caption);
    }

    if (!m_known) {
        p.setPen(on ? theme::muted() : theme::dim());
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
    m_dragging = true;
    const QPointF a = anglesAt(e->position());
    emit aimRequested(a.x(), a.y());
}

void AimPad::mouseMoveEvent(QMouseEvent *e)
{
    if (!m_dragging) return;
    const QPointF a = anglesAt(e->position());
    emit aimRequested(a.x(), a.y());
}

void AimPad::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton) m_dragging = false;
}

void AimPad::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton) return;
    m_dragging = false;
    emit recentreRequested();
}
