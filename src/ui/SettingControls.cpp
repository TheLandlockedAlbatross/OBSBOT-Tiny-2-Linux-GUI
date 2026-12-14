#include "SettingControls.h"

#include "Panels.h"
#include "SegmentedControl.h"
#include "Theme.h"

#include <QAbstractItemView>
#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QStyle>
#include <cmath>

using namespace obsbot;

namespace {
void setProp(QWidget *w, const char *name, const QVariant &v)
{
    if (w->property(name) == v) return;
    w->setProperty(name, v);
    w->style()->unpolish(w);
    w->style()->polish(w);
}

void setText(QLabel *l, const QString &t)
{
    if (l->text() != t) l->setText(t);
}

QString minus(int v)
{
    return v < 0 ? QStringLiteral("−%1").arg(-v) : QString::number(v);
}

QString thirdsOfAStop(int v)
{
    if (v == 0) return QStringLiteral("0 EV");
    const int a = std::abs(v);
    const QString whole = a / 3 ? QString::number(a / 3) : QString();
    const QString frac = a % 3 == 1 ? QStringLiteral("⅓") : a % 3 == 2 ? QStringLiteral("⅔") : QString();
    return QStringLiteral("%1%2%3 EV").arg(v < 0 ? QStringLiteral("−") : QStringLiteral("+"), whole, frac);
}

QString duration(int s)
{
    if (s <= 0) return QStringLiteral("Never");
    if (s < 60) return QStringLiteral("%1 s").arg(s);
    if (s % 3600 == 0) return QStringLiteral("%1 h").arg(s / 3600);
    if (s > 3600) return QStringLiteral("%1 h %2 min").arg(s / 3600).arg((s % 3600) / 60);
    if (s % 60 == 0) return QStringLiteral("%1 min").arg(s / 60);
    return QStringLiteral("%1 min %2 s").arg(s / 60).arg(s % 60);
}
}  // namespace

// ---- ToggleSwitch -----------------------------------------------------------

ToggleSwitch::ToggleSwitch(QWidget *parent) : QAbstractButton(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

void ToggleSwitch::setLook(Look look, bool pendingOn)
{
    if (look == m_look && pendingOn == m_pendingOn) return;
    m_look = look;
    m_pendingOn = pendingOn;
    update();
}

void ToggleSwitch::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF track(4, height() / 2.0 - 10, 40, 20);
    QPainterPath path;
    path.addRoundedRect(track, 10, 10);
    const bool on = isEnabled();
    QColor knob;
    double x = track.center().x();
    switch (m_look) {
    case Look::On:
        p.fillPath(path, on ? theme::muted() : theme::surface2());
        knob = on ? theme::bg() : theme::dim();
        x = track.right() - 10;
        break;
    case Look::Off:
        p.fillPath(path, on ? theme::track() : theme::surface2());
        knob = on ? theme::text() : theme::dim();
        x = track.left() + 10;
        break;
    case Look::Pending:
        p.setPen(QPen(theme::accent(), 2, Qt::DashLine));
        p.drawPath(path);
        knob = theme::text();
        x = m_pendingOn ? track.right() - 10 : track.left() + 10;
        break;
    case Look::Unknown:
        p.setPen(QPen(on ? theme::line() : theme::border(), 1, on ? Qt::SolidLine : Qt::DashLine));
        p.drawPath(path);
        knob = theme::dim();
        break;
    }
    if (m_look == Look::Off && !on) {
        p.setPen(QPen(theme::border(), 1, Qt::DashLine));
        p.drawPath(path);
    }
    p.setPen(Qt::NoPen);
    p.setBrush(knob);
    p.drawEllipse(QPointF(x, track.center().y()), 7, 7);
    if (hasFocus()) {
        QPainterPath ring;
        ring.addRoundedRect(track.adjusted(-3, -3, 3, 3), 13, 13);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(theme::focus(), 2));
        p.drawPath(ring);
    }
}

// ---- presentation -----------------------------------------------------------

ControlPresentation controlPresentation(Control c)
{
    ControlPresentation p;
    using E = ControlPresentation::Editor;
    switch (c) {
    case Control::AutoSleep:
        p.editor = E::Presets;
        p.presets = {0, 60, 180, 300, 600, 900, 1800, 3600};
        break;
    case Control::Hdr: p.note = QStringLiteral("Evens out bright and dark areas. Switches at most once every 3 s."); break;
    case Control::FaceFocus:
        p.note = QStringLiteral("The Tiny 2 sometimes keeps this on when it is turned off.");
        break;
    case Control::FaceExposure: p.note = QStringLiteral("Exposes for the faces in the picture."); break;
    case Control::AntiFlicker:
        p.note = QStringLiteral("Match the mains frequency if lights flicker. There is no automatic choice: this camera "
                                "refuses it.");
        break;
    case Control::LowLightFrameRate:
        p.note = QStringLiteral("Brighter in dim light, but movement is less smooth.");
        break;
    case Control::ExposureCompensation:
        p.note = QStringLiteral("Brighter or darker while exposure is automatic.");
        break;
    case Control::MirrorImage:
        p.note = QStringLiteral("Flips the picture call apps receive. The Mirror button at the top only flips this preview.");
        break;
    case Control::TrackingSpeed:
        p.note = QStringLiteral("Standard suits most uses. Headroom leaves more space above the head. Motion suits "
                                "large, fast movement such as exercise.");
        break;
    case Control::ZoneTracking: p.note = QStringLiteral("Tracking stays inside the edges below."); break;
    case Control::BootMode: p.note = QStringLiteral("What the camera does when it is plugged in or switched on."); break;
    case Control::VoiceZoomFactor: p.note = QStringLiteral("How far “Zoom in” goes."); break;
    default: break;
    }
    return p;
}

QString formatControlValue(Control c, int v)
{
    const ControlSpec &s = controlSpec(c);
    switch (c) {
    case Control::ExposureTime: {
        if (v <= 0) return QStringLiteral("—");
        if (v >= 10000) return QStringLiteral("%1 s").arg(v / 10000.0, 0, 'f', 1);
        return QStringLiteral("1/%1 s").arg(qRound(10000.0 / v));
    }
    case Control::ExposureCompensation: return thirdsOfAStop(v);
    case Control::AutoSleep: return duration(v);
    case Control::GestureZoomFactor: return QStringLiteral("%1×").arg(v / 100.0, 0, 'f', 1);
    case Control::VoiceZoomFactor: return QStringLiteral("%1 % (%2×)").arg(v).arg(1.0 + 3.0 * v / 100.0, 0, 'f', 1);
    case Control::LedLevel: return QStringLiteral("%1 of 3").arg(v);
    default: break;
    }
    if (s.kind != ControlKind::Range) return controlValueLabel(c, v);
    if (s.unit == QStringLiteral("°")) return minus(v) + s.unit;
    return s.unit.isEmpty() ? minus(v) : QStringLiteral("%1 %2").arg(minus(v), s.unit);
}

QString inactiveReason(Control c, const CameraClient &client)
{
    const auto gov = governingControl(c);
    if (!gov || client.controlTakesEffect(c)) return {};
    if (*gov == Control::ExposureMode) {
        const auto v = client.controlValue(Control::ExposureMode);
        return QStringLiteral("Only used with manual exposure. Exposure is %1 now.")
            .arg(v ? controlValueLabel(Control::ExposureMode, *v).toLower() : QStringLiteral("not manual"));
    }
    return QStringLiteral("Only used while %1 is off.").arg(controlSpec(*gov).label.toLower());
}

// ---- ControlRow ---------------------------------------------------------------

ControlRow::ControlRow(CameraClient *client, Control c, QWidget *parent)
    : QWidget(parent), m_client(client), m_control(c), m_ui(controlPresentation(c))
{
    setObjectName(QStringLiteral("ControlRow"));
    setProperty("control", controlSpec(c).key);
    build();
    connect(m_client, &CameraClient::controlFailed, this, [this](Control k, FailureKind, const QString &text) {
        if (k != m_control) return;
        m_error = text;
        refresh();
    });
    connect(m_client, &CameraClient::controlConfirmed, this, [this](Control k, int) {
        if (k != m_control) return;
        m_error.reset();
    });
    refresh();
}

void ControlRow::build()
{
    using E = ControlPresentation::Editor;
    const ControlSpec &s = controlSpec(m_control);
    m_grid = new QGridLayout(this);
    m_grid->setContentsMargins(0, 2, 0, 2);
    m_grid->setHorizontalSpacing(8);
    m_grid->setVerticalSpacing(4);

    m_label = new QLabel(s.label, this);
    m_label->setWordWrap(true);
    m_label->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_value = new QLabel(this);
    m_value->setProperty("role", "valueChip");
    m_value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_value->setTextFormat(Qt::RichText);
    m_status = new QLabel(this);
    m_status->setProperty("role", "hint");
    m_status->setWordWrap(true);

    m_editorKind = m_ui.editor;
    if (m_editorKind == E::Auto) {
        switch (s.kind) {
        case ControlKind::Toggle: break;
        case ControlKind::Range: m_editorKind = E::Slider; break;
        case ControlKind::Choice: {
            bool shortLabels = s.choices.size() <= 3;
            for (const auto &ch : s.choices) shortLabels = shortLabels && ch.label.size() <= 10;
            m_editorKind = shortLabels ? E::Segmented : E::Combo;
            break;
        }
        }
    }

    m_grid->addWidget(m_label, 0, 0);
    if (s.kind == ControlKind::Toggle) {
        m_toggle = new ToggleSwitch(this);
        m_toggle->setAccessibleName(s.label);
        m_toggle->setToolTip(s.label);
        connect(m_toggle, &QAbstractButton::clicked, this, [this]() {
            const auto v = m_client->controlValue(m_control);
            request(v && *v ? 0 : 1);
        });
        // A click on the words flips the switch too.
        m_label->installEventFilter(this);
        m_label->setCursor(Qt::PointingHandCursor);
        m_grid->addWidget(m_value, 0, 1);
        m_grid->addWidget(m_toggle, 0, 2, Qt::AlignRight | Qt::AlignVCenter);
    } else if (m_editorKind == E::Segmented) {
        m_segments = new SegmentedControl(0, this);
        for (const auto &ch : s.choices) m_segments->addOption(ch.value, ch.label);
        connect(m_segments, &SegmentedControl::activated, this, [this](int id) { request(id); });
        m_grid->addWidget(m_value, 0, 1, 1, 2);
        m_grid->addWidget(m_segments, 1, 0, 1, 3);
    } else if (m_editorKind == E::Combo || m_editorKind == E::Presets) {
        m_combo = new QuietComboBox(this);
        m_combo->setFocusPolicy(Qt::StrongFocus);
        m_combo->setAccessibleName(s.label);
        m_combo->setPlaceholderText(QStringLiteral("Not reported"));
        m_combo->setMinimumWidth(128);
        m_combo->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        if (m_editorKind == E::Combo)
            for (const auto &ch : s.choices) m_combo->addItem(ch.label, ch.value);
        connect(m_combo, &QComboBox::activated, this, [this](int index) {
            const QVariant v = m_combo->itemData(index);
            if (v.isValid()) request(v.toInt());
        });
        m_grid->addWidget(m_value, 0, 1);
        m_grid->addWidget(m_combo, 0, 2, Qt::AlignRight | Qt::AlignVCenter);
    } else {  // slider
        m_slider = new QuietSlider(Qt::Horizontal, this);
        m_slider->setFocusPolicy(Qt::StrongFocus);
        m_slider->setAccessibleName(s.label);
        m_slider->setToolTip(s.label);
        connect(m_slider, &QSlider::valueChanged, this, [this](int idx) { request(sliderMin() + idx * sliderStep()); });
        m_reset = new QPushButton(QStringLiteral("Reset"), this);
        m_reset->setProperty("role", "reset");
        m_reset->setFocusPolicy(Qt::StrongFocus);
        connect(m_reset, &QPushButton::clicked, this, [this]() { request(defaultValue()); });
        m_grid->addWidget(m_value, 0, 1);
        m_grid->addWidget(m_reset, 0, 2);
        m_grid->addWidget(m_slider, 1, 0, 1, 3);
    }
    m_grid->addWidget(m_status, 2, 0, 1, 3);
    m_grid->setColumnStretch(0, 1);
}

QComboBox *ControlRow::combo() const
{
    return m_combo;
}

QSlider *ControlRow::slider() const
{
    return m_slider;
}

QWidget *ControlRow::editor() const
{
    if (m_toggle) return m_toggle;
    if (m_segments) return m_segments;
    if (m_combo) return m_combo;
    return m_slider;
}

QList<QWidget *> ControlRow::focusOrder() const
{
    QList<QWidget *> out;
    if (m_toggle) out << m_toggle;
    if (m_segments)
        for (const auto &ch : controlSpec(m_control).choices) out << m_segments->button(ch.value);
    if (m_combo) out << m_combo;
    if (m_reset) out << m_reset;
    if (m_slider) out << m_slider;
    return out;
}

int ControlRow::defaultValue() const
{
    const ControlCaps &k = m_client->controlCaps(m_control);
    return k.supported ? k.def : controlSpec(m_control).def;
}

int ControlRow::sliderMin() const
{
    const ControlCaps &k = m_client->controlCaps(m_control);
    return k.supported ? k.min : controlSpec(m_control).min;
}

int ControlRow::sliderStep() const
{
    const ControlCaps &k = m_client->controlCaps(m_control);
    return std::max(1, k.supported ? k.step : controlSpec(m_control).step);
}

bool ControlRow::eventFilter(QObject *obj, QEvent *e)
{
    if (obj == m_label && e->type() == QEvent::MouseButtonRelease && m_toggle && m_toggle->isEnabled() &&
        m_toggle->isVisible() && static_cast<QMouseEvent *>(e)->button() == Qt::LeftButton) {
        m_toggle->click();
        return true;
    }
    return QWidget::eventFilter(obj, e);
}

void ControlRow::request(int value)
{
    m_error.reset();
    const std::optional<int> before = m_client->deviceControlValue(m_control);
    m_client->setControl(m_control, value);
    if (m_client->isPending(m_control)) emit requested(m_control, before, *m_client->controlValue(m_control));
    refresh();
}

QString ControlRow::statusText() const
{
    return m_status->isVisible() ? m_status->text() : QString();
}

void ControlRow::refresh()
{
    const ControlSpec &s = controlSpec(m_control);
    const ControlCaps &caps = m_client->controlCaps(m_control);
    const bool connected = m_client->isConnected() && m_client->isResponding();
    const std::optional<int> shown = m_client->controlValue(m_control);
    const std::optional<int> device = m_client->deviceControlValue(m_control);
    const bool pending = m_client->isPending(m_control);
    const int waitMs = m_client->controlWaitMs(m_control);

    if (!connected) m_state = State::Disconnected;
    else if (!caps.supported) m_state = State::Unsupported;
    else if (!caps.writable) m_state = State::ReadOnly;
    else if (pending) m_state = waitMs > 0 ? State::Waiting : State::Pending;
    else if (m_error) m_state = State::Failed;
    else if (!m_client->controlTakesEffect(m_control)) m_state = State::Inactive;
    else if (!shown) m_state = State::Unknown;
    else m_state = State::Confirmed;
    if (!connected) m_error.reset();

    const bool editable = connected && caps.supported && caps.writable;
    const bool enabled = editable && m_state != State::Inactive && m_client->canSetControl(m_control);
    const bool isPending = m_state == State::Pending || m_state == State::Waiting;

    // The value shown in words (sliders, read-only and missing settings).
    QString value;
    if (m_state == State::Unsupported) value = QStringLiteral("Not on this camera");
    else if (m_state == State::ReadOnly)
        value = QStringLiteral("%1 <span style=\"color:%2;font-weight:400\">· read only</span>")
                    .arg((device ? formatControlValue(m_control, *device) : QStringLiteral("Not reported")).toHtmlEscaped(),
                         theme::muted().name());
    else if (m_slider) value = connected && shown ? formatControlValue(m_control, *shown) : QStringLiteral("—");
    setText(m_value, value);
    m_value->setVisible(!value.isEmpty());
    setProp(m_value, "pending", isPending && m_slider != nullptr);
    setProp(m_value, "muted", m_state == State::Unsupported || m_state == State::Inactive || (m_state == State::ReadOnly && !device));
    setProp(m_label, "dim", !connected || m_state == State::Unsupported);

    if (QWidget *ed = editor()) ed->setVisible(editable || !connected);
    if (m_reset) m_reset->setVisible(editable || !connected);
    // The value sits at the right edge when nothing is beside it.
    const int span = (editable || !connected) && !m_segments ? 1 : 2;
    if (m_valueSpan != span) {
        m_valueSpan = span;
        m_grid->removeWidget(m_value);
        m_grid->addWidget(m_value, 0, 1, 1, span, Qt::AlignRight | Qt::AlignVCenter);
    }
    refreshEditor(isPending ? shown : device.has_value() ? device : shown, isPending, enabled);

    QString status;
    bool error = false, pend = false;
    switch (m_state) {
    case State::Failed:
        status = *m_error;
        error = true;
        break;
    case State::Waiting:
        status = QStringLiteral("Waiting %1 s: the camera takes one %2 change every %3 s.")
                     .arg((waitMs + 999) / 1000)
                     .arg(s.label.size() <= 4 ? s.label : s.label.toLower())
                     .arg(controlMinIntervalMs(m_control) / 1000);
        pend = true;
        break;
    case State::Pending:
        status = QStringLiteral("Setting…");
        pend = true;
        break;
    case State::Inactive: status = inactiveReason(m_control, *m_client); break;
    case State::Unknown: status = QStringLiteral("The camera has not reported this yet."); break;
    case State::ReadOnly: break;  // said next to the value
    case State::Confirmed: status = m_ui.note; break;
    case State::Unsupported:
    case State::Disconnected: break;
    }
    setText(m_status, status);
    setProp(m_status, "error", error);
    setProp(m_status, "pending", pend);
    m_status->setVisible(!status.isEmpty());
}

void ControlRow::refreshEditor(const std::optional<int> &shown, bool pending, bool enabled)
{
    using E = ControlPresentation::Editor;
    const std::optional<int> device = m_client->deviceControlValue(m_control);
    if (m_toggle) {
        m_toggle->setEnabled(enabled);
        if (pending) m_toggle->setLook(ToggleSwitch::Look::Pending, shown && *shown);
        else if (!shown) m_toggle->setLook(ToggleSwitch::Look::Unknown);
        else m_toggle->setLook(*shown ? ToggleSwitch::Look::On : ToggleSwitch::Look::Off);
        m_toggle->setChecked(false);
        m_toggle->setToolTip(QStringLiteral("%1: %2").arg(controlSpec(m_control).label,
                                                          shown ? (*shown ? QStringLiteral("on") : QStringLiteral("off"))
                                                                : QStringLiteral("not reported")));
    }
    if (m_segments) {
        m_segments->setEnabled(enabled);
        m_segments->setCurrent(!pending && device ? *device : -1);
        m_segments->setPending(pending && shown ? *shown : -1);
    }
    if (m_combo) {
        m_combo->setEnabled(enabled);
        if (m_editorKind == E::Presets) fillPresets(shown);
        const int idx = shown ? m_combo->findData(*shown) : -1;
        if (m_combo->currentIndex() != idx && !m_combo->view()->isVisible()) {
            QSignalBlocker b(m_combo);
            m_combo->setCurrentIndex(idx);
        }
        setProp(m_combo, "pending", pending);
    }
    if (m_slider) {
        m_slider->setEnabled(enabled);
        const ControlCaps &k = m_client->controlCaps(m_control);
        const int lo = sliderMin(), step = sliderStep();
        const int hi = k.supported ? k.max : controlSpec(m_control).max;
        const int n = std::max(0, (hi - lo) / step);
        if (m_slider->maximum() != n || m_slider->minimum() != 0) {
            QSignalBlocker b(m_slider);
            m_slider->setRange(0, n);
            m_slider->setPageStep(std::max(1, n / 10));
        }
        if (!m_slider->isSliderDown() && shown) {
            const int idx = (*shown - lo) / step;
            if (m_slider->value() != idx) {
                QSignalBlocker b(m_slider);
                m_slider->setValue(idx);
            }
        }
        const int def = defaultValue();
        m_reset->setEnabled(enabled && shown && *shown != def);
        m_reset->setToolTip(QStringLiteral("Back to the default, %1").arg(formatControlValue(m_control, def)));
    }
}

void ControlRow::fillPresets(const std::optional<int> &shown)
{
    QList<int> values = m_ui.presets;
    if (shown && !values.contains(*shown)) values.append(*shown);
    bool same = m_combo->count() == values.size();
    for (int i = 0; same && i < values.size(); ++i) same = m_combo->itemData(i).toInt() == values[i];
    if (same) return;
    QSignalBlocker b(m_combo);
    m_combo->clear();
    for (int v : values) {
        const bool other = !m_ui.presets.contains(v);
        m_combo->addItem(other ? QStringLiteral("Other: %1").arg(formatControlValue(m_control, v))
                               : formatControlValue(m_control, v),
                         v);
    }
}
