#pragma once
// The control cards. Each card talks to the CameraClient directly and redraws
// itself from client->state() in refresh(). A new feature is a new card (or a
// new row in one) plus a Command in the core.

#include "CameraClient.h"
#include "PresetStore.h"

#include <QFrame>
#include <array>

class AimPad;
class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSlider;
class QVBoxLayout;
class SegmentedControl;

class Card : public QFrame {
    Q_OBJECT
public:
    explicit Card(const QString &title, QWidget *parent = nullptr);
    QVBoxLayout *body() const { return m_body; }
    void setNote(const QString &text, bool pending = false);
    QLabel *note() const { return m_note; }

private:
    QVBoxLayout *m_body;
    QLabel *m_note;
};

class TrackingCard : public Card {
    Q_OBJECT
public:
    explicit TrackingCard(obsbot::CameraClient *client, QWidget *parent = nullptr);
    void refresh();
    // Cycle through the four main framings (F key).
    void nextFraming();

    QPushButton *toggle() const { return m_toggle; }
    SegmentedControl *framing() const { return m_framing; }
    QComboBox *more() const { return m_more; }

private:
    obsbot::CameraClient *m_client;
    QPushButton *m_toggle;
    SegmentedControl *m_framing;
    QComboBox *m_more;
    QLabel *m_hint;
};

class AimCard : public Card {
    Q_OBJECT
public:
    explicit AimCard(obsbot::CameraClient *client, QWidget *parent = nullptr);
    void refresh();
    // Screen-direction nudge: dx>0 = toward the picture's right, dy>0 = up.
    void nudge(int dx, int dy, double stepDeg);
    void setYawSign(int sign);
    AimPad *pad() const { return m_pad; }
    QPushButton *recentreButton() const { return m_recentre; }

private:
    obsbot::CameraClient *m_client;
    AimPad *m_pad;
    QPushButton *m_recentre;
    std::array<QPushButton *, 4> m_arrows{};
};

// Zoom, auto-zoom and field of view: everything about how wide the shot is.
class ZoomCard : public Card {
    Q_OBJECT
public:
    explicit ZoomCard(obsbot::CameraClient *client, QWidget *parent = nullptr);
    void refresh();
    QSlider *slider() const { return m_slider; }
    QCheckBox *autoZoom() const { return m_auto; }
    QLabel *value() const { return m_value; }
    SegmentedControl *fov() const { return m_fov; }
    QLabel *fovNote() const { return m_fovNote; }

private:
    obsbot::CameraClient *m_client;
    QSlider *m_slider;
    QLabel *m_value;
    QPushButton *m_minus, *m_plus;
    QCheckBox *m_auto;
    QLabel *m_autoNote;
    SegmentedControl *m_fov;
    QLabel *m_fovNote;
};

// A one-row strip of saved positions, shown under the picture.
class PresetsBar : public QFrame {
    Q_OBJECT
public:
    PresetsBar(obsbot::CameraClient *client, obsbot::PresetStore *store, QWidget *parent = nullptr);
    void refresh();
    void recall(int slot);
    void save(int slot);
    QPushButton *slotButton(int slot) const { return m_buttons[slot - 1]; }
    QPushButton *saveModeButton() const { return m_saveMode; }

signals:
    void message(const QString &text, bool error);

private:
    obsbot::CameraClient *m_client;
    obsbot::PresetStore *m_store;
    std::array<QPushButton *, obsbot::PresetStore::kSlots> m_buttons{};
    QPushButton *m_saveMode;
    QLabel *m_label;
};
