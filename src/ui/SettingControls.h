#pragma once
// Controls built from the settings table (core/Controls.h): one ControlRow per
// setting, so a new setting costs one table row. The row picks its editor from
// the setting's kind (toggle, choice, range) and shows, in one place:
//   confirmed  the camera's value, in the normal look
//   pending    asked for, not confirmed yet: red dashed outline, "Setting…"
//              (or how long the camera makes it wait, for HDR)
//   failed     red words under the control until the next change of it
//   inactive   greyed, with why (its automatic mode is on)
//   read only / not on this camera / not reported: said in words, not hidden

#include "CameraClient.h"

#include <QAbstractButton>
#include <QWidget>
#include <optional>

class QComboBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QSlider;
class QuietComboBox;
class QuietSlider;
class SegmentedControl;

// An on/off switch for settings. Never red (red means tracking): on is a light
// grey track, pending a red dashed outline with the knob on the side asked for.
class ToggleSwitch : public QAbstractButton {
    Q_OBJECT
public:
    enum class Look { Unknown, Off, On, Pending };
    explicit ToggleSwitch(QWidget *parent = nullptr);
    void setLook(Look look, bool pendingOn = false);
    Look look() const { return m_look; }
    bool pendingOn() const { return m_pendingOn; }
    QSize sizeHint() const override { return {48, 28}; }
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent *e) override;
    bool hitButton(const QPoint &pos) const override { return rect().contains(pos); }

private:
    Look m_look = Look::Unknown;
    bool m_pendingOn = false;
};

// How the UI shows a setting beyond what the table says. Optional: a setting
// without an entry gets the editor for its kind and the table's units.
struct ControlPresentation {
    enum class Editor { Auto, Segmented, Combo, Slider, Presets };
    Editor editor = Editor::Auto;
    QList<int> presets;  // Editor::Presets: the values offered (others are shown as "Other")
    QString note;        // a standing explanation under the control
};
ControlPresentation controlPresentation(obsbot::Control c);
// A value as people read it: "1/30 s", "+⅔ EV", "Never", "5000 K", "On".
QString formatControlValue(obsbot::Control c, int value);
// Why a setting has no effect right now (its automatic mode is on), or empty.
QString inactiveReason(obsbot::Control c, const obsbot::CameraClient &client);

class ControlRow : public QWidget {
    Q_OBJECT
public:
    enum class State {
        Disconnected,  // no camera, or it is not answering
        Unsupported,   // this camera does not have it
        ReadOnly,      // reported, cannot be changed
        Unknown,       // changeable, value not reported (yet)
        Confirmed,     // the camera's value
        Pending,       // asked for, not confirmed
        Waiting,       // asked for, held back by the setting's minimum interval
        Failed,        // the last request failed; the camera's value is shown
        Inactive,      // its automatic mode is on
    };
    Q_ENUM(State)

    ControlRow(obsbot::CameraClient *client, obsbot::Control c, QWidget *parent = nullptr);
    void refresh();
    // Ask for `value` as if the user had: clears an earlier error first.
    void request(int value);

    obsbot::Control control() const { return m_control; }
    State state() const { return m_state; }
    QString statusText() const;
    QLabel *label() const { return m_label; }
    QLabel *status() const { return m_status; }
    QLabel *valueLabel() const { return m_value; }
    QPushButton *resetButton() const { return m_reset; }
    ToggleSwitch *toggle() const { return m_toggle; }
    SegmentedControl *segments() const { return m_segments; }
    QComboBox *combo() const;
    QSlider *slider() const;
    // The widget that changes the value (whichever of the above), or null.
    QWidget *editor() const;
    // Focusable widgets in reading order.
    QList<QWidget *> focusOrder() const;
    // The default the reset button goes back to.
    int defaultValue() const;

signals:
    // The user asked for `value` and it is on its way; `before` is what the
    // camera reported until then.
    void requested(obsbot::Control c, std::optional<int> before, int value);

protected:
    bool eventFilter(QObject *obj, QEvent *e) override;

private:
    void build();
    void refreshEditor(const std::optional<int> &shown, bool pending, bool enabled);
    void fillPresets(const std::optional<int> &shown);
    int sliderMin() const;
    int sliderStep() const;

    obsbot::CameraClient *m_client;
    obsbot::Control m_control;
    ControlPresentation m_ui;
    ControlPresentation::Editor m_editorKind = ControlPresentation::Editor::Auto;
    QGridLayout *m_grid = nullptr;
    QLabel *m_label = nullptr;
    QLabel *m_value = nullptr;
    QLabel *m_status = nullptr;
    QPushButton *m_reset = nullptr;
    ToggleSwitch *m_toggle = nullptr;
    SegmentedControl *m_segments = nullptr;
    QuietComboBox *m_combo = nullptr;
    QuietSlider *m_slider = nullptr;
    State m_state = State::Disconnected;
    int m_valueSpan = 0;  // columns the value label spans (2 when nothing is beside it)
    std::optional<QString> m_error;  // the last failure, until the next change or confirmation
};
