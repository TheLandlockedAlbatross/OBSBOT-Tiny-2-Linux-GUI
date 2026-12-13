#pragma once
// Drag pad for aiming the gimbal. The white dot is where the camera reports it
// is pointing; the red ring is where it was asked to go (while that is still
// pending). Drag anywhere to move the aim by the drag (Shift: fine, a quarter
// of the movement); a click without a drag does nothing, so a stray click never
// swings the camera. Double-click recentres.

#include <QWidget>

class AimPad : public QWidget {
    Q_OBJECT
public:
    explicit AimPad(QWidget *parent = nullptr);

    // Symmetric ranges: yaw -yawMax..yawMax, pitch -pitchMax..pitchMax.
    void setRange(double yawMax, double pitchMax);
    // The camera's own pitch limits (e.g. -90 up .. 55 down on a Tiny 2).
    void setPitchRange(double pitchMin, double pitchMax);
    // Movement (in pixels) before a press counts as a drag.
    static constexpr double kDeadZone = 4.0;
    static constexpr double kFineFactor = 0.25;
    static constexpr int kMaxHeight = 170;
    // +1: dragging right sends positive yaw; -1: negative.
    void setYawSign(int sign);
    int yawSign() const { return m_yawSign; }
    // +1: dragging up sends positive pitch; -1: negative.
    void setPitchSign(int sign);
    int pitchSign() const { return m_pitchSign; }
    // target = what the UI shows (may be pending); actual = what the camera reported.
    void setPositions(bool known, double targetYaw, double targetPitch, double actualYaw, double actualPitch);

    void setCaption(const QString &text);

    QPointF anglesAt(const QPointF &pos) const;   // (yaw, pitch)
    QPointF pointFor(double yaw, double pitch) const;
    QRectF padRect() const;

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override;
    QSize sizeHint() const override { return {300, heightForWidth(300)}; }
    QSize minimumSizeHint() const override { return {180, heightForWidth(180)}; }

signals:
    void aimRequested(double yaw, double pitch);
    void recentreRequested();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;

private:
    double topPitch() const { return m_pitchSign > 0 ? m_pitchHi : m_pitchLo; }
    double bottomPitch() const { return m_pitchSign > 0 ? m_pitchLo : m_pitchHi; }
    double m_yawMax = 120.0;
    double m_pitchLo = -60.0, m_pitchHi = 60.0;
    int m_yawSign = 1;
    int m_pitchSign = 1;
    bool m_known = false;
    double m_tYaw = 0, m_tPitch = 0, m_aYaw = 0, m_aPitch = 0;
    bool m_pressed = false;
    bool m_dragging = false;
    QPointF m_pressPos;
    double m_startYaw = 0, m_startPitch = 0;
    QString m_caption;
};
