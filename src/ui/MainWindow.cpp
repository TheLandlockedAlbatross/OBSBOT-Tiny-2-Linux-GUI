#include "MainWindow.h"

#include "AimPad.h"
#include "Panels.h"
#include "PreviewSource.h"
#include "PreviewWidget.h"
#include "Theme.h"

#include <QApplication>
#include <QBoxLayout>
#include <QCloseEvent>
#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QStyle>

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
}  // namespace

MainWindow::MainWindow(CameraClient *client, PreviewSource *preview, QSettings *settings, QWidget *parent)
    : QMainWindow(parent), m_client(client), m_source(preview), m_settings(settings),
      m_store(std::make_unique<PresetStore>(settings))
{
    setWindowTitle(QStringLiteral("OBSBOT"));
    setMinimumSize(600, 440);
    resize(1280, 840);
    buildUi();
    buildShortcuts();

    m_messageTimer.setSingleShot(true);
    connect(&m_messageTimer, &QTimer::timeout, this, [this]() {
        m_message->clear();
        setProp(m_message, "error", false);
    });

    connect(m_client, &CameraClient::stateChanged, this, &MainWindow::refresh);
    connect(m_client, &CameraClient::message, this, &MainWindow::showMessage);
    connect(m_client, &CameraClient::connectionChanged, this, [this](bool on) {
        if (on)
            showMessage(QStringLiteral("Camera connected."), false);
        else
            showMessage(QStringLiteral("Camera disconnected. Plug it back in; it will be found automatically."), true);
    });
    connect(m_presets, &PresetsBar::message, this, &MainWindow::showMessage);
    if (m_source) {
        connect(m_source, &PreviewSource::imageReady, m_preview, &PreviewWidget::setImage);
        connect(m_preview, &PreviewWidget::resized, m_source, &PreviewSource::setTargetSize);
        connect(m_source, &PreviewSource::statusChanged, this, [this]() {
            if (m_source->status() != PreviewSource::Status::Live) m_preview->clearFrame();
            updateOverlay();
        });
    }

    if (m_settings) {
        restoreGeometry(m_settings->value(QStringLiteral("window/geometry")).toByteArray());
        m_client->setPreferredFraming(
            TrackMode(m_settings->value(QStringLiteral("tracking/preferred"), int(TrackMode::FullBody)).toInt()));
    }
    setMirrored(m_settings ? m_settings->value(QStringLiteral("preview/mirror"), true).toBool() : true);
    setPreviewOn(m_settings ? m_settings->value(QStringLiteral("preview/on"), true).toBool() : true);
    applyLayout(true);
    refresh();
}

MainWindow::~MainWindow() = default;

// ---- construction ----------------------------------------------------------

void MainWindow::buildUi()
{
    auto *root = new QWidget(this);
    root->setObjectName(QStringLiteral("Root"));
    auto *rootLayout = new QVBoxLayout(root);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    // Header: what camera, its state at a glance, and wake/sleep.
    m_header = new QWidget(root);
    m_header->setObjectName(QStringLiteral("Header"));
    auto *h = new QHBoxLayout(m_header);
    h->setContentsMargins(16, 10, 12, 10);
    h->setSpacing(8);
    auto *mark = new QLabel(m_header);
    mark->setFixedSize(12, 12);
    mark->setStyleSheet(QStringLiteral("background:%1;border-radius:6px;").arg(theme::accent().name()));
    m_model = new QLabel(QStringLiteral("OBSBOT"), m_header);
    m_model->setObjectName(QStringLiteral("Model"));
    m_firmware = new QLabel(m_header);
    m_firmware->setObjectName(QStringLiteral("Firmware"));
    m_pillConn = pill(m_header);
    m_pillRun = pill(m_header);
    m_pillTrack = pill(m_header);
    h->addWidget(mark);
    h->addSpacing(2);
    h->addWidget(m_model);
    h->addWidget(m_firmware);
    h->addSpacing(10);
    h->addWidget(m_pillConn);
    h->addWidget(m_pillRun);
    h->addWidget(m_pillTrack);
    h->addStretch(1);

    m_previewBtn = new QPushButton(QStringLiteral("Preview"), m_header);
    m_previewBtn->setCheckable(true);
    m_previewBtn->setProperty("role", "toggle");
    m_previewBtn->setFocusPolicy(Qt::NoFocus);
    m_previewBtn->setToolTip(QStringLiteral("Show or hide the picture (P). Hiding it frees the video for other apps."));
    connect(m_previewBtn, &QPushButton::clicked, this, [this](bool on) { setPreviewOn(on); });
    m_mirrorBtn = new QPushButton(QStringLiteral("Mirror"), m_header);
    m_mirrorBtn->setCheckable(true);
    m_mirrorBtn->setProperty("role", "toggle");
    m_mirrorBtn->setFocusPolicy(Qt::NoFocus);
    m_mirrorBtn->setToolTip(QStringLiteral("Mirror the preview like a mirror (M). Only affects this window."));
    connect(m_mirrorBtn, &QPushButton::clicked, this, [this](bool on) { setMirrored(on); });
    m_power = new QPushButton(QStringLiteral("Sleep"), m_header);
    m_power->setProperty("role", "power");
    m_power->setFocusPolicy(Qt::NoFocus);
    m_power->setMinimumWidth(86);
    connect(m_power, &QPushButton::clicked, this, [this]() { m_client->toggleAwake(); });
    h->addWidget(m_previewBtn);
    h->addWidget(m_mirrorBtn);
    h->addSpacing(6);
    h->addWidget(m_power);
    rootLayout->addWidget(m_header);

    // Body: preview plus the control cards.
    auto *bodyWidget = new QWidget(root);
    m_body = new QBoxLayout(QBoxLayout::LeftToRight, bodyWidget);
    m_body->setContentsMargins(12, 12, 12, 12);
    m_body->setSpacing(12);

    m_previewBox = new QWidget(bodyWidget);
    auto *pcol = new QVBoxLayout(m_previewBox);
    pcol->setContentsMargins(0, 0, 0, 0);
    pcol->setSpacing(10);
    auto *pv = new QGridLayout;
    pv->setContentsMargins(0, 0, 0, 0);
    m_preview = new PreviewWidget(m_previewBox);
    pv->addWidget(m_preview, 0, 0);
    m_help = qobject_cast<QFrame *>(buildHelp());
    m_help->setParent(m_previewBox);
    pv->addWidget(m_help, 0, 0, Qt::AlignCenter);
    m_help->hide();
    pcol->addLayout(pv, 1);
    m_presets = new PresetsBar(m_client, m_store.get(), m_previewBox);
    pcol->addWidget(m_presets);

    m_panel = new QWidget;
    m_grid = new QGridLayout(m_panel);
    m_grid->setContentsMargins(0, 0, 4, 0);
    m_grid->setSpacing(12);
    m_tracking = new TrackingCard(m_client, m_panel);
    m_aim = new AimCard(m_client, m_panel);
    m_zoom = new ZoomCard(m_client, m_panel);

    m_scroll = new QScrollArea(bodyWidget);
    m_scroll->setWidget(m_panel);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    m_body->addWidget(m_previewBox, 1);
    m_body->addWidget(m_scroll, 0);
    rootLayout->addWidget(bodyWidget, 1);

    // Footer: plain-words messages and the shortcut sheet.
    auto *footer = new QWidget(root);
    footer->setObjectName(QStringLiteral("Footer"));
    auto *f = new QHBoxLayout(footer);
    f->setContentsMargins(16, 6, 10, 6);
    m_message = new QLabel(footer);
    m_message->setObjectName(QStringLiteral("Message"));
    m_message->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_message->setWordWrap(true);
    m_message->setMinimumHeight(22);
    auto *helpBtn = new QPushButton(QStringLiteral("Shortcuts  ?"), footer);
    helpBtn->setProperty("role", "ghost");
    helpBtn->setFocusPolicy(Qt::NoFocus);
    connect(helpBtn, &QPushButton::clicked, this, &MainWindow::toggleHelp);
    f->addWidget(m_message, 1);
    f->addWidget(helpBtn);
    rootLayout->addWidget(footer);

    setCentralWidget(root);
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
        {"T", "Tracking on / off"},       {"F", "Next framing"},
        {"← → ↑ ↓", "Aim (Shift: bigger)"}, {"C  Home", "Recentre"},
        {"+  −", "Zoom in / out"},         {"0", "Zoom 1×"},
        {"A", "Auto-zoom on / off"},      {"V", "Next field of view"},
        {"1 – 4", "Go to position"},       {"Ctrl+1 – 4", "Save position"},
        {"S", "Sleep / wake"},            {"P", "Preview on / off"},
        {"M", "Mirror preview"},          {"?  F1  Esc", "This sheet"},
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
    add({QKeySequence(Qt::Key_Left)}, [this]() { m_aim->nudge(-1, 0, 3); });
    add({QKeySequence(Qt::Key_Right)}, [this]() { m_aim->nudge(1, 0, 3); });
    add({QKeySequence(Qt::Key_Up)}, [this]() { m_aim->nudge(0, 1, 3); });
    add({QKeySequence(Qt::Key_Down)}, [this]() { m_aim->nudge(0, -1, 3); });
    add({QKeySequence(Qt::SHIFT | Qt::Key_Left)}, [this]() { m_aim->nudge(-1, 0, 10); });
    add({QKeySequence(Qt::SHIFT | Qt::Key_Right)}, [this]() { m_aim->nudge(1, 0, 10); });
    add({QKeySequence(Qt::SHIFT | Qt::Key_Up)}, [this]() { m_aim->nudge(0, 1, 10); });
    add({QKeySequence(Qt::SHIFT | Qt::Key_Down)}, [this]() { m_aim->nudge(0, -1, 10); });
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
    add({QKeySequence(Qt::Key_S)}, [this]() { m_client->toggleAwake(); }, false);
    add({QKeySequence(Qt::Key_P)}, [this]() { setPreviewOn(!m_previewBtn->isChecked()); }, false);
    add({QKeySequence(Qt::Key_M)}, [this]() { setMirrored(!m_preview->isMirrored()); }, false);
    add({QKeySequence(Qt::Key_Question), QKeySequence(Qt::SHIFT | Qt::Key_Question), QKeySequence(Qt::Key_F1)},
        [this]() { toggleHelp(); }, false);
    add({QKeySequence(Qt::Key_Escape)}, [this]() { m_help->hide(); }, false);
    for (int slot = 1; slot <= PresetStore::kSlots; ++slot) {
        const auto key = Qt::Key(Qt::Key_0 + slot);
        add({QKeySequence(key), QKeySequence(Qt::KeypadModifier | key)}, [this, slot]() { m_presets->recall(slot); }, false);
        add({QKeySequence(Qt::CTRL | key)}, [this, slot]() { m_presets->save(slot); }, false);
    }
}

// ---- behaviour -------------------------------------------------------------

void MainWindow::showMessage(const QString &text, bool error)
{
    m_message->setText(error ? QStringLiteral("!  ") + text : text);
    m_message->setToolTip(text);
    setProp(m_message, "error", error);
    m_messageTimer.start(error ? 10000 : 6000);
}

void MainWindow::setPreviewOn(bool on)
{
    m_previewBtn->setChecked(on);
    
    if (m_source) m_source->setActive(on);
    if (!on) m_preview->clearFrame();
    if (m_settings) m_settings->setValue(QStringLiteral("preview/on"), on);
    updateOverlay();
}

void MainWindow::setMirrored(bool on)
{
    m_mirrorBtn->setChecked(on);
    m_preview->setMirrored(on);
    // Keep "drag right" meaning "turn toward what is on the right of the picture".
    m_aim->setYawSign(on ? -kYawSignUnmirrored : kYawSignUnmirrored);
    if (m_settings) m_settings->setValue(QStringLiteral("preview/mirror"), on);
}

void MainWindow::toggleHelp()
{
    m_help->setVisible(!m_help->isVisible());
    if (m_help->isVisible()) m_help->raise();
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
    updateOverlay();
}

void MainWindow::updateHeader()
{
    const CameraState &s = m_client->state();
    const QString model = s.connected ? s.info.model : QStringLiteral("OBSBOT");
    if (m_model->text() != model) m_model->setText(model);
    const QString fw = s.connected && width() >= 1100 ? QStringLiteral("firmware %1").arg(s.info.firmware) : QString();
    if (m_firmware->text() != fw) m_firmware->setText(fw);
    m_firmware->setVisible(!fw.isEmpty());
    m_model->setVisible(width() >= 860);

    if (s.connected) setPill(m_pillConn, QStringLiteral("Connected"), "ok");
    else if (m_client->isSearching()) setPill(m_pillConn, QStringLiteral("Looking for camera…"), "");
    else setPill(m_pillConn, QStringLiteral("Not connected"), "bad");

    if (!s.connected) setPill(m_pillRun, {}, "");
    else if (s.run == RunState::Asleep) setPill(m_pillRun, QStringLiteral("Asleep"), "bad");
    else if (s.run == RunState::Awake) setPill(m_pillRun, width() >= 760 ? QStringLiteral("Awake") : QString(), "ok");
    else setPill(m_pillRun, runStateLabel(s.run), "");

    if (!s.connected || s.mode == TrackMode::Unknown) setPill(m_pillTrack, {}, "");
    else if (s.mode == TrackMode::Switching) setPill(m_pillTrack, QStringLiteral("Switching…"), "");
    else if (isTracking(s.mode)) setPill(m_pillTrack, QStringLiteral("Tracking · %1").arg(trackModeLabel(s.mode)), "on");
    else setPill(m_pillTrack, QStringLiteral("Manual"), "ok");

    const bool asleep = s.connected && s.run == RunState::Asleep;
    m_power->setEnabled(s.connected);
    const QString pw = asleep ? QStringLiteral("Wake") : QStringLiteral("Sleep");
    if (m_power->text() != pw) m_power->setText(pw);
    m_power->setToolTip(asleep ? QStringLiteral("Wake the camera (S)") : QStringLiteral("Put the camera to sleep (S)"));
    setProp(m_power, "asleep", asleep);
}

void MainWindow::updateOverlay()
{
    const CameraState &s = m_client->state();
    QString title, detail;
    using St = PreviewSource::Status;
    const St st = m_source ? m_source->status() : St::Off;
    const bool previewOn = m_previewBtn->isChecked();

    if (!s.connected) {
        if (m_client->isSearching()) {
            title = QStringLiteral("Looking for the camera…");
            detail = QStringLiteral("This takes a few seconds after the app starts or the camera is plugged in.");
        } else {
            title = QStringLiteral("Camera not connected");
            detail = QStringLiteral("Plug the OBSBOT into a USB port. It will be found automatically.");
        }
    } else if (s.run == RunState::Asleep) {
        title = QStringLiteral("Camera is asleep");
        detail = QStringLiteral("Press Wake or S to wake it. Tracking and aiming wait until it is awake.");
    } else if (!previewOn) {
        title = QStringLiteral("Preview is off");
        detail = QStringLiteral("Press P to show the picture. While it is off, other apps can use the camera's video.");
    } else if (st == St::Error) {
        title = QStringLiteral("No picture");
        detail = m_source->errorText() + QStringLiteral(" Controls still work. Press P twice, or come back to this window, to try again.");
    } else if (st == St::NoCamera) {
        title = QStringLiteral("No picture");
        detail = QStringLiteral("The camera's video device was not found. Controls still work.");
    } else if (st != St::Live || !m_preview->hasFrame()) {
        title = QStringLiteral("Starting the picture…");
    }
    m_preview->setOverlay(title, detail);

    QString top, bottom;
    if (s.connected && title.isEmpty()) {
        top = isTracking(s.mode) && s.mode != TrackMode::Switching
                  ? QStringLiteral("TRACKING · %1").arg(trackModeLabel(s.mode).toUpper())
                  : (s.mode == TrackMode::Switching ? QStringLiteral("SWITCHING…") : QStringLiteral("MANUAL"));
        if (s.zoomKnown) bottom = QStringLiteral("%1×").arg(s.zoom, 0, 'f', 1);
    }
    m_preview->setChips(top, isTracking(s.mode) && s.mode != TrackMode::Switching, bottom);
}

// ---- layout ----------------------------------------------------------------

void MainWindow::applyLayout(bool force)
{
    const int w = width();
    const bool narrow = w < kNarrowWidth;
    int columns = 1;
    if (narrow) columns = std::clamp((w - 24) / 290, 1, 3);
    updateHeader();
    if (!force && narrow == m_narrow && columns == m_columns) return;
    m_narrow = narrow;
    m_columns = columns;

    m_body->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    if (narrow) {
        m_scroll->setMinimumWidth(0);
        m_scroll->setMaximumWidth(QWIDGETSIZE_MAX);
        m_scroll->setMaximumHeight(QWIDGETSIZE_MAX);
        m_scroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        // The picture keeps the larger share; the cards scroll.
        m_body->setStretch(0, 3);
        m_body->setStretch(1, 2);
    } else {
        m_scroll->setFixedWidth(356);
        m_scroll->setMaximumHeight(QWIDGETSIZE_MAX);
        m_scroll->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
        m_body->setStretch(0, 1);
        m_body->setStretch(1, 0);
    }

    // Re-place the cards: most used first, in reading order.
    QWidget *cards[] = {m_tracking, m_aim, m_zoom};
    for (QWidget *c : cards) m_grid->removeWidget(c);
    while (m_grid->count() > 0) delete m_grid->takeAt(0);
    for (int i = 0; i < m_grid->columnCount(); ++i) m_grid->setColumnStretch(i, 0);
    for (int i = 0; i < m_grid->rowCount(); ++i) m_grid->setRowStretch(i, 0);
    if (columns == 1) {
        for (int i = 0; i < 3; ++i) m_grid->addWidget(cards[i], i, 0);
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
    updateHeader();
}

void MainWindow::resizeEvent(QResizeEvent *e)
{
    QMainWindow::resizeEvent(e);
    applyLayout();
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
