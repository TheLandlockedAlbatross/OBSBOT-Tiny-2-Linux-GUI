#include "Panels.h"

#include "AimPad.h"
#include "Jog.h"
#include "SegmentedControl.h"
#include "Theme.h"

#include <QApplication>
#include <QCheckBox>
#include <QContextMenuEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QInputDialog>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QStyle>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <cmath>

using namespace obsbot;

namespace {
void repolish(QWidget *w)
{
    w->style()->unpolish(w);
    w->style()->polish(w);
}

void setProp(QWidget *w, const char *name, const QVariant &v)
{
    if (w->property(name) == v) return;
    w->setProperty(name, v);
    repolish(w);
}

// Degrees with a real minus sign.
QString signedDeg(double v)
{
    const int n = qRound(v);
    return n < 0 ? QStringLiteral("−%1").arg(-n) : QString::number(n);
}

QPushButton *smallButton(const QString &text, const QString &tip, QWidget *parent)
{
    auto *b = new QPushButton(text, parent);
    b->setFocusPolicy(Qt::StrongFocus);
    b->setToolTip(tip);
    return b;
}

// Jogger sources for the four arrow buttons (keys use their key codes).
constexpr int kButtonSource = 0x7f000000;

bool isHuman(TrackMode m)
{
    return m == TrackMode::FullBody || m == TrackMode::UpperBody || m == TrackMode::CloseUp ||
           m == TrackMode::Headless || m == TrackMode::LowerBody;
}
}  // namespace

QString zoomText(double zoom)
{
    const double tenths = zoom * 10.0;
    const bool between = std::abs(tenths - std::round(tenths)) > 0.2;
    return QStringLiteral("%1×").arg(zoom, 0, 'f', between ? 2 : 1);
}

// ---- quiet wheel -----------------------------------------------------------

void QuietSlider::wheelEvent(QWheelEvent *e)
{
    if (!hasFocus()) {
        e->ignore();  // goes on to the scroll area
        return;
    }
    QSlider::wheelEvent(e);
}

namespace {
// A focused control that uses the bare arrow keys claims them before the
// window's aim shortcuts see them.
bool claimArrows(QEvent *e)
{
    if (e->type() != QEvent::ShortcutOverride) return false;
    auto *k = static_cast<QKeyEvent *>(e);
    if (k->modifiers() & ~Qt::KeypadModifier) return false;
    switch (k->key()) {
    case Qt::Key_Left: case Qt::Key_Right: case Qt::Key_Up: case Qt::Key_Down:
    case Qt::Key_PageUp: case Qt::Key_PageDown: case Qt::Key_Home: case Qt::Key_End:
        e->accept();
        return true;
    default: return false;
    }
}
}  // namespace

bool QuietSlider::event(QEvent *e)
{
    if (claimArrows(e)) return true;
    return QSlider::event(e);
}

bool QuietComboBox::event(QEvent *e)
{
    if (claimArrows(e)) return true;
    return QComboBox::event(e);
}

void QuietComboBox::wheelEvent(QWheelEvent *e)
{
    if (!hasFocus()) {
        e->ignore();
        return;
    }
    QComboBox::wheelEvent(e);
}

// ---- SwitchButton ------------------------------------------------------------

void SwitchButton::setLook(Look look)
{
    if (look == m_look) return;
    m_look = look;
    setProp(this, "live", look == Look::On);
    setProp(this, "pending", look == Look::Pending);
    update();
}

void SwitchButton::paintEvent(QPaintEvent *e)
{
    QPushButton::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF track(width() - 16 - 44, height() / 2.0 - 12, 44, 24);
    QPainterPath path;
    path.addRoundedRect(track, 12, 12);
    const bool on = isEnabled();
    QColor knob;
    double x;
    switch (m_look) {
    case Look::On:
        p.fillPath(path, on ? QColor(0, 0, 0, 70) : theme::surface2());
        knob = on ? QColor(Qt::white) : theme::dim();
        x = track.right() - 12;
        break;
    case Look::Pending:
        p.setPen(QPen(theme::accent(), 1.5, Qt::DashLine));
        p.drawPath(path);
        knob = theme::text();
        x = track.center().x();
        break;
    case Look::Off:
    default:
        p.fillPath(path, on ? theme::track() : theme::surface2());
        knob = on ? theme::text() : theme::dim();
        x = track.left() + 12;
        break;
    }
    p.setPen(Qt::NoPen);
    p.setBrush(knob);
    p.drawEllipse(QPointF(x, track.center().y()), 8, 8);
}

// ---- Card ------------------------------------------------------------------

Card::Card(const QString &title, QWidget *parent) : QFrame(parent)
{
    setObjectName(QStringLiteral("Card"));
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(14, 12, 14, 14);
    outer->setSpacing(10);

    auto *head = new QHBoxLayout;
    head->setSpacing(8);
    auto *t = new QLabel(title.toUpper(), this);
    t->setProperty("role", "cardTitle");
    m_note = new QLabel(this);
    m_note->setProperty("role", "cardNote");
    m_note->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    head->addWidget(t);
    head->addStretch(1);
    head->addWidget(m_note);
    outer->addLayout(head);

    m_body = new QVBoxLayout;
    m_body->setSpacing(10);
    outer->addLayout(m_body);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
}

void Card::setNote(const QString &text, Note kind)
{
    if (m_note->text() != text) m_note->setText(text);
    setProp(m_note, "pending", kind == Note::Pending);
    setProp(m_note, "error", kind == Note::Error);
}

// ---- Tracking --------------------------------------------------------------

static const TrackMode kMainFramings[] = {TrackMode::FullBody, TrackMode::UpperBody, TrackMode::CloseUp,
                                          TrackMode::Group};
static const TrackMode kOtherModes[] = {TrackMode::Hand, TrackMode::Desk, TrackMode::Whiteboard,
                                        TrackMode::Headless, TrackMode::LowerBody};

TrackingCard::TrackingCard(CameraClient *client, QWidget *parent) : Card(QStringLiteral("Tracking"), parent), m_client(client)
{
    m_toggle = new SwitchButton(QStringLiteral("Tracking off"), this);
    m_toggle->setFocusPolicy(Qt::StrongFocus);
    m_toggle->setProperty("role", "primary");
    m_toggle->setToolTip(QStringLiteral("Turn AI tracking on or off (T)"));
    connect(m_toggle, &QPushButton::clicked, this, [this]() {
        m_client->toggleTracking();
        refresh();
    });
    body()->addWidget(m_toggle);

    auto *grid = new QGridLayout;
    grid->setSpacing(6);
    m_framing = new SegmentedControl(3, this);
    m_framing->addOption(int(TrackMode::FullBody), QStringLiteral("Full body"), QStringLiteral("Follow one person, whole body in frame"));
    m_framing->addOption(int(TrackMode::UpperBody), QStringLiteral("Upper body"), QStringLiteral("Follow one person, head and shoulders"));
    m_framing->addOption(int(TrackMode::CloseUp), QStringLiteral("Close-up"), QStringLiteral("Follow one person, face close-up"));
    m_framing->addOption(int(TrackMode::Group), QStringLiteral("Group"), QStringLiteral("Keep everyone in frame"));
    connect(m_framing, &SegmentedControl::activated, this, [this](int id) {
        m_client->setTrackMode(TrackMode(id));
        refresh();
    });
    grid->addWidget(m_framing, 0, 0, 2, 3);

    m_more = new QuietComboBox(this);
    m_more->setFocusPolicy(Qt::StrongFocus);
    m_more->addItem(QStringLiteral("More…"), -1);
    for (TrackMode m : kOtherModes) m_more->addItem(trackModeLabel(m), int(m));
    m_more->setToolTip(QStringLiteral("Hand, desk and whiteboard views, and other framings"));
    connect(m_more, &QComboBox::activated, this, [this](int index) {
        const int id = m_more->itemData(index).toInt();
        if (id >= 0) m_client->setTrackMode(TrackMode(id));
        refresh();
    });
    // The combo takes the sixth cell of the 3x2 framing grid.
    grid->addWidget(m_more, 1, 1, 1, 2);
    m_more->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    body()->addLayout(grid);

    m_hint = new QLabel(this);
    m_hint->setProperty("role", "hint");
    m_hint->setWordWrap(true);
    body()->addWidget(m_hint);

    connect(m_client, &CameraClient::trackingRefused, this, [this](TrackMode m) {
        m_refused = m;
        refresh();
    });
}

bool TrackingCard::confirmedTracking() const
{
    const CameraState &d = m_client->deviceState();
    // A camera that does not answer may have stopped: its last word is not
    // shown as "tracking now".
    return d.connected && m_client->isResponding() && isTracking(d.mode) && d.mode != TrackMode::Switching &&
           d.run != RunState::Asleep;
}

void TrackingCard::nextFraming()
{
    const auto phase = m_client->trackingPhase();
    const bool on = confirmedTracking() || phase == CameraClient::TrackingPhase::Starting;
    const TrackMode cur = phase == CameraClient::TrackingPhase::Starting ? m_client->requestedState().mode
                          : on                                           ? m_client->deviceState().mode
                                                                         : m_client->preferredFraming();
    int idx = -1;
    for (int i = 0; i < 4; ++i)
        if (kMainFramings[i] == cur) idx = i;
    const TrackMode next = kMainFramings[(idx + 1) % 4];
    if (on) {
        m_client->setTrackMode(next);
    } else {
        m_client->setPreferredFraming(next);
        emit message(QStringLiteral("Tracking stays off. T will start %1.").arg(trackModeLabel(next).toLower()), false);
    }
    refresh();
}

void TrackingCard::refresh()
{
    const CameraState &d = m_client->deviceState();
    const CameraState &want = m_client->requestedState();
    const bool can = m_client->canControl();
    const auto phase = m_client->trackingPhase();
    const bool live = confirmedTracking();
    const bool asleep = d.connected && d.run == RunState::Asleep;

    for (QWidget *w : {static_cast<QWidget *>(m_toggle), static_cast<QWidget *>(m_framing),
                       static_cast<QWidget *>(m_more)})
        w->setEnabled(can);

    if (phase != CameraClient::TrackingPhase::Settled || live) m_refused.reset();

    QString label;
    SwitchButton::Look look = SwitchButton::Look::Off;
    if (!d.connected || d.mode == TrackMode::Unknown) {
        label = QStringLiteral("Tracking");
    } else if (!m_client->isResponding()) {
        label = QStringLiteral("Tracking (no answer)");
    } else if (asleep) {
        label = isTracking(d.mode) ? QStringLiteral("Tracking paused") : QStringLiteral("Tracking off");
    } else if (phase == CameraClient::TrackingPhase::Starting) {
        label = QStringLiteral("Starting %1…").arg(trackModeLabel(want.mode).toLower());
        look = SwitchButton::Look::Pending;
    } else if (phase == CameraClient::TrackingPhase::Stopping) {
        label = QStringLiteral("Stopping…");
        look = SwitchButton::Look::Pending;
    } else if (live) {
        label = QStringLiteral("Tracking on");
        look = SwitchButton::Look::On;
    } else if (d.mode == TrackMode::Switching) {
        label = QStringLiteral("Switching…");
        look = SwitchButton::Look::Pending;
    } else {
        label = QStringLiteral("Tracking off");
    }
    if (m_toggle->text() != label) m_toggle->setText(label);
    m_toggle->setLook(look);
    m_toggle->setChecked(false);
    m_toggle->setToolTip(live || phase == CameraClient::TrackingPhase::Starting
                             ? QStringLiteral("Tracking is on. Click or press T to turn it off.")
                             : QStringLiteral("Tracking is off. Click or press T to start %1.")
                                   .arg(trackModeLabel(m_client->preferredFraming()).toLower()));

    // Selected = what the camera confirms; pending = what was asked for.
    m_framing->setCurrent(live ? int(d.mode) : -1);
    const bool starting = phase == CameraClient::TrackingPhase::Starting;
    m_framing->setPending(starting ? int(want.mode) : -1);
    int comboIndex = 0;
    const TrackMode shown = starting ? want.mode : (live ? d.mode : TrackMode::Off);
    for (int i = 1; i < m_more->count(); ++i)
        if (m_more->itemData(i).toInt() == int(shown)) comboIndex = i;
    if (m_more->currentIndex() != comboIndex) m_more->setCurrentIndex(comboIndex);
    setProp(m_more, "active", comboIndex > 0 && live && !starting);
    setProp(m_more, "pending", comboIndex > 0 && starting);

    setNote(QString());

    QString hint;
    bool error = false;
    if (!d.connected) {
        hint.clear();
    } else if (m_refused) {
        error = true;
        hint = isHuman(*m_refused)
                   ? QStringLiteral("%1 did not start: the camera needs to see a person. Step into view, then press T.")
                         .arg(trackModeLabel(*m_refused))
                   : QStringLiteral("%1 did not start. Press T to try again.").arg(trackModeLabel(*m_refused));
    } else if (asleep) {
        hint = QStringLiteral("The camera is asleep, so it is not tracking. Wake it to change tracking.");
    } else if (starting) {
        hint = isHuman(want.mode) ? QStringLiteral("Waiting for the camera. It starts once it sees a person.")
                                  : QStringLiteral("Waiting for the camera.");
    } else if (live) {
        hint = QStringLiteral("The camera follows %1. Aiming by hand turns tracking off.")
                   .arg(d.mode == TrackMode::Group ? QStringLiteral("the group") : QStringLiteral("the subject"));
    } else if (d.mode == TrackMode::Off) {
        hint = QStringLiteral("Off: the camera stays where you aim it. T starts %1; F changes which.")
                   .arg(trackModeLabel(m_client->preferredFraming()).toLower());
    }
    if (m_hint->text() != hint) m_hint->setText(hint);
    setProp(m_hint, "error", error);
    m_hint->setVisible(!hint.isEmpty());
}

// ---- Aim -------------------------------------------------------------------

AimCard::AimCard(CameraClient *client, QWidget *parent) : Card(QStringLiteral("Aim"), parent), m_client(client)
{
    m_pad = new AimPad(this);
    m_pad->setRange(kYawMax, 60);
    m_pad->setPitchRange(kPitchMin, kPitchMax);
    m_pad->setPitchSign(-1);  // the camera's positive pitch looks down
    connect(m_pad, &AimPad::aimRequested, this, [this](double y, double p) { m_client->aim(y, p); });
    connect(m_pad, &AimPad::recentreRequested, this, [this]() { m_client->recentre(); });
    body()->addWidget(m_pad);

    m_jogger = new Jogger(m_client, this);
    m_jogger->setSigns(m_pad->yawSign(), m_pad->pitchSign());

    auto *row = new QHBoxLayout;
    row->setSpacing(6);
    struct A { const char *text; const char *tip; int dx, dy; };
    const A arrows[4] = {{"◀", "Turn left: click for a step, hold to keep turning (←; Shift: bigger, faster)", -1, 0},
                         {"▲", "Tilt up: click for a step, hold to keep tilting (↑)", 0, 1},
                         {"▼", "Tilt down: click for a step, hold to keep tilting (↓)", 0, -1},
                         {"▶", "Turn right: click for a step, hold to keep turning (→)", 1, 0}};
    for (int i = 0; i < 4; ++i) {
        auto *b = smallButton(QString::fromUtf8(arrows[i].text), QString::fromUtf8(arrows[i].tip), this);
        b->setFixedWidth(40);
        const int dx = arrows[i].dx, dy = arrows[i].dy;
        // A click nudges one step; held, the camera keeps moving until it is
        // let go (or the pointer leaves the button, or focus goes).
        connect(b, &QPushButton::pressed, this, [this, i, dx, dy]() {
            m_jogger->press(kButtonSource + i, dx, dy, QApplication::keyboardModifiers() & Qt::ShiftModifier);
        });
        connect(b, &QPushButton::released, this, [this, i]() { m_jogger->release(kButtonSource + i); });
        m_arrows[i] = b;
        row->addWidget(b);
    }
    row->addStretch(1);
    m_recentre = smallButton(QStringLiteral("Recentre"), QStringLiteral("Point the camera straight ahead (C or Home)"), this);
    connect(m_recentre, &QPushButton::clicked, this, [this]() { m_client->recentre(); });
    row->addWidget(m_recentre);
    body()->addLayout(row);
}

void AimCard::setYawSign(int sign)
{
    m_pad->setYawSign(sign);
    m_jogger->setSigns(m_pad->yawSign(), m_pad->pitchSign());
}

void AimCard::nudge(int dx, int dy, double step)
{
    m_client->nudgeAim(dx * step * m_pad->yawSign(), dy * step * m_pad->pitchSign());
}

void AimCard::refresh()
{
    const CameraState &s = m_client->state();
    const CameraState &d = m_client->deviceState();
    const bool can = m_client->canControl();
    m_pad->setEnabled(can);
    m_recentre->setEnabled(can);
    for (auto *b : m_arrows) b->setEnabled(can);
    m_pad->setPositions(s.gimbalKnown && s.connected, s.yaw, s.pitch, d.gimbalKnown ? d.yaw : s.yaw,
                        d.gimbalKnown ? d.pitch : s.pitch);

    m_pad->setCaption(s.connected && m_client->isResponding() && isTracking(d.mode) && d.run != RunState::Asleep ? QStringLiteral("Tracking is steering") : QString());

    const bool pending = m_client->isPending(CameraClient::FieldAim);
    if (pending) {
        m_failed = false;
    } else if (m_wasPending && d.connected) {
        const CameraState &want = m_client->requestedState();
        m_failed = !d.gimbalKnown || std::abs(d.yaw - want.yaw) > 2.0 || std::abs(d.pitch - want.pitch) > 2.0;
    }
    if (!d.connected) m_failed = false;
    m_wasPending = pending;

    if (pending) setNote(QStringLiteral("Moving…"), Note::Pending);
    else if (m_failed) setNote(QStringLiteral("Did not move"), Note::Error);
    else if (s.connected && d.gimbalKnown)
        setNote(QStringLiteral("Pan %1°  Tilt %2°").arg(signedDeg(d.yaw), signedDeg(d.pitch)));
    else setNote(QString());
}

// ---- Zoom ------------------------------------------------------------------

ZoomCard::ZoomCard(CameraClient *client, QWidget *parent) : Card(QStringLiteral("Zoom & view"), parent), m_client(client)
{
    auto *row = new QHBoxLayout;
    row->setSpacing(8);
    m_minus = smallButton(QStringLiteral("−"), QStringLiteral("Zoom out (−)"), this);
    m_plus = smallButton(QStringLiteral("+"), QStringLiteral("Zoom in (+)"), this);
    m_minus->setFixedWidth(36);
    m_plus->setFixedWidth(36);
    m_minus->setAutoRepeat(true);
    m_plus->setAutoRepeat(true);
    m_slider = new QuietSlider(Qt::Horizontal, this);
    m_slider->setRange(100, 400);
    m_slider->setPageStep(10);
    m_slider->setFocusPolicy(Qt::StrongFocus);
    m_slider->setToolTip(QStringLiteral("Zoom 1× to 4× (+ and −, 0 for 1×)"));
    m_value = new QLabel(QStringLiteral("—"), this);
    m_value->setProperty("role", "value");
    m_value->setMinimumWidth(44);
    m_value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    row->addWidget(m_minus);
    row->addWidget(m_slider, 1);
    row->addWidget(m_plus);
    row->addWidget(m_value);
    body()->addLayout(row);

    connect(m_slider, &QSlider::valueChanged, this, [this](int v) { m_client->setZoom(v / 100.0); });
    connect(m_minus, &QPushButton::clicked, this, [this]() { m_client->stepZoom(-0.1); });
    connect(m_plus, &QPushButton::clicked, this, [this]() { m_client->stepZoom(0.1); });

    auto *autoRow = new QHBoxLayout;
    m_auto = new QCheckBox(QStringLiteral("Auto-zoom while tracking"), this);
    m_auto->setFocusPolicy(Qt::StrongFocus);
    m_autoNote = new QLabel(this);
    m_autoNote->setProperty("role", "cardNote");
    autoRow->addWidget(m_auto);
    autoRow->addStretch(1);
    autoRow->addWidget(m_autoNote);
    connect(m_auto, &QCheckBox::clicked, this, [this]() {
        const auto cur = m_client->state().autoZoom;
        m_client->setAutoZoom(!(cur.has_value() && *cur));
        refresh();
    });
    body()->addLayout(autoRow);

    auto *fovHead = new QHBoxLayout;
    auto *fovLabel = new QLabel(QStringLiteral("Field of view"), this);
    fovLabel->setProperty("role", "hint");
    m_fovNote = new QLabel(this);
    m_fovNote->setProperty("role", "cardNote");
    fovHead->addWidget(fovLabel);
    fovHead->addStretch(1);
    fovHead->addWidget(m_fovNote);
    body()->addSpacing(2);
    body()->addLayout(fovHead);
    m_fov = new SegmentedControl(0, this);
    m_fov->addOption(int(Fov::Wide86), QStringLiteral("86° wide"), QStringLiteral("Widest view, zoom 1× (V cycles)"));
    m_fov->addOption(int(Fov::Medium78), QStringLiteral("78°"),
                     QStringLiteral("Medium view: the camera crops to it and reports zoom 1.15× (V cycles)"));
    m_fov->addOption(int(Fov::Narrow65), QStringLiteral("65° narrow"),
                     QStringLiteral("Narrowest view: the camera crops to it and reports zoom 1.45× (V cycles)"));
    connect(m_fov, &SegmentedControl::activated, this, [this](int id) {
        m_client->setFov(Fov(id));
        refresh();
    });
    body()->addWidget(m_fov);
}

void ZoomCard::refresh()
{
    const CameraState &s = m_client->state();
    const CameraState &d = m_client->deviceState();
    const CameraState &want = m_client->requestedState();
    const bool can = m_client->canControl();
    for (QWidget *w : {static_cast<QWidget *>(m_slider), static_cast<QWidget *>(m_minus),
                       static_cast<QWidget *>(m_plus), static_cast<QWidget *>(m_auto)})
        w->setEnabled(can);

    if (!m_slider->isSliderDown()) {
        const int v = s.zoomKnown ? qRound(s.zoom * 100) : 100;
        if (m_slider->value() != v) {
            QSignalBlocker b(m_slider);
            m_slider->setValue(v);
        }
    }
    const QString text = s.connected && s.zoomKnown ? zoomText(s.zoom) : QStringLiteral("—");
    if (m_value->text() != text) m_value->setText(text);

    const bool pending = m_client->isPending(CameraClient::FieldZoom);
    if (pending) m_zoomFailed = false;
    else if (m_zoomWasPending && d.connected)
        m_zoomFailed = !d.zoomKnown || std::abs(d.zoom - want.zoom) > 0.06;
    if (!d.connected) m_zoomFailed = false;
    m_zoomWasPending = pending;
    if (pending) setNote(QStringLiteral("Zooming…"), Note::Pending);
    else if (m_zoomFailed) setNote(QStringLiteral("Zoom did not change"), Note::Error);
    else setNote(QString());

    const QString anote = s.connected && !s.autoZoom.has_value()
                              ? (can ? QStringLiteral("Unknown · click to set") : QStringLiteral("Unknown"))
                              : QString();
    if (m_autoNote->text() != anote) m_autoNote->setText(anote);
    {
        QSignalBlocker b(m_auto);
        if (!s.autoZoom.has_value()) {
            m_auto->setTristate(true);
            m_auto->setCheckState(Qt::PartiallyChecked);
            m_auto->setToolTip(QStringLiteral("The camera does not report this setting. Click to turn it on (A)."));
        } else {
            m_auto->setTristate(false);
            m_auto->setCheckState(*s.autoZoom ? Qt::Checked : Qt::Unchecked);
            m_auto->setToolTip(QStringLiteral("Let tracking change the zoom to keep the framing (A)."));
        }
    }

    m_fov->setEnabled(can);
    // On a Tiny 2 a field of view is a crop the camera reports as zoom (78°
    // reads 1.15x, 65° 1.45x) and a zoom request makes it forget the field
    // of view. So the view shown is the one the zoom stands for: one truth,
    // whichever control was used last.
    // The zoom the camera will report for a new view is held with it; the
    // view counts as on its way until both are settled.
    const bool fovPending = m_client->isPending(CameraClient::FieldFov) ||
                            (m_fovWasPending && m_client->isPending(CameraClient::FieldZoom) &&
                             std::abs(want.zoom - zoomForFov(want.fov)) < 0.01);
    Fov shownFov = d.zoomKnown ? fovForZoom(d.zoom) : d.fov;
    // Just after a change the zoom reading can lag a poll behind the view
    // the camera took; within the zoom tolerance the view stands.
    if (d.zoomKnown && shownFov == Fov::Unknown && d.fov != Fov::Unknown && std::abs(d.zoom - zoomForFov(d.fov)) <= 0.06)
        shownFov = d.fov;
    m_fov->setCurrent(d.connected && shownFov != Fov::Unknown && !fovPending ? int(shownFov) : -1);
    m_fov->setPending(fovPending ? int(want.fov) : -1);
    if (fovPending) m_fovFailed = false;
    else if (m_fovWasPending && d.connected) m_fovFailed = shownFov != want.fov && d.fov != want.fov;
    if (!d.connected) m_fovFailed = false;
    m_fovWasPending = fovPending;
    QString fnote;
    bool fnoteError = false;
    if (fovPending) fnote = QStringLiteral("Changing…");
    else if (m_fovFailed) {
        fnote = QStringLiteral("Did not change");
        fnoteError = true;
    } else if (s.connected && d.zoomKnown && shownFov == Fov::Unknown)
        fnote = d.zoom > zoomForFov(Fov::Narrow65)   ? QStringLiteral("Zoomed in past 65°")
                : d.zoom > zoomForFov(Fov::Medium78) ? QStringLiteral("Between 78° and 65°")
                                                     : QStringLiteral("Between 86° and 78°");
    else if (s.connected && d.zoomKnown && shownFov != Fov::Wide86)
        fnote = QStringLiteral("Reads as %1 zoom").arg(zoomText(zoomForFov(shownFov)));
    else if (s.connected && !d.zoomKnown && !s.fovReported)
        fnote = d.fov == Fov::Unknown ? QStringLiteral("Not reported") : QStringLiteral("Set by this app");
    if (m_fovNote->text() != fnote) m_fovNote->setText(fnote);
    setProp(m_fovNote, "pending", fovPending);
    setProp(m_fovNote, "error", fnoteError);
}

// ---- Presets ---------------------------------------------------------------

PresetsBar::PresetsBar(CameraClient *client, PresetStore *store, QWidget *parent)
    : QFrame(parent), m_client(client), m_store(store)
{
    setObjectName(QStringLiteral("Bar"));
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(12, 8, 8, 8);
    row->setSpacing(6);
    m_label = new QLabel(QStringLiteral("POSITIONS"), this);
    m_label->setProperty("role", "cardTitle");
    row->addWidget(m_label);
    row->addSpacing(6);
    for (int i = 0; i < PresetStore::kSlots; ++i) {
        const int slot = i + 1;
        auto *b = new QPushButton(this);
        b->setFocusPolicy(Qt::StrongFocus);
        b->setProperty("role", "preset");
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        b->setMinimumWidth(40);
        b->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(b, &QWidget::customContextMenuRequested, this, [this, slot]() { askRename(slot); });
        connect(b, &QPushButton::clicked, this, [this, slot]() {
            const bool saving = isArmed() || (QApplication::keyboardModifiers() & Qt::ControlModifier);
            if (saving) save(slot);
            else recall(slot);
        });
        m_buttons[i] = b;
        row->addWidget(b, 1);
    }
    m_saveMode = smallButton(QStringLiteral("Save…"),
                             QStringLiteral("Then click a slot to store the current position and zoom (or Ctrl+1–4). "
                                            "Esc cancels."),
                             this);
    m_saveMode->setCheckable(true);
    m_saveMode->setProperty("role", "toggle");
    connect(m_saveMode, &QPushButton::toggled, this, [this](bool on) { arm(on); });
    row->addWidget(m_saveMode);

    m_armTimer.setSingleShot(true);
    m_armTimer.setInterval(kArmTimeoutMs);
    connect(&m_armTimer, &QTimer::timeout, this, [this]() { arm(false); });
}

void PresetsBar::setSettings(QSettings *settings)
{
    m_settings = settings;
    refresh();
}

bool PresetsBar::isArmed() const
{
    return m_saveMode->isChecked();
}

void PresetsBar::arm(bool on)
{
    if (m_saveMode->isChecked() != on) {
        m_saveMode->setChecked(on);  // re-enters through toggled()
        return;
    }
    if (on) {
        m_armTimer.start();
        qApp->installEventFilter(this);
        emit message(QStringLiteral("Click a slot to save the current position and zoom into it. Esc cancels."), false);
    } else {
        m_armTimer.stop();
        qApp->removeEventFilter(this);
    }
    refresh();
}

bool PresetsBar::eventFilter(QObject *obj, QEvent *e)
{
    // While armed, a press anywhere but a slot or the Save button disarms.
    if (e->type() == QEvent::MouseButtonPress && isArmed()) {
        auto *w = qobject_cast<QWidget *>(obj);
        bool ours = false;
        for (QWidget *x = w; x; x = x->parentWidget())
            if (x == m_saveMode || std::find(m_buttons.begin(), m_buttons.end(), x) != m_buttons.end()) ours = true;
        if (w && !ours) arm(false);
    }
    return QFrame::eventFilter(obj, e);
}

QString PresetsBar::name(int slot) const
{
    return m_settings ? m_settings->value(QStringLiteral("presetNames/%1").arg(slot)).toString().trimmed() : QString();
}

void PresetsBar::rename(int slot, const QString &name)
{
    if (!m_settings || slot < 1 || slot > PresetStore::kSlots) return;
    const QString key = QStringLiteral("presetNames/%1").arg(slot);
    if (name.trimmed().isEmpty()) m_settings->remove(key);
    else m_settings->setValue(key, name.trimmed().left(24));
    refresh();
}

void PresetsBar::askRename(int slot)
{
    if (!m_store->get(slot).set || !m_settings) return;
    bool ok = false;
    const QString n = QInputDialog::getText(this, QStringLiteral("Name position %1").arg(slot),
                                            QStringLiteral("Name (empty for none):"), QLineEdit::Normal, name(slot), &ok);
    if (ok) rename(slot, n);
}

void PresetsBar::recall(int slot)
{
    if (isArmed()) arm(false);
    const Preset p = m_store->get(slot);
    if (!p.set) {
        emit message(QStringLiteral("Position %1 is empty. Aim the camera, then press Ctrl+%1 to save it.").arg(slot), false);
        return;
    }
    if (!m_client->canControl()) {
        m_client->aim(p.yaw, p.pitch);  // reports why it cannot
        return;
    }
    m_client->aim(p.yaw, p.pitch);
    m_client->setZoom(p.zoom);
    const QString n = name(slot);
    emit message(n.isEmpty() ? QStringLiteral("Moving to position %1.").arg(slot)
                             : QStringLiteral("Moving to position %1 (%2).").arg(slot).arg(n),
                 false);
}

void PresetsBar::save(int slot)
{
    arm(false);
    const Preset p = PresetStore::fromState(m_client->deviceState());
    if (!m_client->isConnected() || !p.set) {
        emit message(QStringLiteral("Cannot save: the camera's position is not known yet."), true);
        return;
    }
    m_undo = Undo{slot, m_store->get(slot), name(slot)};
    m_store->save(slot, p);
    if (m_settings && m_undo->before.set) m_settings->remove(QStringLiteral("presetNames/%1").arg(slot));
    emit message(QStringLiteral("Saved position %1 (%2).").arg(slot).arg(PresetStore::describe(p)), false);
    emit saved(slot);
    refresh();
}

bool PresetsBar::undo()
{
    if (!m_undo) return false;
    const Undo u = *m_undo;
    m_undo.reset();
    if (u.before.set) m_store->save(u.slot, u.before);
    else m_store->clear(u.slot);
    rename(u.slot, u.name);
    emit message(u.before.set ? QStringLiteral("Position %1 is back as it was.").arg(u.slot)
                              : QStringLiteral("Position %1 is empty again.").arg(u.slot),
                 false);
    refresh();
    return true;
}

void PresetsBar::refresh()
{
    const bool can = m_client->canControl();
    const bool armed = isArmed();
    for (int i = 0; i < PresetStore::kSlots; ++i) {
        const int slot = i + 1;
        const Preset p = m_store->get(slot);
        QPushButton *b = m_buttons[i];
        const QString n = name(slot);
        QString text;
        if (armed) text = QStringLiteral("Save to %1").arg(slot);
        else if (p.set && !n.isEmpty()) text = QStringLiteral("%1 · %2").arg(slot).arg(n);
        else text = QStringLiteral("%1 · %2").arg(slot).arg(PresetStore::describe(p));
        if (b->text() != text) b->setText(text);
        setProp(b, "empty", !p.set && !armed);
        setProp(b, "armed", armed);
        b->setEnabled(can || armed);
        b->setToolTip(armed ? QStringLiteral("Save the current position here")
                            : p.set ? QStringLiteral("Go to position %1 (%1): %2. Ctrl+click or Ctrl+%1 saves; "
                                                     "right-click names it.")
                                          .arg(slot)
                                          .arg(PresetStore::describe(p))
                                    : QStringLiteral("Empty. Aim the camera, then Ctrl+%1 saves here.").arg(slot));
    }
    m_saveMode->setEnabled(can);
    if (!can && armed) arm(false);
}
