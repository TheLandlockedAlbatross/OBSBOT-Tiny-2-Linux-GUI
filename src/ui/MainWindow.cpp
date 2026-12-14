#include "MainWindow.h"

#include "AimPad.h"
#include "Jog.h"
#include "Panels.h"
#include "SegmentedControl.h"
#include "PreviewSource.h"
#include "PreviewWidget.h"
#include "SettingsPanel.h"
#include "Theme.h"

#include <QApplication>
#include <QBoxLayout>
#include <QCheckBox>
#include <QCloseEvent>
#include <QFrame>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSlider>
#include <QShortcut>
#include <QStyle>
#include <algorithm>
#include <vector>

using namespace obsbot;

namespace {
void setProp(QWidget *w, const char *name, const QVariant &v)
{
    if (w->property(name) == v) return;
    w->setProperty(name, v);
    w->style()->unpolish(w);
    w->style()->polish(w);
}

QLabel *pill(QWidget *parent)
{
    auto *l = new QLabel(parent);
    l->setProperty("role", "pill");
    return l;
}

void setPill(QLabel *l, const QString &text, const char *tone)
{
    if (l->text() != text) l->setText(text);
    setProp(l, "tone", QString::fromLatin1(tone));
    l->setVisible(!text.isEmpty());
}

// A status dot: filled red (tracking now) or hollow red (on its way).
enum class Dot { None, Live, Pending };
void setDot(QLabel *l, Dot d)
{
    QString css;
    switch (d) {
    case Dot::Live: css = QStringLiteral("background:%1;border:2px solid %1;").arg(theme::accent().name()); break;
    case Dot::Pending: css = QStringLiteral("background:transparent;border:2px solid %1;").arg(theme::accent().name()); break;
    case Dot::None: break;
    }
    css += QStringLiteral("border-radius:6px;");
    if (l->styleSheet() != css) l->setStyleSheet(css);
    l->setProperty("dot", int(d));
    l->setVisible(d != Dot::None);
}

QString lowerLabel(TrackMode m)
{
    return trackModeLabel(m).toLower();
}
}  // namespace

MainWindow::MainWindow(CameraClient *client, PreviewSource *preview, QSettings *settings, QWidget *parent)
    : QMainWindow(parent), m_client(client), m_source(preview), m_settings(settings),
      m_store(std::make_unique<PresetStore>(settings))
{
    setWindowTitle(QStringLiteral("OBSBOT"));
    setMinimumSize(kMinWidth, kMinHeight);
    resize(1280, 840);
    buildUi();
    buildShortcuts();

    m_messageTimer.setSingleShot(true);
    connect(&m_messageTimer, &QTimer::timeout, this, [this]() {
        m_onMessageAction = nullptr;
        m_messageAction->hide();
        setMessageText(QString(), false);
    });

    connect(m_client, &CameraClient::stateChanged, this, &MainWindow::refresh);
    connect(m_client, &CameraClient::respondingChanged, this, &MainWindow::refresh);
    connect(m_client, &CameraClient::message, this, [this](const QString &t, bool e) { showMessage(t, e); });
    connect(m_client, &CameraClient::connectionChanged, this, [this](bool on) {
        if (on) {
            showMessage(QStringLiteral("Camera connected."), false);
        } else {
            // An undo of a camera change belongs to that camera; the next one
            // plugged in may be another.
            if (m_undoInCamera) m_undo = nullptr;
            showMessage(QStringLiteral("Camera disconnected. Plug it back in; it will be found automatically."), true);
        }
    });
    connect(m_presets, &PresetsBar::message, this, [this](const QString &t, bool e) { showMessage(t, e); });
    connect(m_tracking, &TrackingCard::message, this, [this](const QString &t, bool e) { showMessage(t, e); });
    connect(m_presets, &PresetsBar::saved, this, [this](int slot) {
        setUndo(QStringLiteral("Saved position %1.").arg(slot), [this]() { m_presets->undo(); });
    });
    connect(m_settingsPanel, &SettingsPanel::message, this, [this](const QString &t, bool e) { showMessage(t, e); });
    connect(m_settingsPanel, &SettingsPanel::undoable, this, [this](const QString &t, std::function<void()> undo) {
        if (!undo) {
            m_undo = nullptr;
            showMessage(t, false);
            return;
        }
        setUndo(t, [this, undo]() {
            const bool ready = m_client->isConnected() && m_client->isResponding();
            undo();  // when not ready, the client says why nothing was sent
            if (ready) showMessage(QStringLiteral("Undone: put back as it was, in the camera."), false);
        });
        m_undoInCamera = true;
    });
    connect(m_settingsPanel, &SettingsPanel::closeRequested, this, [this]() { setSettingsOpen(false); });
    connect(m_settingsPanel, &SettingsPanel::pageChanged, this, [this](SettingsPanel::Page p) {
        if (m_settings) m_settings->setValue(QStringLiteral("settings/page"), SettingsPanel::pageKey(p));
    });
    // Hold-to-move ends when an arrow key is let go (the shortcuts only see presses).
    qApp->installEventFilter(this);
    connect(m_preview, &PreviewWidget::overlayActionTriggered, this, [this]() {
        const CameraState &d = m_client->deviceState();
        if (d.connected && d.run == RunState::Asleep) m_client->setAwake(true);
        else if (!m_previewBtn->isChecked()) setPreviewOn(true);
        else if (m_source) m_source->retry();
    });
    if (m_source) {
        connect(m_source, &PreviewSource::imageReady, m_preview, &PreviewWidget::setImage);
        connect(m_source, &PreviewSource::imageReady, this, [this]() {
            if (!m_preview->overlayTitle().isEmpty()) updateOverlay();  // the first frame
        });
        connect(m_preview, &PreviewWidget::resized, m_source, &PreviewSource::setTargetSize);
        connect(m_source, &PreviewSource::statusChanged, this, [this]() {
            if (m_source->status() != PreviewSource::Status::Live) m_preview->clearFrame();
            updateOverlay();
            updateNotice();
        });
        connect(m_source, &PreviewSource::holdsVideoChanged, this, &MainWindow::updateOverlay);
        connect(m_source, &PreviewSource::videoBusyChanged, this, &MainWindow::updateOverlay);
    }

    if (m_settings) {
        restoreGeometry(m_settings->value(QStringLiteral("window/geometry")).toByteArray());
        m_client->setPreferredFraming(
            TrackMode(m_settings->value(QStringLiteral("tracking/preferred"), int(TrackMode::FullBody)).toInt()));
        m_presets->setSettings(m_settings);
        if (const auto page = SettingsPanel::pageFromKey(m_settings->value(QStringLiteral("settings/page")).toString()))
            m_settingsPanel->setPage(*page);
    }
    setMirrored(m_settings ? m_settings->value(QStringLiteral("preview/mirror"), true).toBool() : true);
    setPreviewOn(m_settings ? m_settings->value(QStringLiteral("preview/on"), true).toBool() : true);
    applyLayout(true);
    refresh();
}

MainWindow::~MainWindow()
{
    qApp->removeEventFilter(m_presets);
    qApp->removeEventFilter(this);
}

// ---- construction ----------------------------------------------------------

void MainWindow::buildUi()
{
    m_root = new QWidget(this);
    m_root->setObjectName(QStringLiteral("Root"));
    auto *rootLayout = new QVBoxLayout(m_root);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    // Header: what camera, its state at a glance, the view toggles, and sleep.
    m_header = new QWidget(m_root);
    m_header->setObjectName(QStringLiteral("Header"));
    auto *h = new QHBoxLayout(m_header);
    h->setContentsMargins(16, 10, 12, 10);
    h->setSpacing(8);
    m_model = new QLabel(QStringLiteral("OBSBOT"), m_header);
    m_model->setObjectName(QStringLiteral("Model"));
    m_firmware = new QLabel(m_header);
    m_firmware->setObjectName(QStringLiteral("Firmware"));
    m_pillConn = pill(m_header);
    m_pillRun = pill(m_header);
    m_dotTrack = new QLabel(m_header);
    m_dotTrack->setFixedSize(12, 12);
    m_pillTrack = pill(m_header);
    h->addWidget(m_model);
    h->addWidget(m_firmware);
    h->addSpacing(10);
    h->addWidget(m_pillConn);
    h->addWidget(m_pillRun);
    h->addSpacing(4);
    h->addWidget(m_dotTrack);
    h->addWidget(m_pillTrack);
    h->addStretch(1);

    m_settingsBtn = new QPushButton(QStringLiteral("Settings"), m_header);
    m_settingsBtn->setCheckable(true);
    m_settingsBtn->setProperty("role", "toggle");
    m_settingsBtn->setFocusPolicy(Qt::StrongFocus);
    m_settingsBtn->setToolTip(QStringLiteral("Picture, AI, movement and the camera's stored settings, beside the "
                                             "picture (Ctrl+,). Esc goes back."));
    connect(m_settingsBtn, &QPushButton::clicked, this, [this](bool on) { setSettingsOpen(on); });
    m_previewBtn = new QPushButton(QStringLiteral("Preview on"), m_header);
    m_previewBtn->setCheckable(true);
    m_previewBtn->setProperty("role", "toggle");
    m_previewBtn->setFocusPolicy(Qt::StrongFocus);
    connect(m_previewBtn, &QPushButton::clicked, this, [this](bool on) { setPreviewOn(on); });
    m_mirrorBtn = new QPushButton(QStringLiteral("Mirror on"), m_header);
    m_mirrorBtn->setCheckable(true);
    m_mirrorBtn->setProperty("role", "toggle");
    m_mirrorBtn->setFocusPolicy(Qt::StrongFocus);
    m_mirrorBtn->setToolTip(QStringLiteral("Mirror the preview like a mirror (M). Only affects this window."));
    connect(m_mirrorBtn, &QPushButton::clicked, this, [this](bool on) { setMirrored(on); });
    auto *sep = new QFrame(m_header);
    sep->setFrameShape(QFrame::VLine);
    sep->setFixedWidth(1);
    sep->setStyleSheet(QStringLiteral("background:%1;border:0;").arg(theme::border().name()));
    m_power = new QPushButton(QStringLiteral("Sleep camera"), m_header);
    m_power->setProperty("role", "power");
    m_power->setFocusPolicy(Qt::StrongFocus);
    connect(m_power, &QPushButton::clicked, this, [this]() { m_client->toggleAwake(); });
    h->addWidget(m_settingsBtn);
    h->addWidget(m_previewBtn);
    h->addWidget(m_mirrorBtn);
    h->addSpacing(10);
    h->addWidget(sep);
    h->addSpacing(10);
    h->addWidget(m_power);
    rootLayout->addWidget(m_header);
    // A standing warning (two cameras) that no passing message may hide.
    m_noticeBar = new QLabel(m_root);
    m_noticeBar->setObjectName(QStringLiteral("Notice"));
    m_noticeBar->setProperty("role", "hint");
    m_noticeBar->setProperty("error", true);
    m_noticeBar->setWordWrap(true);
    m_noticeBar->setContentsMargins(16, 6, 16, 6);
    m_noticeBar->hide();
    rootLayout->addWidget(m_noticeBar);

    // Body: preview plus the control cards.
    m_bodyWidget = new QWidget(m_root);
    m_body = new QBoxLayout(QBoxLayout::LeftToRight, m_bodyWidget);
    m_body->setContentsMargins(12, 12, 12, 12);
    m_body->setSpacing(12);

    m_previewBox = new QWidget(m_bodyWidget);
    auto *pcol = new QVBoxLayout(m_previewBox);
    pcol->setContentsMargins(0, 0, 0, 0);
    pcol->setSpacing(10);
    m_preview = new PreviewWidget(m_previewBox);
    pcol->addWidget(m_preview, 1);
    m_presets = new PresetsBar(m_client, m_store.get(), m_previewBox);
    pcol->addWidget(m_presets);

    m_panel = new QWidget;
    m_grid = new QGridLayout(m_panel);
    m_grid->setContentsMargins(0, 0, 4, 0);
    m_grid->setSpacing(12);
    m_tracking = new TrackingCard(m_client, m_panel);
    m_aim = new AimCard(m_client, m_panel);
    m_zoom = new ZoomCard(m_client, m_panel);

    m_scroll = new QScrollArea(m_bodyWidget);
    m_scroll->setWidget(m_panel);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setFocusPolicy(Qt::NoFocus);

    m_settingsPanel = new SettingsPanel(m_client, m_aim->jogger(), m_bodyWidget);
    m_settingsPanel->hide();

    m_body->addWidget(m_previewBox, 1);
    m_body->addWidget(m_scroll, 0);
    m_body->addWidget(m_settingsPanel, 0);
    rootLayout->addWidget(m_bodyWidget, 1);

    // Footer: plain-words messages (one line; the tooltip has all of it).
    m_footer = new QWidget(m_root);
    m_footer->setObjectName(QStringLiteral("Footer"));
    auto *f = new QHBoxLayout(m_footer);
    f->setContentsMargins(16, 6, 10, 6);
    m_message = new QLabel(m_footer);
    m_message->setObjectName(QStringLiteral("Message"));
    m_message->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_message->setMinimumHeight(24);
    m_messageAction = new QPushButton(m_footer);
    m_messageAction->setProperty("role", "toggle");
    m_messageAction->setFocusPolicy(Qt::StrongFocus);
    m_messageAction->hide();
    connect(m_messageAction, &QPushButton::clicked, this, [this]() {
        auto fn = m_onMessageAction;
        m_onMessageAction = nullptr;
        m_messageAction->hide();
        if (fn) fn();
    });
    m_helpBtn = new QPushButton(QStringLiteral("Shortcuts  ?"), m_footer);
    m_helpBtn->setProperty("role", "ghost");
    m_helpBtn->setFocusPolicy(Qt::StrongFocus);
    connect(m_helpBtn, &QPushButton::clicked, this, &MainWindow::toggleHelp);
    f->addWidget(m_message, 1);
    f->addWidget(m_messageAction);
    f->addWidget(m_helpBtn);
    rootLayout->addWidget(m_footer);

    setCentralWidget(m_root);

    // The shortcut sheet floats over the whole window, outside every layout.
    m_help = qobject_cast<QFrame *>(buildHelp());
    m_help->setParent(m_root);
    m_help->hide();

    // Tab order: the cards in reading order, then positions, the picture's
    // own button, the header and the footer. A segmented control is one tab
    // stop; the arrow keys move between its options.
    // (Qt gives the tab stop to whichever option last had focus, so all of
    // them sit together in the chain.)
    // The settings panel, when open, stands where the cards are: first.
    QList<QWidget *> order = m_settingsPanel->focusOrder();
    order << m_tracking->toggle();
    for (TrackMode m : {TrackMode::FullBody, TrackMode::UpperBody, TrackMode::CloseUp, TrackMode::Group})
        order << m_tracking->framing()->button(int(m));
    order << m_tracking->more();
    for (int i = 0; i < 4; ++i) order << m_aim->arrowButton(i);
    order << m_aim->recentreButton() << m_zoom->minusButton() << m_zoom->slider() << m_zoom->plusButton()
          << m_zoom->autoZoom();
    for (Fov f : {Fov::Wide86, Fov::Medium78, Fov::Narrow65}) order << m_zoom->fov()->button(int(f));
    for (int s = 1; s <= PresetStore::kSlots; ++s) order << m_presets->slotButton(s);
    order << m_presets->saveModeButton() << m_preview->overlayButton() << m_settingsBtn << m_previewBtn << m_mirrorBtn << m_power
          << m_messageAction << m_helpBtn;
    for (int i = 1; i < order.size(); ++i) QWidget::setTabOrder(order[i - 1], order[i]);
    // Start with no control focused (no ring on a random button); the window
    // shortcuts work and Tab starts at the tracking switch.
    setFocusPolicy(Qt::StrongFocus);
    setFocus(Qt::OtherFocusReason);
}

QWidget *MainWindow::buildHelp()
{
    auto *frame = new QFrame;
    frame->setObjectName(QStringLiteral("Help"));
    auto *g = new QGridLayout(frame);
    g->setContentsMargins(22, 18, 22, 18);
    g->setHorizontalSpacing(14);
    g->setVerticalSpacing(7);
    auto *title = new QLabel(QStringLiteral("KEYBOARD SHORTCUTS"), frame);
    title->setProperty("role", "cardTitle");
    g->addWidget(title, 0, 0, 1, 4);
    const std::pair<const char *, const char *> rows[] = {
        {"T", "Tracking on / off"},        {"F", "Next framing"},
        {"← → ↑ ↓", "Aim; hold to keep moving"},  {"C  Home", "Recentre"},
        {"+  −", "Zoom in / out"},          {"0", "Zoom 1×"},
        {"A", "Auto-zoom on / off"},       {"V", "Next field of view"},
        {"1 – 4", "Go to position"},        {"Ctrl+1 – 4", "Save position"},
        {"Ctrl+Z", "Undo a save or change"}, {"Shift+arrows", "Bigger steps, faster"},
        {"Ctrl+,", "Settings"},            {"Shift+S", "Sleep / wake"},
        {"S", "Wake"},                     {"P", "Preview on / off"},
        {"M", "Mirror preview"},           {"Tab", "Move between controls"},
        {"?  F1", "This sheet"},           {"Esc", "Close sheet or settings, cancel"},
    };
    int i = 0;
    for (const auto &[key, what] : rows) {
        const int r = 1 + i / 2, c = (i % 2) * 2;
        auto *k = new QLabel(QString::fromUtf8(key), frame);
        k->setProperty("role", "key");
        auto *w = new QLabel(QString::fromUtf8(what), frame);
        g->addWidget(k, r, c, Qt::AlignRight);
        g->addWidget(w, r, c + 1);
        ++i;
    }
    return frame;
}

void MainWindow::buildShortcuts()
{
    auto add = [this](const QList<QKeySequence> &keys, auto fn, bool repeat = true) {
        for (const QKeySequence &k : keys) {
            auto *s = new QShortcut(k, this);
            s->setAutoRepeat(repeat);
            s->setContext(Qt::WindowShortcut);
            connect(s, &QShortcut::activated, this, fn);
        }
    };
    add({QKeySequence(Qt::Key_T)}, [this]() { m_client->toggleTracking(); }, false);
    add({QKeySequence(Qt::Key_F)}, [this]() { m_tracking->nextFraming(); }, false);
    // Arrows: a tap nudges, a hold keeps the camera moving until the key is
    // let go (see eventFilter). Repeats of a held key are ignored.
    struct Arrow {
        Qt::Key key;
        int dx, dy;
    };
    for (const Arrow a : {Arrow{Qt::Key_Left, -1, 0}, Arrow{Qt::Key_Right, 1, 0}, Arrow{Qt::Key_Up, 0, 1},
                          Arrow{Qt::Key_Down, 0, -1}}) {
        add({QKeySequence(a.key)}, [this, a]() { m_aim->jogger()->press(a.key, a.dx, a.dy, false); }, false);
        add({QKeySequence(Qt::SHIFT | a.key)}, [this, a]() { m_aim->jogger()->press(a.key, a.dx, a.dy, true); }, false);
    }
    add({QKeySequence(Qt::Key_C), QKeySequence(Qt::Key_Home)}, [this]() { m_client->recentre(); }, false);
    add({QKeySequence(Qt::Key_Plus), QKeySequence(Qt::Key_Equal), QKeySequence(Qt::KeypadModifier | Qt::Key_Plus)},
        [this]() { m_client->stepZoom(0.1); });
    add({QKeySequence(Qt::Key_Minus), QKeySequence(Qt::Key_Underscore), QKeySequence(Qt::KeypadModifier | Qt::Key_Minus)},
        [this]() { m_client->stepZoom(-0.1); });
    add({QKeySequence(Qt::Key_0), QKeySequence(Qt::KeypadModifier | Qt::Key_0)}, [this]() { m_client->setZoom(1.0); }, false);
    add({QKeySequence(Qt::Key_A)}, [this]() {
        const auto cur = m_client->state().autoZoom;
        m_client->setAutoZoom(!(cur.has_value() && *cur));
    }, false);
    add({QKeySequence(Qt::Key_V)}, [this]() { m_client->cycleFov(); }, false);
    add({QKeySequence(Qt::Key_S)}, [this]() { sleepKey(false); }, false);
    add({QKeySequence(Qt::SHIFT | Qt::Key_S)}, [this]() { sleepKey(true); }, false);
    add({QKeySequence(Qt::Key_P)}, [this]() { setPreviewOn(!m_previewBtn->isChecked()); }, false);
    add({QKeySequence(Qt::Key_M)}, [this]() { setMirrored(!m_preview->isMirrored()); }, false);
    add({QKeySequence(Qt::Key_Question), QKeySequence(Qt::SHIFT | Qt::Key_Question), QKeySequence(Qt::Key_F1)},
        [this]() { toggleHelp(); }, false);
    add({QKeySequence(Qt::Key_Escape)}, [this]() {
        if (m_help->isVisible()) {
            m_help->hide();
        } else if (m_presets->isArmed()) {
            m_presets->arm(false);
            showMessage(QStringLiteral("Save cancelled."), false);
        } else if (m_settingsOpen) {
            setSettingsOpen(false);
        }
    }, false);
    add({QKeySequence(QKeySequence::Undo)}, [this]() {
        if (!undoLast()) showMessage(QStringLiteral("Nothing to undo."), false);
    }, false);
    add({QKeySequence(Qt::CTRL | Qt::Key_Comma)}, [this]() {
        setSettingsOpen(!m_settingsOpen);
        if (m_settingsOpen) m_settingsPanel->tabs()->button(m_settingsPanel->page())->setFocus(Qt::ShortcutFocusReason);
    }, false);
    for (int slot = 1; slot <= PresetStore::kSlots; ++slot) {
        const auto key = Qt::Key(Qt::Key_0 + slot);
        add({QKeySequence(key), QKeySequence(Qt::KeypadModifier | key)}, [this, slot]() { m_presets->recall(slot); }, false);
        add({QKeySequence(Qt::CTRL | key)}, [this, slot]() { m_presets->save(slot); }, false);
    }
}

// ---- behaviour -------------------------------------------------------------

void MainWindow::sleepKey(bool shift)
{
    const CameraState &s = m_client->state();
    const bool asleep = s.connected && s.run == RunState::Asleep;
    if (shift || asleep || !s.connected) {
        m_client->toggleAwake();  // also explains when there is no camera
        return;
    }
    // A bare S never blanks the camera mid-call.
    showMessage(QStringLiteral("Press Shift+S to put the camera to sleep."), false);
}

void MainWindow::setMessageText(const QString &text, bool error)
{
    m_messageFull = text;
    m_messageError = error;
    QString shown = text;
    bool err = error;
    const QString full = err && !shown.isEmpty() ? QStringLiteral("!  ") + shown : shown;
    const int w = std::max(80, m_message->width());
    const QString elided = m_message->fontMetrics().elidedText(full, Qt::ElideRight, w);
    if (m_message->text() != elided) m_message->setText(elided);
    m_message->setToolTip(shown);
    setProp(m_message, "error", err && !shown.isEmpty());
}

void MainWindow::showMessage(const QString &text, bool error)
{
    showMessage(text, error, QString(), nullptr);
}

void MainWindow::showMessage(const QString &text, bool error, const QString &action, std::function<void()> onAction)
{
    m_onMessageAction = std::move(onAction);
    m_messageAction->setText(action);
    m_messageAction->setVisible(!action.isEmpty() && m_onMessageAction);
    setMessageText(text, error);
    m_messageTimer.start(!action.isEmpty() ? 12000 : error ? 12000 : 6000);
}

void MainWindow::setPreviewOn(bool on)
{
    m_previewBtn->setChecked(on);
    m_previewBtn->setText(on ? QStringLiteral("Preview on") : QStringLiteral("Preview off"));
    m_previewBtn->setToolTip(on ? QStringLiteral("The preview is using the camera's video. Turn it off (P) so a call "
                                                 "or recording app can have it.")
                                : QStringLiteral("Show the picture (P). Other apps can use the video while it is off."));
    if (m_source) m_source->setActive(on);
    if (!on) m_preview->clearFrame();
    if (m_settings) m_settings->setValue(QStringLiteral("preview/on"), on);
    updateOverlay();
}

void MainWindow::setMirrored(bool on)
{
    m_mirrorBtn->setChecked(on);
    m_mirrorBtn->setText(on ? QStringLiteral("Mirror on") : QStringLiteral("Mirror off"));
    m_preview->setMirrored(on);
    // Keep "drag right" meaning "turn toward what is on the right of the picture".
    m_aim->setYawSign(on ? -kYawSignUnmirrored : kYawSignUnmirrored);
    if (m_settings) m_settings->setValue(QStringLiteral("preview/mirror"), on);
}

void MainWindow::setSettingsOpen(bool open)
{
    m_settingsBtn->setChecked(open);
    if (open == m_settingsOpen) return;
    m_settingsOpen = open;
    const bool focusInside = m_settingsPanel->isAncestorOf(QApplication::focusWidget());
    m_scroll->setVisible(!open);
    m_settingsPanel->setVisible(open);
    if (!open) m_presets->show();
    applyLayout(true);
    if (!open && focusInside) m_settingsBtn->setFocus(Qt::OtherFocusReason);
    m_settingsBtn->setToolTip(open ? QStringLiteral("Back to the main controls (Esc or Ctrl+,)")
                                   : QStringLiteral("Picture, AI, movement and the camera's stored settings, beside the "
                                                    "picture (Ctrl+,). Esc goes back."));
}

void MainWindow::setUndo(const QString &text, std::function<void()> undo)
{
    m_undo = std::move(undo);
    m_undoInCamera = false;
    showMessage(text, false, QStringLiteral("Undo"), [this]() { undoLast(); });
}

bool MainWindow::undoLast()
{
    auto fn = std::move(m_undo);
    m_undo = nullptr;
    m_messageAction->hide();
    if (!fn) return false;
    fn();
    return true;
}

void MainWindow::toggleHelp()
{
    m_help->setVisible(!m_help->isVisible());
    if (m_help->isVisible()) {
        placeHelp();
        m_help->raise();
    }
}

void MainWindow::placeHelp()
{
    const QSize s = m_help->sizeHint().boundedTo(m_root->size() - QSize(16, 16));
    m_help->setGeometry(QRect(QPoint((m_root->width() - s.width()) / 2, (m_root->height() - s.height()) / 2), s));
}

bool MainWindow::helpVisible() const
{
    return m_help->isVisible();
}

void MainWindow::refresh()
{
    updateHeader();
    m_tracking->refresh();
    m_aim->refresh();
    m_zoom->refresh();
    m_presets->refresh();
    if (m_settingsOpen) m_settingsPanel->refresh();
    updateOverlay();
    updateNotice();
    updateTitle();
}

void MainWindow::updateHeader()
{
    const CameraState &d = m_client->deviceState();
    const auto phase = m_client->trackingPhase();
    const bool live = m_tracking->confirmedTracking();
    const bool responding = m_client->isResponding() && !d.unresponsive;
    const int w = width();

    const QString model = d.connected || d.unresponsive ? d.info.model : QStringLiteral("OBSBOT");
    if (m_model->text() != model) m_model->setText(model);
    const QString fw = d.connected && w >= 1100 ? QStringLiteral("firmware %1").arg(d.info.firmware) : QString();
    if (m_firmware->text() != fw) m_firmware->setText(fw);
    m_firmware->setVisible(!fw.isEmpty());
    m_model->setVisible(w >= 860);

    if (!responding) setPill(m_pillConn, QStringLiteral("Not responding"), "bad");
    else if (d.connected) setPill(m_pillConn, w >= 760 ? QStringLiteral("Connected") : QString(), "ok");
    else if (m_client->isSearching()) setPill(m_pillConn, QStringLiteral("Looking for camera…"), "");
    else setPill(m_pillConn, QStringLiteral("Not connected"), "bad");

    if (!d.connected) setPill(m_pillRun, {}, "");
    else if (d.run == RunState::Asleep) setPill(m_pillRun, QStringLiteral("Asleep"), "ok");
    else if (d.run == RunState::Awake) setPill(m_pillRun, w >= 760 ? QStringLiteral("Awake") : QString(), "ok");
    else setPill(m_pillRun, runStateLabel(d.run), "");

    const bool compact = w < 700;
    const TrackMode want = m_client->requestedState().mode;
    if (!d.connected || d.mode == TrackMode::Unknown || !responding) {
        setPill(m_pillTrack, {}, "");
        setDot(m_dotTrack, Dot::None);
    } else if (d.run == RunState::Asleep) {
        // An asleep camera is not tracking, whatever mode it will resume.
        setPill(m_pillTrack, isTracking(d.mode) ? QStringLiteral("%1 (paused)").arg(trackModeLabel(d.mode)) : QString(), "");
        setDot(m_dotTrack, Dot::None);
    } else if (phase == CameraClient::TrackingPhase::Starting) {
        setPill(m_pillTrack, compact ? QStringLiteral("Starting…") : QStringLiteral("Starting %1…").arg(lowerLabel(want)), "");
        setDot(m_dotTrack, Dot::Pending);
    } else if (phase == CameraClient::TrackingPhase::Stopping) {
        setPill(m_pillTrack, QStringLiteral("Stopping…"), "");
        setDot(m_dotTrack, Dot::Pending);
    } else if (live) {
        setPill(m_pillTrack,
                compact ? trackModeLabel(d.mode) : QStringLiteral("Tracking · %1").arg(trackModeLabel(d.mode)), "on");
        setDot(m_dotTrack, Dot::Live);
    } else if (d.mode == TrackMode::Switching) {
        setPill(m_pillTrack, QStringLiteral("Switching…"), "");
        setDot(m_dotTrack, Dot::Pending);
    } else {
        setPill(m_pillTrack, QStringLiteral("Manual"), "ok");
        setDot(m_dotTrack, Dot::None);
    }

    const bool asleep = d.connected && d.run == RunState::Asleep;
    m_power->setEnabled(d.connected);
    const QString pw = asleep ? QStringLiteral("Wake") : (compact ? QStringLiteral("Sleep") : QStringLiteral("Sleep camera"));
    if (m_power->text() != pw) m_power->setText(pw);
    m_power->setToolTip(asleep ? QStringLiteral("Wake the camera (S)")
                               : QStringLiteral("Put the camera to sleep: its picture goes dark (Shift+S)"));
    setProp(m_power, "asleep", asleep);
}

void MainWindow::updateTitle()
{
    const CameraState &d = m_client->deviceState();
    QString state;
    if (!m_client->isResponding() || d.unresponsive) state = QStringLiteral("Not responding");
    else if (!d.connected) state = m_client->isSearching() ? QStringLiteral("Looking for camera") : QStringLiteral("Not connected");
    else if (d.run == RunState::Asleep) state = QStringLiteral("Asleep");
    else if (m_client->trackingPhase() == CameraClient::TrackingPhase::Starting) state = QStringLiteral("Starting tracking");
    else if (m_tracking->confirmedTracking()) state = QStringLiteral("Tracking: %1").arg(trackModeLabel(d.mode));
    else state = QStringLiteral("Manual");
    const QString t = QStringLiteral("OBSBOT · %1").arg(state);
    if (windowTitle() != t) setWindowTitle(t);
}

void MainWindow::updateNotice()
{
    QString n;
    if (m_source && m_source->matchingDevices() > 1)
        n = QStringLiteral("%1 OBSBOT cameras are plugged in: the picture may come from a different one than the "
                           "controls. Unplug the others.")
                .arg(m_source->matchingDevices());
    if (n == m_notice) return;
    m_notice = n;
    m_noticeBar->setText(n.isEmpty() ? n : QStringLiteral("!  ") + n);
    m_noticeBar->setVisible(!n.isEmpty());
    applyLayout(true);
}

void MainWindow::updateOverlay()
{
    const CameraState &d = m_client->deviceState();
    QString title, detail, action;
    bool problem = false;
    using St = PreviewSource::Status;
    const St st = m_source ? m_source->status() : St::Off;
    const bool previewOn = m_previewBtn->isChecked();

    if (!m_client->isResponding() || d.unresponsive) {
        title = QStringLiteral("The camera is not answering");
        detail = QStringLiteral("It is plugged in but does not respond. Close OBSBOT Center or any other app that "
                                "controls it; if that does not help, unplug the camera and plug it back in.");
        problem = true;
    } else if (!d.connected) {
        if (m_client->isSearching()) {
            title = QStringLiteral("Looking for the camera…");
            detail = QStringLiteral("This takes a few seconds after the app starts or the camera is plugged in.");
        } else {
            title = QStringLiteral("Camera not connected");
            detail = QStringLiteral("Plug the OBSBOT into a USB port; it is found automatically. Already plugged in? "
                                    "Close OBSBOT Center or any other app that controls it, or try another port or cable.");
            problem = true;
        }
    } else if (d.run == RunState::Asleep) {
        title = QStringLiteral("Camera is asleep");
        detail = QStringLiteral("Tracking and aiming wait until it is awake.");
        action = QStringLiteral("Wake (S)");
    } else if (!previewOn) {
        title = QStringLiteral("Preview is off");
        detail = QStringLiteral("Other apps can use the camera's video while it is off. Controls still work.");
        action = QStringLiteral("Show preview (P)");
    } else if (m_source && m_source->videoBusy()) {
        title = QStringLiteral("Another app is using the video");
        detail = QStringLiteral("A call or recording app has the camera's picture. Controls still work. "
                                "Close the picture there, then try again.");
        action = QStringLiteral("Try again");
        problem = true;
    } else if (st == St::Error) {
        title = QStringLiteral("No picture");
        detail = m_source->errorText() + QStringLiteral(" Controls still work.");
        action = QStringLiteral("Try again");
        problem = true;
    } else if (st == St::NoCamera) {
        title = QStringLiteral("No picture");
        detail = QStringLiteral("The camera's video device was not found. Controls still work. If you just plugged "
                                "it in, wait a moment; otherwise try another USB port.");
        action = QStringLiteral("Try again");
        problem = true;
    } else if (st != St::Live || !m_preview->hasFrame()) {
        title = QStringLiteral("Starting the picture…");
    }
    m_preview->setOverlay(title, detail, problem);
    m_preview->setOverlayAction(action);

    // Chips say what the camera confirms, never what was only asked for.
    QString top, bottom, right, rightShort;
    auto dot = PreviewWidget::ChipDot::None;
    if (d.connected && title.isEmpty()) {
        const auto phase = m_client->trackingPhase();
        if (phase == CameraClient::TrackingPhase::Starting) {
            top = QStringLiteral("STARTING %1…").arg(trackModeLabel(m_client->requestedState().mode).toUpper());
            dot = PreviewWidget::ChipDot::Pending;
        } else if (phase == CameraClient::TrackingPhase::Stopping) {
            top = QStringLiteral("STOPPING TRACKING…");
            dot = PreviewWidget::ChipDot::Pending;
        } else if (m_tracking->confirmedTracking()) {
            top = QStringLiteral("TRACKING · %1").arg(trackModeLabel(d.mode).toUpper());
            dot = PreviewWidget::ChipDot::Live;
        } else if (d.mode == TrackMode::Switching) {
            top = QStringLiteral("SWITCHING…");
            dot = PreviewWidget::ChipDot::Pending;
        } else {
            top = QStringLiteral("MANUAL");
        }
        if (d.zoomKnown) bottom = zoomText(d.zoom);
    }
    if (title.isEmpty() && m_source && m_source->holdsVideo()) {
        right = QStringLiteral("This preview has the video · P frees it");
        rightShort = QStringLiteral("Has the video · P");
    }
    m_preview->setChips(top, dot, bottom, right, rightShort);
}

// ---- layout ----------------------------------------------------------------

namespace {
int cardHeight(QWidget *card, int w)
{
    const int h = card->hasHeightForWidth() ? card->heightForWidth(w) : -1;
    return h > 0 ? h : card->sizeHint().height();
}

// Area of a 16:9 picture fitted into w x h; 0 if it would be too small.
double pictureArea(double w, double h, int minHeight)
{
    if (w <= 0 || h <= 0) return 0;
    const double pw = std::min(w, h * 16.0 / 9.0);
    const double ph = pw * 9.0 / 16.0;
    return ph < minHeight || pw < 160 ? 0 : pw * ph;
}
}  // namespace

void MainWindow::placeCards(int columns)
{
    QWidget *cards[] = {m_tracking, m_aim, m_zoom};
    for (QWidget *c : cards) m_grid->removeWidget(c);
    while (m_grid->count() > 0) delete m_grid->takeAt(0);
    for (int i = 0; i < 4; ++i) {
        m_grid->setColumnStretch(i, 0);
        m_grid->setRowStretch(i, 0);
    }
    if (columns == 1) {
        for (int i = 0; i < 3; ++i) m_grid->addWidget(cards[i], i, 0, Qt::AlignTop);
        m_grid->setRowStretch(3, 1);
    } else if (columns == 2) {
        m_grid->addWidget(m_tracking, 0, 0, Qt::AlignTop);
        m_grid->addWidget(m_zoom, 1, 0, Qt::AlignTop);
        m_grid->addWidget(m_aim, 0, 1, 2, 1, Qt::AlignTop);
        m_grid->setRowStretch(2, 1);
    } else {
        for (int i = 0; i < 3; ++i) m_grid->addWidget(cards[i], 0, i, Qt::AlignTop);
        m_grid->setRowStretch(1, 1);
    }
    for (int i = 0; i < columns; ++i) m_grid->setColumnStretch(i, 1);
}

void MainWindow::applyLayout(bool force)
{
    updateHeader();
    if (!force && size() == m_laidOutFor) return;
    m_laidOutFor = size();
    if (m_settingsOpen) {
        layoutWithSettings();
        updateHeader();
        return;
    }
    m_presets->show();

    // Everything is computed from the window size, so this never feeds back.
    const int W = width();
    const int noticeH = m_noticeBar->isVisible() ? m_noticeBar->heightForWidth(width()) : 0;
    const int bodyH = height() - m_header->sizeHint().height() - m_footer->sizeHint().height() - noticeH;
    const int innerW = W - 24, innerH = bodyH - 24;
    const int presetsH = m_presets->sizeHint().height() + 10;
    // A layout only "fits" if the picture keeps a fair share of the height.
    const int minPicture = std::max(kMinPreviewHeight, int(innerH * 0.3));
    constexpr int kGap = 12, kScrollExtra = 12;  // grid's right margin + scroll bar
    auto cardsHeight = [this](int cols, int cw) {
        const int t = cardHeight(m_tracking, cw), a = cardHeight(m_aim, cw), z = cardHeight(m_zoom, cw);
        if (cols == 1) return t + a + z + 2 * kGap;
        if (cols == 2) return std::max(t + kGap + z, a);
        return std::max({t, a, z});
    };

    struct Choice {
        Arrangement arr;
        int cols;
        int panel;  // width (side) or height (below) of the cards area
        double area;
        bool fits;
    };
    std::vector<Choice> choices;
    // No card may be squeezed below what it needs (or it would be clipped).
    int minCardW = 0;
    for (QWidget *c : {static_cast<QWidget *>(m_tracking), static_cast<QWidget *>(m_aim), static_cast<QWidget *>(m_zoom)})
        minCardW = std::max(minCardW, c->minimumSizeHint().width());
    // The picture column must hold the positions bar too.
    const int minPreviewW = std::max(160, m_presets->minimumSizeHint().width());
    // Beside the picture, one to three columns.
    for (int cols : {1, 2, 3}) {
        const int cw = std::max(minCardW, cols == 1 ? 340 : 300);
        const int panelW = cols * cw + (cols - 1) * kGap + kScrollExtra;
        const bool fits = cardsHeight(cols, cw) <= innerH && innerW - kGap - panelW >= minPreviewW;
        const double area = pictureArea(innerW - kGap - panelW, innerH - presetsH, minPicture);
        choices.push_back({cols == 1 ? Arrangement::Side : Arrangement::SideColumns, cols, panelW, area, fits});
    }
    // Under the picture, one to three columns.
    for (int cols = 1; cols <= 3; ++cols) {
        const int cw = (innerW - kScrollExtra - (cols - 1) * kGap) / cols;
        if (cw < minCardW) continue;
        const int ch = cardsHeight(cols, cw);
        const double area = pictureArea(innerW, innerH - presetsH - kGap - ch, minPicture);
        choices.push_back({Arrangement::Below, cols, ch, area, area > 0});
    }
    const Choice *best = nullptr;
    for (const Choice &c : choices)
        if (c.fits && c.area > 0 && (!best || c.area > best->area * 1.02)) best = &c;
    Choice fallback{};
    if (!best) {
        // Nothing fits without scrolling: beside the picture when wide enough,
        // else under it, with the picture keeping a fair share.
        if (W >= kNarrowWidth) {
            fallback = choices[0];
        } else {
            int cols = 1;
            for (int c = 3; c >= 1; --c)
                if (c == 1 || (innerW - kScrollExtra - (c - 1) * kGap) / c >= minCardW) {
                    cols = c;
                    break;
                }
            const int cw = (innerW - kScrollExtra - (cols - 1) * kGap) / cols;
            const int room = innerH - presetsH - kGap;
            const int previewH = std::max(kMinPreviewHeight, int(room * 0.4));
            fallback = {Arrangement::Below, cols, std::min(cardsHeight(cols, cw), std::max(80, room - previewH)), 0, false};
        }
        best = &fallback;
    }

    const bool below = best->arr == Arrangement::Below;
    const bool changed = force || best->arr != m_arrangement || best->cols != m_columns || below != m_narrow;
    m_arrangement = best->arr;
    m_narrow = below;
    m_columns = best->cols;

    m_body->setDirection(below ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    if (below) {
        m_scroll->setMinimumWidth(0);
        m_scroll->setMaximumWidth(QWIDGETSIZE_MAX);
        m_scroll->setFixedHeight(std::max(0, best->panel));
        m_scroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    } else {
        m_scroll->setMinimumHeight(0);
        m_scroll->setMaximumHeight(QWIDGETSIZE_MAX);
        m_scroll->setFixedWidth(best->panel);
        m_scroll->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    }
    m_body->setStretch(0, 1);
    m_body->setStretch(1, 0);
    if (changed) placeCards(m_columns);
    updateHeader();
}

void MainWindow::layoutWithSettings()
{
    // The panel stands where the cards were. Beside the picture when both fit
    // (the picture keeps its positions bar); otherwise under the picture,
    // which keeps a fair share of the height so image changes stay visible.
    constexpr int kGap = 12;
    const int noticeH = m_noticeBar->isVisible() ? m_noticeBar->heightForWidth(width()) : 0;
    const int bodyH = height() - m_header->sizeHint().height() - m_footer->sizeHint().height() - noticeH;
    const int innerW = width() - 24, innerH = bodyH - 24;
    const int panelW = std::clamp(int(innerW * 0.36), 360, 460);
    const int minPreviewW = std::max(320, m_presets->minimumSizeHint().width());
    const bool side = innerW - kGap - panelW >= minPreviewW;
    m_arrangement = side ? Arrangement::Side : Arrangement::Below;
    m_narrow = !side;
    m_body->setDirection(side ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    m_presets->setVisible(side);
    if (side) {
        m_settingsPanel->setMinimumHeight(0);
        m_settingsPanel->setMaximumHeight(QWIDGETSIZE_MAX);
        m_settingsPanel->setFixedWidth(panelW);
        m_settingsPanel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    } else {
        const int previewH =
            std::max(kMinPreviewHeight, std::min(innerW * 9 / 16, int(innerH * (innerH < 500 ? 0.33 : 0.4))));
        m_settingsPanel->setMinimumWidth(0);
        m_settingsPanel->setMaximumWidth(QWIDGETSIZE_MAX);
        m_settingsPanel->setFixedHeight(std::max(0, innerH - previewH - kGap));
        m_settingsPanel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
    m_body->setStretch(0, 1);
    m_body->setStretch(1, 0);
    m_body->setStretch(2, 0);
}

void MainWindow::changeEvent(QEvent *e)
{
    QMainWindow::changeEvent(e);
    // A held key or button cannot be let go in a window that lost focus.
    if (e->type() == QEvent::ActivationChange && !isActiveWindow()) m_aim->jogger()->stop();
}

bool MainWindow::eventFilter(QObject *obj, QEvent *e)
{
    if (e->type() == QEvent::KeyRelease) {
        auto *k = static_cast<QKeyEvent *>(e);
        if (!k->isAutoRepeat()) {
            switch (k->key()) {
            case Qt::Key_Left: case Qt::Key_Right: case Qt::Key_Up: case Qt::Key_Down:
                m_aim->jogger()->release(k->key());
                break;
            default: break;
            }
        }
    }
    return QMainWindow::eventFilter(obj, e);
}

void MainWindow::resizeEvent(QResizeEvent *e)
{
    QMainWindow::resizeEvent(e);
    applyLayout();
    if (m_help->isVisible()) placeHelp();
    setMessageText(m_messageFull, m_messageError);
    updateOverlay();
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    if (m_settings) {
        m_settings->setValue(QStringLiteral("window/geometry"), saveGeometry());
        m_settings->setValue(QStringLiteral("tracking/preferred"), int(m_client->preferredFraming()));
        m_settings->sync();
    }
    QMainWindow::closeEvent(e);
}
