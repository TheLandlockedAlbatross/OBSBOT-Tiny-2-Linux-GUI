#pragma once
// The control cards. Each card talks to the CameraClient directly and redraws
// itself from the client in refresh(). A new feature is a new card (or a new
// row in one) plus a Command in the core.
//
// What each control shows (see theme.qss for the colour rule):
//   confirmed  what the camera reports: white outline for a selected option,
//              solid red only for "tracking now"
//   pending    asked for, not confirmed yet: red dashed outline, italic note
//   failed     the camera did not do it: red words in the card, kept until the
//              next action on that card

#include "CameraClient.h"
#include "PresetStore.h"

#include <QComboBox>
#include <QFrame>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <array>
#include <optional>

class AimPad;
class Jogger;
class QCheckBox;
class QLabel;
class QSettings;
class QVBoxLayout;
class SegmentedControl;

// A zoom as shown everywhere: one decimal ("2.5×"), two where the camera's
// field-of-view crops land between tenths ("1.45×" for 65°).
QString zoomText(double zoom);

// The wheel only changes these when they have keyboard focus; otherwise it
// scrolls whatever they sit in (so scrolling the cards never zooms the camera
// or changes the tracking mode).
class QuietSlider : public QSlider {
    Q_OBJECT
public:
    using QSlider::QSlider;

protected:
    void wheelEvent(QWheelEvent *e) override;
    bool event(QEvent *e) override;  // with focus, the arrow keys move the slider, not the camera
};

class QuietComboBox : public QComboBox {
    Q_OBJECT
public:
    using QComboBox::QComboBox;

protected:
    void wheelEvent(QWheelEvent *e) override;
    bool event(QEvent *e) override;  // with focus, Up/Down pick an option, not aim
};

// The tracking switch: the words say the state, a switch drawn on the right
// says it again the way every on/off switch does.
class SwitchButton : public QPushButton {
    Q_OBJECT
public:
    enum class Look { Off, Pending, On };
    using QPushButton::QPushButton;
    void setLook(Look look);
    Look look() const { return m_look; }

protected:
    void paintEvent(QPaintEvent *e) override;

private:
    Look m_look = Look::Off;
};

class Card : public QFrame {
    Q_OBJECT
public:
    enum class Note { Plain, Pending, Error };
    explicit Card(const QString &title, QWidget *parent = nullptr);
    QVBoxLayout *body() const { return m_body; }
    void setNote(const QString &text, Note kind = Note::Plain);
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
    // F: while tracking, switch to the next of the four main framings; while
    // off, only choose the framing T will start (nothing moves).
    void nextFraming();
    // The camera is tracking now, as the camera itself reports it.
    bool confirmedTracking() const;

    SwitchButton *toggle() const { return m_toggle; }
    SegmentedControl *framing() const { return m_framing; }
    QComboBox *more() const { return m_more; }
    QLabel *hint() const { return m_hint; }

signals:
    void message(const QString &text, bool error);

private:
    obsbot::CameraClient *m_client;
    SwitchButton *m_toggle;
    SegmentedControl *m_framing;
    QuietComboBox *m_more;
    QLabel *m_hint;
    std::optional<obsbot::TrackMode> m_refused;  // the last refusal, until the next tracking request
};

class AimCard : public Card {
    Q_OBJECT
public:
    explicit AimCard(obsbot::CameraClient *client, QWidget *parent = nullptr);
    void refresh();
    // Screen-direction nudge: dx>0 = toward the picture's right, dy>0 = up.
    void nudge(int dx, int dy, double stepDeg);
    void setYawSign(int sign);
    // Hold-to-move for the arrow buttons, the arrow keys and the move pad.
    Jogger *jogger() const { return m_jogger; }
    AimPad *pad() const { return m_pad; }
    QPushButton *recentreButton() const { return m_recentre; }
    QPushButton *arrowButton(int i) const { return m_arrows[i]; }

private:
    obsbot::CameraClient *m_client;
    AimPad *m_pad;
    Jogger *m_jogger;
    QPushButton *m_recentre;
    std::array<QPushButton *, 4> m_arrows{};
    bool m_wasPending = false;
    bool m_failed = false;
};

// Zoom, auto-zoom and field of view: everything about how wide the shot is.
class ZoomCard : public Card {
    Q_OBJECT
public:
    explicit ZoomCard(obsbot::CameraClient *client, QWidget *parent = nullptr);
    void refresh();
    QSlider *slider() const { return m_slider; }
    QCheckBox *autoZoom() const { return m_auto; }
    QLabel *autoNote() const { return m_autoNote; }
    QLabel *value() const { return m_value; }
    SegmentedControl *fov() const { return m_fov; }
    QPushButton *minusButton() const { return m_minus; }
    QPushButton *plusButton() const { return m_plus; }
    QLabel *fovNote() const { return m_fovNote; }

private:
    obsbot::CameraClient *m_client;
    QuietSlider *m_slider;
    QLabel *m_value;
    QPushButton *m_minus, *m_plus;
    QCheckBox *m_auto;
    QLabel *m_autoNote;
    SegmentedControl *m_fov;
    QLabel *m_fovNote;
    bool m_zoomWasPending = false, m_zoomFailed = false;
    bool m_fovWasPending = false, m_fovFailed = false;
};

// A one-row strip of saved positions, shown under the picture.
class PresetsBar : public QFrame {
    Q_OBJECT
public:
    PresetsBar(obsbot::CameraClient *client, obsbot::PresetStore *store, QWidget *parent = nullptr);
    // Where slot names are kept (optional).
    void setSettings(QSettings *settings);
    void refresh();
    void recall(int slot);
    void save(int slot);
    // Put back what the last save replaced. False if there is nothing to undo.
    bool undo();
    bool canUndo() const { return m_undo.has_value(); }
    void rename(int slot, const QString &name);
    QString name(int slot) const;
    // Save mode: the next click on a slot saves into it.
    void arm(bool on);
    bool isArmed() const;
    QPushButton *slotButton(int slot) const { return m_buttons[slot - 1]; }
    QPushButton *saveModeButton() const { return m_saveMode; }
    static constexpr int kArmTimeoutMs = 10000;
    void setArmTimeoutMs(int ms) { m_armTimer.setInterval(ms); }

signals:
    void message(const QString &text, bool error);
    void saved(int slot);

protected:
    bool eventFilter(QObject *obj, QEvent *e) override;

private:
    void askRename(int slot);
    struct Undo {
        int slot;
        obsbot::Preset before;
        QString name;
    };
    obsbot::CameraClient *m_client;
    obsbot::PresetStore *m_store;
    QSettings *m_settings = nullptr;
    std::array<QPushButton *, obsbot::PresetStore::kSlots> m_buttons{};
    QPushButton *m_saveMode;
    QLabel *m_label;
    QTimer m_armTimer;
    std::optional<Undo> m_undo;
};
