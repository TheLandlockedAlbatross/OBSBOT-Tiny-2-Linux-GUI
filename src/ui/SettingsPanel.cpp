#include "SettingsPanel.h"

#include "Jog.h"
#include "SegmentedControl.h"
#include "SettingControls.h"
#include "Theme.h"

#include <QApplication>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStyle>
#include <QVBoxLayout>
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

// A status line under a card: red for an error, italic for "on its way".
void setStatus(QLabel *l, const QString &text, bool error, bool pending)
{
    setText(l, text);
    setProp(l, "error", error);
    setProp(l, "pending", pending);
    l->setVisible(!text.isEmpty());
}

QLabel *hintLabel(const QString &text, QWidget *parent)
{
    auto *l = new QLabel(text, parent);
    l->setProperty("role", "hint");
    l->setWordWrap(true);
    return l;
}

QPushButton *button(const QString &text, const QString &tip, QWidget *parent, const char *role = "compact")
{
    auto *b = new QPushButton(text, parent);
    b->setFocusPolicy(Qt::StrongFocus);
    b->setToolTip(tip);
    b->setProperty("role", role);
    return b;
}

QString deg(double v)
{
    const int n = qRound(v);
    return n < 0 ? QStringLiteral("−%1°").arg(-n) : QStringLiteral("%1°").arg(n);
}

QString describe(const GimbalPosition &p)
{
    return QStringLiteral("pan %1, tilt %2, %3×").arg(deg(p.yaw), deg(p.pitch)).arg(p.zoom, 0, 'f', 1);
}

// The camera keeps names of at most 63 bytes of UTF-8.
QString fitName(QString n)
{
    n = n.trimmed();
    while (n.toUtf8().size() > kCameraPresetNameMax) n.chop(1);
    return n;
}

bool isConnectedAndAnswering(const CameraClient *c)
{
    return c->isConnected() && c->isResponding();
}
}  // namespace

// ---- camera presets ---------------------------------------------------------------

CameraPresetsCard::CameraPresetsCard(CameraClient *client, QWidget *parent)
    : Card(QStringLiteral("Camera presets"), parent), m_client(client)
{
    setNote(SettingsPanel::storedNote());
    m_hint = hintLabel(QStringLiteral("Three positions kept in the camera: they stay after unplugging, work with any "
                                      "computer and answer the voice command “Preset position 1/2/3”. Positions 1–4 "
                                      "under the picture are different: this app keeps them on this computer."),
                       this);
    body()->addWidget(m_hint);
    for (int slot = 0; slot < kCameraPresetSlots; ++slot) {
        Row &r = m_rows[slot];
        auto *row = new QHBoxLayout;
        row->setSpacing(6);
        r.go = button(QString(), QString(), this, "preset");
        r.go->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        r.go->setMinimumWidth(80);
        r.edit = new QLineEdit(this);
        r.edit->setMaxLength(kCameraPresetNameMax);
        r.edit->setPlaceholderText(QStringLiteral("Name"));
        r.edit->setAccessibleName(QStringLiteral("Name of camera preset %1").arg(slot + 1));
        r.edit->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        r.edit->installEventFilter(this);
        r.edit->hide();
        r.save = button(QStringLiteral("Save"), QStringLiteral("Store the current view in camera preset %1").arg(slot + 1), this);
        r.rename = button(QStringLiteral("Rename"), QStringLiteral("Name camera preset %1").arg(slot + 1), this);
        r.del = button(QStringLiteral("Delete"), QStringLiteral("Empty camera preset %1 (Undo puts it back)").arg(slot + 1), this);
        connect(r.go, &QPushButton::clicked, this, [this, slot]() { go(slot); });
        connect(r.save, &QPushButton::clicked, this, [this, slot]() { save(slot); });
        connect(r.rename, &QPushButton::clicked, this, [this, slot]() {
            if (m_renaming == slot) finishRename(true);
            else startRename(slot);
        });
        connect(r.del, &QPushButton::clicked, this, [this, slot]() { remove(slot); });
        row->addWidget(r.go, 1);
        row->addWidget(r.edit, 1);
        row->addWidget(r.save);
        row->addWidget(r.rename);
        row->addWidget(r.del);
        body()->addLayout(row);
    }
    m_status = hintLabel(QString(), this);
    m_status->hide();
    body()->addWidget(m_status);

    connect(m_client, &CameraClient::fieldFailed, this, [this](CameraClient::Field f, FailureKind, const QString &text) {
        if (f != CameraClient::FieldPresets) return;
        m_error = text;
        refresh();
    });
}

QString CameraPresetsCard::slotText(int slot, const std::optional<CameraPreset> &p)
{
    if (!p) return QStringLiteral("%1 · Empty").arg(slot + 1);
    return QStringLiteral("%1 · %2").arg(slot + 1).arg(p->name.isEmpty() ? QStringLiteral("No name") : p->name);
}

std::optional<CameraPreset> CameraPresetsCard::preset(int slot) const
{
    for (const CameraPreset &p : m_client->cameraPresets())
        if (p.id == slot) return p;
    return std::nullopt;
}

QList<QWidget *> CameraPresetsCard::focusOrder() const
{
    QList<QWidget *> out;
    for (const Row &r : m_rows) out << r.go << r.edit << r.save << r.rename << r.del;
    return out;
}

void CameraPresetsCard::go(int slot)
{
    m_error.reset();
    if (!preset(slot)) return;
    m_client->gotoCameraPreset(slot);
    emit message(QStringLiteral("Moving to camera preset %1.").arg(slot + 1), false);
    refresh();
}

void CameraPresetsCard::save(int slot)
{
    if (m_renaming >= 0) finishRename(false);
    m_error.reset();
    const auto old = preset(slot);
    m_lastSlot = slot;
    m_client->saveCameraPreset(slot, old ? old->name : QString());
    if (m_client->isPending(CameraClient::FieldPresets)) {
        CameraClient *c = m_client;
        std::function<void()> undo = old ? std::function<void()>([c, p = *old]() { c->restoreCameraPreset(p); })
                                         : std::function<void()>([c, slot]() { c->deleteCameraPreset(slot); });
        emit undoable(QStringLiteral("Saved the current view as camera preset %1, in the camera.").arg(slot + 1), undo);
    }
    refresh();
}

void CameraPresetsCard::startRename(int slot)
{
    if (m_renaming >= 0) finishRename(false);
    const auto p = preset(slot);
    if (!p) return;
    m_error.reset();
    m_renaming = slot;
    Row &r = m_rows[slot];
    r.edit->setText(p->name);
    r.go->hide();
    r.edit->show();
    r.rename->setText(QStringLiteral("OK"));
    r.rename->setToolTip(QStringLiteral("Keep this name (Enter). Esc cancels."));
    r.edit->setFocus(Qt::OtherFocusReason);
    r.edit->selectAll();
}

void CameraPresetsCard::finishRename(bool keep)
{
    const int slot = m_renaming;
    if (slot < 0) return;
    m_renaming = -1;
    Row &r = m_rows[slot];
    const bool hadFocus = r.edit->hasFocus();
    const QString name = fitName(r.edit->text());
    r.edit->hide();
    r.go->show();
    r.rename->setText(QStringLiteral("Rename"));
    r.rename->setToolTip(QStringLiteral("Name camera preset %1").arg(slot + 1));
    if (hadFocus) r.rename->setFocus(Qt::OtherFocusReason);
    const auto old = preset(slot);
    if (keep && old && name != old->name) {
        m_lastSlot = slot;
        m_client->renameCameraPreset(slot, name);
        if (m_client->isPending(CameraClient::FieldPresets)) {
            CameraClient *c = m_client;
            emit undoable(QStringLiteral("Renamed camera preset %1 to “%2”.").arg(slot + 1).arg(name),
                          [c, slot, before = old->name]() { c->renameCameraPreset(slot, before); });
        }
    }
    refresh();
}

void CameraPresetsCard::remove(int slot)
{
    if (m_renaming >= 0) finishRename(false);
    m_error.reset();
    const auto old = preset(slot);
    if (!old) return;
    m_lastSlot = slot;
    m_client->deleteCameraPreset(slot);
    if (m_client->isPending(CameraClient::FieldPresets)) {
        CameraClient *c = m_client;
        emit undoable(QStringLiteral("Deleted camera preset %1 from the camera.").arg(slot + 1),
                      [c, p = *old]() { c->restoreCameraPreset(p); });
    }
    refresh();
}

bool CameraPresetsCard::eventFilter(QObject *obj, QEvent *e)
{
    if (m_renaming >= 0 && obj == m_rows[m_renaming].edit) {
        if (e->type() == QEvent::ShortcutOverride) {
            // Typing a name never fires the window's keys (Esc, arrows, letters).
            e->accept();
            return false;
        }
        if (e->type() == QEvent::KeyPress) {
            const int k = static_cast<QKeyEvent *>(e)->key();
            if (k == Qt::Key_Escape) {
                finishRename(false);
                return true;
            }
            if (k == Qt::Key_Return || k == Qt::Key_Enter) {
                finishRename(true);
                return true;
            }
        }
    }
    return Card::eventFilter(obj, e);
}

void CameraPresetsCard::refresh()
{
    const bool known = m_client->cameraPresetsKnown();
    const bool answering = isConnectedAndAnswering(m_client);
    const bool can = m_client->canControl();
    const bool pending = m_client->isPending(CameraClient::FieldPresets);
    if (!answering) m_error.reset();
    if (m_renaming >= 0 && (!answering || !preset(m_renaming))) finishRename(false);
    for (int slot = 0; slot < kCameraPresetSlots; ++slot) {
        Row &r = m_rows[slot];
        const auto p = preset(slot);
        const QString text = known ? slotText(slot, p) : QStringLiteral("%1 · —").arg(slot + 1);
        if (r.go->text() != text) r.go->setText(text);
        r.go->setEnabled(can && p.has_value());
        setProp(r.go, "empty", known && !p);
        setProp(r.go, "pending", pending && slot == m_lastSlot);
        r.go->setToolTip(p ? QStringLiteral("Go to camera preset %1: %2. Turns tracking off.").arg(slot + 1).arg(describe(p->position))
                           : QStringLiteral("Empty. Save stores the current view here."));
        r.save->setEnabled(answering && known);
        r.rename->setEnabled(answering && p.has_value());
        r.del->setEnabled(answering && p.has_value());
    }
    if (m_error) setStatus(m_status, *m_error, true, false);
    else if (pending) setStatus(m_status, QStringLiteral("Saving in the camera…"), false, true);
    else if (answering && !known) setStatus(m_status, QStringLiteral("The camera's presets have not been read yet."), false, false);
    else setStatus(m_status, QString(), false, false);
}

// ---- start position ----------------------------------------------------------------

StartPositionCard::StartPositionCard(CameraClient *client, QWidget *parent)
    : Card(QStringLiteral("Start position"), parent), m_client(client)
{
    setNote(SettingsPanel::storedNote());
    body()->addWidget(hintLabel(QStringLiteral("Where the camera points when it is switched on or plugged in."), this));
    m_value = new QLabel(this);
    m_value->setProperty("role", "valueChip");
    body()->addWidget(m_value);
    auto *row = new QHBoxLayout;
    row->setSpacing(6);
    m_go = button(QStringLiteral("Go there"), QStringLiteral("Point the camera at its start position (turns tracking off)"), this);
    m_set = button(QStringLiteral("Set to current view"),
                   QStringLiteral("Store the current pan, tilt and zoom as the start position, in the camera. Undo puts "
                                  "the old one back."),
                   this);
    m_reset = button(QStringLiteral("Reset"), QStringLiteral("Back to the camera's own default (Undo puts it back)"), this);
    row->addWidget(m_go);
    row->addWidget(m_set, 1);
    row->addWidget(m_reset);
    body()->addLayout(row);
    m_hint = hintLabel(QString(), this);
    m_hint->hide();
    body()->addWidget(m_hint);

    connect(m_go, &QPushButton::clicked, this, [this]() {
        m_error.reset();
        m_client->gotoBootPosition();
        emit message(QStringLiteral("Moving to the start position."), false);
        refresh();
    });
    connect(m_set, &QPushButton::clicked, this, &StartPositionCard::setHere);
    connect(m_reset, &QPushButton::clicked, this, &StartPositionCard::resetToDefault);
    connect(m_client, &CameraClient::fieldFailed, this, [this](CameraClient::Field f, FailureKind, const QString &text) {
        if (f != CameraClient::FieldBootPosition) return;
        m_error = text;
        refresh();
    });
}

void StartPositionCard::setHere()
{
    m_error.reset();
    const auto old = m_client->bootPosition();
    m_client->setBootPositionHere();
    if (m_client->isPending(CameraClient::FieldBootPosition)) {
        CameraClient *c = m_client;
        emit undoable(QStringLiteral("Start position set to the current view, in the camera."),
                      old ? std::function<void()>([c, p = *old]() { c->setBootPosition(p); }) : std::function<void()>());
    }
    refresh();
}

void StartPositionCard::resetToDefault()
{
    m_error.reset();
    const auto old = m_client->bootPosition();
    if (!isConnectedAndAnswering(m_client)) {
        m_client->resetBootPosition();  // says why not
        return;
    }
    m_client->resetBootPosition();
    CameraClient *c = m_client;
    emit undoable(QStringLiteral("Start position reset to the camera's default."),
                  old ? std::function<void()>([c, p = *old]() { c->setBootPosition(p); }) : std::function<void()>());
    refresh();
}

void StartPositionCard::refresh()
{
    const bool answering = isConnectedAndAnswering(m_client);
    const auto p = m_client->bootPosition();
    const bool pending = m_client->isPending(CameraClient::FieldBootPosition);
    if (!answering) m_error.reset();
    QString v = !answering ? QStringLiteral("—") : p ? describe(*p) : QStringLiteral("Not read yet");
    if (!v.isEmpty()) v[0] = v[0].toUpper();
    setText(m_value, v);
    setProp(m_value, "pending", pending);
    m_go->setEnabled(m_client->canControl() && p.has_value());
    m_set->setEnabled(answering && m_client->deviceState().gimbalKnown);
    m_reset->setEnabled(answering);
    if (m_error) setStatus(m_hint, *m_error, true, false);
    else if (pending) setStatus(m_hint, QStringLiteral("Saving in the camera…"), false, true);
    else setStatus(m_hint, QString(), false, false);
}

// ---- the panel -------------------------------------------------------------------

SettingsPanel::SettingsPanel(CameraClient *client, Jogger *jogger, QWidget *parent)
    : QWidget(parent), m_client(client), m_jogger(jogger)
{
    setObjectName(QStringLiteral("Settings"));
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(10);

    auto *top = new QHBoxLayout;
    top->setSpacing(8);
    m_tabs = new SegmentedControl(0, this);
    m_tabs->addOption(PicturePage, QStringLiteral("Picture"), QStringLiteral("Exposure, white balance, focus, colour"));
    m_tabs->addOption(AiPage, QStringLiteral("AI"), QStringLiteral("Tracking speed, gestures, tracking zone, voice commands"));
    m_tabs->addOption(MovementPage, QStringLiteral("Movement"), QStringLiteral("Hold to move, camera presets, start position"));
    m_tabs->addOption(DevicePage, QStringLiteral("Device"), QStringLiteral("Power-on, sleep, microphone; stored in the camera"));
    connect(m_tabs, &SegmentedControl::activated, this, [this](int id) { setPage(Page(id)); });
    m_close = new QPushButton(QStringLiteral("Done"), this);
    m_close->setProperty("role", "ghost");
    m_close->setFocusPolicy(Qt::StrongFocus);
    m_close->setToolTip(QStringLiteral("Back to the main controls (Esc)"));
    connect(m_close, &QPushButton::clicked, this, &SettingsPanel::closeRequested);
    top->addWidget(m_tabs, 1);
    top->addWidget(m_close);
    v->addLayout(top);

    m_stack = new QStackedWidget(this);
    for (int p = 0; p < PageCount; ++p) {
        auto *area = new QScrollArea(m_stack);
        area->setWidget(buildPage(Page(p)));
        area->setWidgetResizable(true);
        area->setFrameShape(QFrame::NoFrame);
        area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        area->setFocusPolicy(Qt::NoFocus);
        m_areas[p] = area;
        m_stack->addWidget(area);
    }
    v->addWidget(m_stack, 1);

    // Keep the focused control in view while tabbing through a page.
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        QScrollArea *a = m_areas[m_page];
        if (now && a->widget()->isAncestorOf(now)) a->ensureWidgetVisible(now, 8, 24);
    });
    m_tabs->setCurrent(m_page);
}

QString SettingsPanel::pageKey(Page p)
{
    switch (p) {
    case PicturePage: return QStringLiteral("picture");
    case AiPage: return QStringLiteral("ai");
    case MovementPage: return QStringLiteral("movement");
    case DevicePage: return QStringLiteral("device");
    case PageCount: break;
    }
    return {};
}

std::optional<SettingsPanel::Page> SettingsPanel::pageFromKey(const QString &key)
{
    for (int p = 0; p < PageCount; ++p)
        if (pageKey(Page(p)) == key) return Page(p);
    return std::nullopt;
}

SettingsPanel::Page SettingsPanel::pageOf(Control c) const
{
    return m_pageOf.value(int(c), PicturePage);
}

Card *SettingsPanel::addSection(QWidget *page, Page p, const Section &s)
{
    auto *card = new Card(s.title, page);
    if (s.stored) card->setNote(storedNote());
    for (Control c : s.controls) {
        auto *row = new ControlRow(m_client, c, card);
        card->body()->addWidget(row);
        m_rows.insert(int(c), row);
        if (s.stored) {
            // Kept by the camera: a change can be put back, like a preset.
            connect(row, &ControlRow::requested, this, [this](Control k, std::optional<int> before, int value) {
                const QString text = QStringLiteral("%1: %2, in the camera.")
                                         .arg(controlSpec(k).label, formatControlValue(k, value));
                CameraClient *c = m_client;
                emit undoable(text, before && *before != value
                                        ? std::function<void()>([c, k, b = *before]() { c->setControl(k, b); })
                                        : std::function<void()>());
            });
        }
        m_sectionOf.insert(int(c), card);
        m_pageOf.insert(int(c), p);
        m_order[p] << row->focusOrder();
    }
    page->layout()->addWidget(card);
    m_cards[p] << card;
    return card;
}

QWidget *SettingsPanel::buildPage(Page p)
{
    using C = Control;
    auto *page = new QWidget;
    auto *v = new QVBoxLayout(page);
    v->setContentsMargins(0, 0, 4, 0);
    v->setSpacing(12);

    QList<Section> sections;
    ControlGroup group = ControlGroup::Image;
    switch (p) {
    case PicturePage:
        group = ControlGroup::Image;
        sections = {
            {QStringLiteral("Exposure"), false,
             {C::ExposureCompensation, C::ExposureMode, C::ExposureTime, C::Gain, C::Hdr, C::FaceExposure,
              C::LowLightFrameRate, C::AntiFlicker}},
            {QStringLiteral("White balance"), false, {C::WhiteBalanceAuto, C::WhiteBalanceTemperature}},
            {QStringLiteral("Focus"), false, {C::FocusAuto, C::FocusPosition, C::FaceFocus}},
            {QStringLiteral("Colour and detail"), false, {C::Brightness, C::Contrast, C::Saturation, C::Hue, C::Sharpness}},
            {QStringLiteral("Picture sent to apps"), false, {C::MirrorImage}},
        };
        break;
    case AiPage:
        group = ControlGroup::Ai;
        sections = {
            {QStringLiteral("Tracking"), false, {C::TrackingSpeed, C::HandSide}},
            {QStringLiteral("Gestures"), false,
             {C::GestureSelect, C::GestureZoom, C::GestureDynamicZoom, C::GestureDynamicZoomMirror, C::GestureZoomFactor}},
            {QStringLiteral("Tracking zone"), false,
             {C::ZoneTracking, C::ZoneAutoSelect, C::ZoneYawMin, C::ZoneYawMax, C::ZonePitchMin, C::ZonePitchMax}},
            {QStringLiteral("Voice commands"), true,
             {C::VoiceLanguage, C::VoiceHiTiny, C::VoiceSleep, C::VoiceTrack, C::VoiceUnlock, C::VoiceZoomIn,
              C::VoiceZoomOut, C::VoicePreset, C::VoiceZoomFactor}},
        };
        break;
    case MovementPage: {
        group = ControlGroup::Gimbal;
        auto *move = new Card(QStringLiteral("Move"), page);
        m_pad = new JogPad(m_jogger, move);
        move->body()->addWidget(m_pad);
        move->body()->addWidget(hintLabel(QStringLiteral("Hold on the pad to move; further from the centre is faster. "
                                                          "Letting go stops the camera. Held arrow keys and the arrow "
                                                          "buttons under Aim do the same. Turns tracking off."),
                                          move));
        auto *rev = new ControlRow(m_client, C::YawReverse, move);
        move->body()->addWidget(rev);
        m_rows.insert(int(C::YawReverse), rev);
        m_sectionOf.insert(int(C::YawReverse), move);
        m_pageOf.insert(int(C::YawReverse), p);
        connect(m_jogger, &Jogger::movingChanged, move, [move](bool moving) {
            move->setNote(moving ? QStringLiteral("Moving…") : QString(), moving ? Card::Note::Pending : Card::Note::Plain);
        });
        v->addWidget(move);
        m_cards[p] << move;
        m_order[p] << m_pad << rev->focusOrder();

        m_presets = new CameraPresetsCard(m_client, page);
        connect(m_presets, &CameraPresetsCard::message, this, &SettingsPanel::message);
        connect(m_presets, &CameraPresetsCard::undoable, this, &SettingsPanel::undoable);
        v->addWidget(m_presets);
        m_cards[p] << m_presets;
        m_order[p] << m_presets->focusOrder();

        m_start = new StartPositionCard(m_client, page);
        connect(m_start, &StartPositionCard::message, this, &SettingsPanel::message);
        connect(m_start, &StartPositionCard::undoable, this, &SettingsPanel::undoable);
        v->addWidget(m_start);
        m_cards[p] << m_start;
        m_order[p] << m_start->focusOrder();
        break;
    }
    case DevicePage:
        group = ControlGroup::Device;
        v->addWidget(hintLabel(QStringLiteral("These settings are kept by the camera itself: they stay after "
                                              "unplugging and apply with any computer or app."),
                               page));
        sections = {
            {QStringLiteral("Power and sleep"), true, {C::BootMode, C::AutoSleep, C::SleepBackground, C::SleepBackgroundMirror}},
            {QStringLiteral("Microphone"), true, {C::SleepMicrophone, C::AudioAutoGain, C::NoiseCancellation}},
            {QStringLiteral("Reported by the camera"), false, {C::LedLevel, C::Orientation, C::FrameRate}},
        };
        break;
    case PageCount: break;
    }
    for (const Section &s : sections) addSection(page, p, s);

    // Settings of this page's group that no section names: a new table row
    // appears here without any UI change.
    Section more{QStringLiteral("More"), false, {}};
    for (Control c : controlsInGroup(group))
        if (!m_rows.contains(int(c))) more.controls << c;
    if (!more.controls.isEmpty()) addSection(page, p, more);

    if (p == DevicePage) {
        auto *info = new Card(QStringLiteral("This camera"), page);
        auto *grid = new QGridLayout;
        grid->setHorizontalSpacing(14);
        grid->setVerticalSpacing(4);
        const QString names[4] = {QStringLiteral("Model"), QStringLiteral("Firmware"), QStringLiteral("Serial number"),
                                  QStringLiteral("Name")};
        for (int i = 0; i < 4; ++i) {
            auto *k = new QLabel(names[i], info);
            k->setProperty("role", "hint");
            m_info[i] = new QLabel(info);
            m_info[i]->setTextInteractionFlags(Qt::TextSelectableByMouse);
            m_info[i]->setWordWrap(true);
            m_info[i]->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            grid->addWidget(k, i, 0, Qt::AlignTop);
            grid->addWidget(m_info[i], i, 1);
        }
        grid->setColumnStretch(1, 1);
        info->body()->addLayout(grid);
        v->addWidget(info);
        m_cards[p] << info;
    }
    v->addStretch(1);
    return page;
}

QList<QWidget *> SettingsPanel::pageFocusOrder(Page p) const
{
    return m_order[p];
}

QList<QWidget *> SettingsPanel::focusOrder() const
{
    QList<QWidget *> out;
    for (int p = 0; p < PageCount; ++p) out << m_tabs->button(p);
    out << m_close;
    for (int p = 0; p < PageCount; ++p) out << m_order[p];
    return out;
}

void SettingsPanel::setPage(Page p)
{
    if (p < 0 || p >= PageCount) return;
    m_tabs->setCurrent(p);
    if (p == m_page && m_stack->currentIndex() == p) return;
    m_page = p;
    m_stack->setCurrentIndex(p);
    refresh();
    emit pageChanged(p);
}

void SettingsPanel::refreshDeviceInfo()
{
    const CameraState &d = m_client->deviceState();
    const QString dash = QStringLiteral("—");
    const QString values[4] = {d.connected ? d.info.model : QStringLiteral("No camera connected"),
                               d.connected ? d.info.firmware : dash, d.connected ? d.info.serial : dash,
                               d.connected && !d.info.name.isEmpty() ? d.info.name : dash};
    for (int i = 0; i < 4; ++i)
        if (m_info[i]->text() != values[i]) m_info[i]->setText(values[i]);
}

void SettingsPanel::refresh()
{
    if (!isVisible()) return;
    for (ControlRow *r : std::as_const(m_rows))
        if (m_pageOf.value(int(r->control())) == m_page) r->refresh();
    if (m_page == MovementPage) {
        m_presets->refresh();
        m_start->refresh();
        m_pad->setEnabled(m_client->canControl());
    }
    if (m_page == DevicePage) refreshDeviceInfo();
}

void SettingsPanel::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    refresh();
}
