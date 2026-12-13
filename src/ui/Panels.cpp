#include "Panels.h"

#include "AimPad.h"
#include "SegmentedControl.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QStyle>
#include <QVBoxLayout>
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
    b->setFocusPolicy(Qt::NoFocus);
    b->setToolTip(tip);
    return b;
}
}  // namespace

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

void Card::setNote(const QString &text, bool pending)
{
    if (m_note->text() != text) m_note->setText(text);
    setProp(m_note, "pending", pending);
}

// ---- Tracking --------------------------------------------------------------

static const TrackMode kMainFramings[] = {TrackMode::FullBody, TrackMode::UpperBody, TrackMode::CloseUp,
                                          TrackMode::Group};
static const TrackMode kOtherModes[] = {TrackMode::Hand, TrackMode::Desk, TrackMode::Whiteboard,
                                        TrackMode::Headless, TrackMode::LowerBody};

TrackingCard::TrackingCard(CameraClient *client, QWidget *parent) : Card(QStringLiteral("Tracking"), parent), m_client(client)
{
    m_toggle = new QPushButton(QStringLiteral("Tracking off"), this);
    m_toggle->setCheckable(true);
    m_toggle->setFocusPolicy(Qt::NoFocus);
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

    m_more = new QComboBox(this);
    m_more->setFocusPolicy(Qt::NoFocus);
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
}

void TrackingCard::nextFraming()
{
    const TrackMode cur = m_client->state().mode;
    int idx = -1;
    for (int i = 0; i < 4; ++i)
        if (kMainFramings[i] == cur) idx = i;
    m_client->setTrackMode(kMainFramings[(idx + 1) % 4]);
}

void TrackingCard::refresh()
{
    const CameraState &s = m_client->state();
    const bool can = m_client->canControl();
    const bool pending = m_client->isPending(CameraClient::FieldMode) || s.mode == TrackMode::Switching;
    const bool on = isTracking(s.mode);

    for (QWidget *w : {static_cast<QWidget *>(m_toggle), static_cast<QWidget *>(m_framing),
                       static_cast<QWidget *>(m_more)})
        w->setEnabled(can);

    m_toggle->setChecked(on);
    QString label;
    if (!s.connected || s.mode == TrackMode::Unknown) label = QStringLiteral("Tracking");
    else if (s.mode == TrackMode::Switching) label = QStringLiteral("Switching…");
    else if (on) label = QStringLiteral("Tracking on");
    else label = QStringLiteral("Tracking off");
    if (m_toggle->text() != label) m_toggle->setText(label);

    m_framing->setCurrent(on ? int(s.mode) : -1);
    int comboIndex = 0;
    for (int i = 1; i < m_more->count(); ++i)
        if (on && m_more->itemData(i).toInt() == int(s.mode)) comboIndex = i;
    if (m_more->currentIndex() != comboIndex) m_more->setCurrentIndex(comboIndex);
    setProp(m_more, "active", comboIndex > 0);

    setNote(pending ? QStringLiteral("Switching…") : QString(), pending);

    QString hint;
    if (!s.connected) hint.clear();
    else if (s.run == RunState::Asleep) hint = QStringLiteral("Wake the camera to change tracking.");
    else if (!on && s.mode == TrackMode::Off)
        hint = QStringLiteral("Off: the camera stays where you aim it. Pick a framing to start, or press T for %1.")
                   .arg(trackModeLabel(m_client->preferredFraming()).toLower());
    else if (on)
        hint = QStringLiteral("The camera follows %1. Aiming by hand turns tracking off.")
                   .arg(s.mode == TrackMode::Group ? QStringLiteral("the group") : QStringLiteral("the subject"));
    if (m_hint->text() != hint) m_hint->setText(hint);
    m_hint->setVisible(!hint.isEmpty());
}

// ---- Aim -------------------------------------------------------------------

AimCard::AimCard(CameraClient *client, QWidget *parent) : Card(QStringLiteral("Aim"), parent), m_client(client)
{
    m_pad = new AimPad(this);
    m_pad->setRange(120, 60);
    m_pad->setPitchSign(-1);  // the camera's positive pitch looks down
    connect(m_pad, &AimPad::aimRequested, this, [this](double y, double p) { m_client->aim(y, p); });
    connect(m_pad, &AimPad::recentreRequested, this, [this]() { m_client->recentre(); });
    body()->addWidget(m_pad);

    auto *row = new QHBoxLayout;
    row->setSpacing(6);
    struct A { const char *text; const char *tip; int dx, dy; };
    const A arrows[4] = {{"◀", "Turn left (←, Shift for bigger steps)", -1, 0},
                         {"▲", "Tilt up (↑)", 0, 1},
                         {"▼", "Tilt down (↓)", 0, -1},
                         {"▶", "Turn right (→)", 1, 0}};
    for (int i = 0; i < 4; ++i) {
        auto *b = smallButton(QString::fromUtf8(arrows[i].text), QString::fromUtf8(arrows[i].tip), this);
        b->setAutoRepeat(true);
        b->setAutoRepeatDelay(350);
        b->setAutoRepeatInterval(90);
        b->setFixedWidth(38);
        const int dx = arrows[i].dx, dy = arrows[i].dy;
        connect(b, &QPushButton::clicked, this, [this, dx, dy]() {
            nudge(dx, dy, QApplication::keyboardModifiers() & Qt::ShiftModifier ? 10.0 : 3.0);
        });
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

    m_pad->setCaption(s.connected && isTracking(s.mode) ? QStringLiteral("Tracking is steering") : QString());

    const bool pending = m_client->isPending(CameraClient::FieldAim);
    QString text;
    if (pending) text = QStringLiteral("Moving…");
    else if (s.connected && d.gimbalKnown)
        text = QStringLiteral("Pan %1°  Tilt %2°").arg(signedDeg(d.yaw), signedDeg(d.pitch));
    setNote(text, pending);
}

// ---- Zoom ------------------------------------------------------------------

ZoomCard::ZoomCard(CameraClient *client, QWidget *parent) : Card(QStringLiteral("Zoom & view"), parent), m_client(client)
{
    auto *row = new QHBoxLayout;
    row->setSpacing(8);
    m_minus = smallButton(QStringLiteral("−"), QStringLiteral("Zoom out (−)"), this);
    m_plus = smallButton(QStringLiteral("+"), QStringLiteral("Zoom in (+)"), this);
    m_minus->setFixedWidth(34);
    m_plus->setFixedWidth(34);
    m_minus->setAutoRepeat(true);
    m_plus->setAutoRepeat(true);
    m_slider = new QSlider(Qt::Horizontal, this);
    m_slider->setRange(100, 400);
    m_slider->setFocusPolicy(Qt::NoFocus);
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
    m_auto->setFocusPolicy(Qt::NoFocus);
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
    m_fov->addOption(int(Fov::Wide86), QStringLiteral("86° wide"), QStringLiteral("Widest view (V cycles)"));
    m_fov->addOption(int(Fov::Medium78), QStringLiteral("78°"), QStringLiteral("Medium view (V cycles)"));
    m_fov->addOption(int(Fov::Narrow65), QStringLiteral("65° narrow"), QStringLiteral("Narrowest view (V cycles)"));
    connect(m_fov, &SegmentedControl::activated, this, [this](int id) {
        m_client->setFov(Fov(id));
        refresh();
    });
    body()->addWidget(m_fov);
}

void ZoomCard::refresh()
{
    const CameraState &s = m_client->state();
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
    const QString text = s.connected && s.zoomKnown ? QStringLiteral("%1×").arg(s.zoom, 0, 'f', 1) : QStringLiteral("—");
    if (m_value->text() != text) m_value->setText(text);
    const bool pending = m_client->isPending(CameraClient::FieldZoom);
    setNote(pending ? QStringLiteral("Zooming…") : QString(), pending);

    const QString anote = s.connected && !s.autoZoom.has_value() ? QStringLiteral("Not reported") : QString();
    if (m_autoNote->text() != anote) m_autoNote->setText(anote);
    {
        QSignalBlocker b(m_auto);
        if (!s.autoZoom.has_value()) {
            m_auto->setCheckState(Qt::PartiallyChecked);
            m_auto->setToolTip(QStringLiteral("The camera does not report this setting. Click to set it (A)."));
        } else {
            m_auto->setTristate(false);
            m_auto->setCheckState(*s.autoZoom ? Qt::Checked : Qt::Unchecked);
            m_auto->setToolTip(QStringLiteral("Let tracking change the zoom to keep the framing (A)."));
        }
    }

    m_fov->setEnabled(can);
    m_fov->setCurrent(s.connected && s.fov != Fov::Unknown ? int(s.fov) : -1);
    const bool fovPending = m_client->isPending(CameraClient::FieldFov);
    QString fnote;
    if (fovPending) fnote = QStringLiteral("Changing…");
    else if (s.connected && !s.fovReported)
        fnote = s.fov == Fov::Unknown ? QStringLiteral("Not reported") : QStringLiteral("Set by this app");
    if (m_fovNote->text() != fnote) m_fovNote->setText(fnote);
    setProp(m_fovNote, "pending", fovPending);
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
        b->setFocusPolicy(Qt::NoFocus);
        b->setProperty("role", "preset");
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        b->setMinimumWidth(40);
        connect(b, &QPushButton::clicked, this, [this, slot]() {
            const bool saving = m_saveMode->isChecked() || (QApplication::keyboardModifiers() & Qt::ControlModifier);
            if (saving) save(slot);
            else recall(slot);
        });
        m_buttons[i] = b;
        row->addWidget(b, 1);
    }
    m_saveMode = smallButton(QStringLiteral("Save…"), QStringLiteral("Then click a slot to store the current position and zoom (or Ctrl+1–4)"), this);
    m_saveMode->setCheckable(true);
    m_saveMode->setProperty("role", "toggle");
    connect(m_saveMode, &QPushButton::toggled, this, [this](bool on) {
        if (on) emit message(QStringLiteral("Click a slot to save the current position and zoom into it."), false);
        refresh();
    });
    row->addWidget(m_saveMode);
}

void PresetsBar::recall(int slot)
{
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
    emit message(QStringLiteral("Moving to position %1.").arg(slot), false);
}

void PresetsBar::save(int slot)
{
    m_saveMode->setChecked(false);
    const Preset p = PresetStore::fromState(m_client->deviceState());
    if (!m_client->isConnected() || !p.set) {
        emit message(QStringLiteral("Cannot save: the camera's position is not known yet."), true);
        return;
    }
    m_store->save(slot, p);
    emit message(QStringLiteral("Saved position %1 (%2).").arg(slot).arg(PresetStore::describe(p)), false);
    refresh();
}

void PresetsBar::refresh()
{
    const bool can = m_client->canControl();
    for (int i = 0; i < PresetStore::kSlots; ++i) {
        const Preset p = m_store->get(i + 1);
        QPushButton *b = m_buttons[i];
        const QString text = QStringLiteral("%1 · %2").arg(i + 1).arg(PresetStore::describe(p));
        if (b->text() != text) b->setText(text);
        setProp(b, "empty", !p.set);
        b->setEnabled(can);
        b->setToolTip(m_saveMode->isChecked() ? QStringLiteral("Save the current position here")
                                              : QStringLiteral("Go to position %1 (%1). Ctrl+click or Ctrl+%1 saves.").arg(i + 1));
    }
    m_saveMode->setEnabled(can);
}
