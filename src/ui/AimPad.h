#pragma once
// Drag pad for aiming the gimbal. The white dot is where the camera reports it
// is pointing; the red ring is where it was asked to go (while that is still
// pending). Click or drag to aim, double-click to recentre.

#include <QWidget>

class AimPad : public QWidget {
    Q_OBJECT
public:
    explicit AimPad(QWidget *parent = nullptr);

    void setRange(double yawMax, double pitchMax);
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
    double m_yawMax = 120.0;
    double m_pitchMax = 60.0;
    int m_yawSign = 1;
    int m_pitchSign = 1;
    bool m_known = false;
    double m_tYaw = 0, m_tPitch = 0, m_aYaw = 0, m_aPitch = 0;
    bool m_dragging = false;
    QString m_caption;
};
