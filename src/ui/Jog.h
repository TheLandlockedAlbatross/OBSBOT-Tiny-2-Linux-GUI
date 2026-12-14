#pragma once
// Hold-to-move. A tap on an arrow (key or button) still nudges the aim by one
// step, as before; held past kHoldDelayMs the camera keeps turning at a steady
// speed until it is let go. The pad moves at a speed set by how far from its
// centre it is held. Letting go, the window losing focus, or the camera
// stopping on its own (the 55° down limit) ends the move at once; the core's
// dead-man stop covers a UI that hangs.

#include "CameraClient.h"

#include <QMap>
#include <QTimer>
#include <QWidget>

class Jogger : public QObject {
    Q_OBJECT
public:
    explicit Jogger(obsbot::CameraClient *client, QObject *parent = nullptr);

    static constexpr int kHoldDelayMs = 300;
    static constexpr double kStepDeg = 3.0, kFastStepDeg = 10.0;
    static constexpr double kSpeed = 20.0, kFastSpeed = 45.0;  // degrees per second, held

    // Screen direction to camera direction (see AimPad: +1 or -1 each).
    void setSigns(int yawSign, int pitchSign);
    // A direction starts or stops being held. `source` tells holds apart (a
    // key code, a button); dx > 0 is toward the picture's right, dy > 0 up.
    void press(int source, int dx, int dy, bool fast);
    void release(int source);
    // Proportional speed from the pad: each component -1..1 of full speed,
    // screen directions as above. (0, 0) ends it.
    void setVector(double sx, double sy);
    // Ends every hold and stops the camera if it is moving.
    void stop();

    bool isHeld() const { return !m_held.isEmpty() || m_vector; }
    bool isSpeedMove() const { return m_speedMode || m_vector; }
    void setHoldDelayMs(int ms) { m_holdTimer.setInterval(ms); }

signals:
    void movingChanged(bool moving);

private:
    void update();
    struct Held {
        int dx, dy;
        bool fast;
    };
    obsbot::CameraClient *m_client;
    QMap<int, Held> m_held;
    QTimer m_holdTimer;
    bool m_speedMode = false;
    bool m_vector = false;
    double m_vx = 0, m_vy = 0;
    int m_yawSign = 1, m_pitchSign = -1;
    bool m_wasMoving = false;
};

// Hold anywhere on the pad to move the camera that way; the further from the
// centre, the faster. Letting go stops it.
class JogPad : public QWidget {
    Q_OBJECT
public:
    explicit JogPad(Jogger *jogger, QWidget *parent = nullptr);
    static constexpr double kDeadZone = 0.12;  // of the radius
    // The speed vector for a point (as setVector takes it).
    QPointF vectorAt(const QPointF &pos) const;
    bool isHolding() const { return m_holding; }

    QSize sizeHint() const override { return {260, 132}; }
    QSize minimumSizeHint() const override { return {160, 100}; }

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void focusOutEvent(QFocusEvent *e) override;
    void hideEvent(QHideEvent *e) override;

private:
    void letGo();
    QRectF area() const;
    Jogger *m_jogger;
    bool m_holding = false;
    QPointF m_at;
};
