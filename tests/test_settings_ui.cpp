// The settings panel, its controls built from the settings table, hold-to-move,
// camera presets and the start position. Offscreen, fake camera, fake preview.
#include "AimPad.h"
#include "CameraClient.h"
#include "FakeBackend.h"
#include "FakePreviewSource.h"
#include "Jog.h"
#include "MainWindow.h"
#include "Panels.h"
#include "PreviewWidget.h"
#include "SegmentedControl.h"
#include "SettingControls.h"
#include "SettingsPanel.h"
#include "Theme.h"

#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSlider>
#include <QTemporaryDir>
#include <QtTest>
#include <cmath>
#include <qpa/qwindowsysteminterface.h>

using namespace obsbot;

namespace {
bool near(const QColor &a, const QColor &b, int tol = 6)
{
    return std::abs(a.red() - b.red()) <= tol && std::abs(a.green() - b.green()) <= tol &&
           std::abs(a.blue() - b.blue()) <= tol;
}
int accentPixels(const QImage &img)
{
    int n = 0;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x)
            if (near(img.pixelColor(x, y), theme::accent())) ++n;
    return n;
}
bool hasSolidRed(const QImage &img)
{
    const int W = img.width(), H = img.height();
    std::vector<int> run(W, 0);
    for (int y = 0; y < H; ++y) {
        int across = 0;
        for (int x = 0; x < W; ++x) {
            run[x] = near(img.pixelColor(x, y), theme::accent()) ? run[x] + 1 : 0;
            across = run[x] >= 6 ? across + 1 : 0;
            if (across >= 6) return true;
        }
    }
    return false;
}
// OBSBOT_SHOT_DIR=dir saves pictures of states no flag can reach (for review).
void shot(QWidget *w, const char *name)
{
    const QString dir = qEnvironmentVariable("OBSBOT_SHOT_DIR");
    if (!dir.isEmpty()) w->grab().save(dir + QLatin1Char('/') + QLatin1String(name) + QStringLiteral(".png"));
}
void wheel(QWidget *w, int dy = -120)
{
    QWidget *top = w->window();
    const QPointF local = w->mapTo(top, QPointF(QRectF(w->rect()).center()));
    QWindowSystemInterface::handleWheelEvent(top->windowHandle(), local, top->mapToGlobal(local), QPoint(), QPoint(0, dy));
    QCoreApplication::processEvents();
}
}  // namespace

class TestSettingsUi : public QObject {
    Q_OBJECT

    struct Rig {
        QTemporaryDir dir;
        QSettings settings{dir.filePath("s.ini"), QSettings::IniFormat};
        FakeBackend *fake;
        std::unique_ptr<CameraClient> client;
        std::unique_ptr<FakePreviewSource> preview;
        std::unique_ptr<MainWindow> win;

        explicit Rig(FakeBackend::Options o = {}, QSize size = {1280, 840}, TrackMode mode = TrackMode::Off,
                     std::function<void(FakeBackend &, CameraClient &)> setup = {})
        {
            auto b = std::make_unique<FakeBackend>(o);
            fake = b.get();
            CameraState t = fake->truth();
            t.mode = mode;
            fake->setTruth(t);
            client = std::make_unique<CameraClient>(std::move(b));
            CameraController::Timing tm;
            tm.connectedPollMs = 25;
            tm.searchPollMs = 25;
            tm.afterCommandMs = 5;
            tm.settingsEveryPolls = 2;
            tm.speedDeadmanMs = 300;
            tm.settingIntervalScale = 0.25;  // HDR: 750 ms apart
            client->setControllerTiming(tm);
            client->setHoldTimeoutMs(800);
            if (setup) setup(*fake, *client);
            preview = std::make_unique<FakePreviewSource>([this]() { return client->state(); });
            win = std::make_unique<MainWindow>(client.get(), preview.get(), &settings);
            win->resize(size);
            win->show();
            client->start();
        }
        ~Rig()
        {
            win.reset();
            preview.reset();
            client->shutdown(8000);
        }
        void connected()
        {
            QTRY_VERIFY(client->isConnected());
            QTRY_VERIFY(client->cameraPresetsKnown());
            QTRY_VERIFY(client->controlValue(Control::ZoneYawMin).has_value());
            QApplication::processEvents();
        }
        SettingsPanel *panel() const { return win->settingsPanel(); }
        ControlRow *open(Control c)
        {
            panel()->setPage(panel()->pageOf(c));
            win->setSettingsOpen(true);
            QApplication::processEvents();
            ControlRow *row = panel()->row(c);
            panel()->pageArea(panel()->page())->ensureWidgetVisible(row, 0, 20);
            QApplication::processEvents();
            return row;
        }
        void openPage(SettingsPanel::Page p)
        {
            panel()->setPage(p);
            win->setSettingsOpen(true);
            QApplication::processEvents();
        }
        int callsLike(const QString &prefix) const
        {
            int n = 0;
            for (const QString &c : fake->calls())
                if (c.startsWith(prefix)) ++n;
            return n;
        }
        std::optional<int> truth(Control c) const { return fake->truth().controls[size_t(c)]; }
    };

private slots:
    void init() { QTest::failOnWarning(QRegularExpression(QStringLiteral("^(?!.*No RHI backend).*"))); }
    void initTestCase() { theme::apply(*qApp); }

    // ---- each kind of control: confirmed, pending, failed -----------------------

    void toggleShowsConfirmedPendingAndFailed()
    {
        Rig r;
        r.connected();
        ControlRow *row = r.open(Control::FaceExposure);
        QCOMPARE(row->state(), ControlRow::State::Confirmed);
        QCOMPARE(row->toggle()->look(), ToggleSwitch::Look::Off);
        QVERIFY(row->isVisible() && row->toggle()->isVisible() && row->toggle()->isEnabled());

        row->toggle()->click();
        QCOMPARE(row->state(), ControlRow::State::Pending);
        QCOMPARE(row->toggle()->look(), ToggleSwitch::Look::Pending);
        QVERIFY(row->toggle()->pendingOn());
        QCOMPARE(row->statusText(), QStringLiteral("Setting…"));
        QVERIFY(row->status()->property("pending").toBool());
        QVERIFY(!row->status()->property("error").toBool());
        // Pending is a red dashed outline, never solid red.
        const QImage pend = row->toggle()->grab().toImage();
        QVERIFY(accentPixels(pend) > 10);
        QVERIFY(!hasSolidRed(pend));

        QTRY_COMPARE(row->state(), ControlRow::State::Confirmed);
        QCOMPARE(row->toggle()->look(), ToggleSwitch::Look::On);
        QCOMPARE(r.truth(Control::FaceExposure), std::optional<int>(1));
        QCOMPARE(accentPixels(row->toggle()->grab().toImage()), 0);  // on is grey, not red

        // A click on the words flips it too.
        QTest::mouseClick(row->label(), Qt::LeftButton);
        QTRY_COMPARE(r.truth(Control::FaceExposure), std::optional<int>(0));

        // An error stays next to the control, in red, and the switch shows the camera's value.
        QTRY_COMPARE(row->state(), ControlRow::State::Confirmed);
        r.fake->failNextCalls(1, -3);
        row->toggle()->click();
        QTRY_COMPARE(row->state(), ControlRow::State::Failed);
        QVERIFY(row->status()->property("error").toBool());
        QVERIFY2(row->statusText().contains(QStringLiteral("face exposure")), qPrintable(row->statusText()));
        QCOMPARE(row->toggle()->look(), ToggleSwitch::Look::Off);
        QTest::qWait(150);
        QCOMPARE(row->state(), ControlRow::State::Failed);  // it stays
        row->toggle()->click();  // the next change clears it
        QVERIFY(!row->status()->property("error").toBool());
        QTRY_COMPARE(row->state(), ControlRow::State::Confirmed);
    }

    void refusalSaysTheCameraKeptItsValue()
    {
        // Face focus off is refused by the Tiny 2 at times.
        Rig r({}, {1280, 840}, TrackMode::Off, [](FakeBackend &f, CameraClient &) { f.ignoreControl(Control::FaceFocus); });
        r.connected();
        ControlRow *row = r.open(Control::FaceFocus);
        QCOMPARE(row->toggle()->look(), ToggleSwitch::Look::On);
        QVERIFY(row->statusText().contains(QStringLiteral("sometimes keeps this on")));
        row->toggle()->click();
        QCOMPARE(row->toggle()->look(), ToggleSwitch::Look::Pending);
        QTRY_COMPARE_WITH_TIMEOUT(row->state(), ControlRow::State::Failed, 3000);
        QCOMPARE(row->statusText(), QStringLiteral("The camera kept face focus at On."));
        QCOMPARE(row->toggle()->look(), ToggleSwitch::Look::On);
    }

    void choicesShowConfirmedPendingAndFailed()
    {
        Rig r;
        r.connected();
        // A short list: one button per choice.
        ControlRow *flicker = r.open(Control::AntiFlicker);
        QVERIFY(flicker->segments());
        QCOMPARE(flicker->segments()->current(), 2);  // 60 Hz
        flicker->segments()->button(1)->click();
        QCOMPARE(flicker->segments()->pending(), 1);
        QCOMPARE(flicker->segments()->current(), -1);
        QVERIFY(flicker->segments()->button(1)->property("pending").toBool());
        QTRY_COMPARE(flicker->segments()->current(), 1);
        QCOMPARE(flicker->segments()->pending(), -1);
        QCOMPARE(r.truth(Control::AntiFlicker), std::optional<int>(1));
        r.fake->failNextCalls(1, -3);
        flicker->segments()->button(0)->click();
        QTRY_COMPARE(flicker->state(), ControlRow::State::Failed);
        QCOMPARE(flicker->segments()->current(), 1);  // the camera's value again
        QVERIFY(flicker->status()->property("error").toBool());

        // A longer list: a combo box.
        ControlRow *mode = r.open(Control::ExposureMode);
        QComboBox *combo = mode->combo();
        QVERIFY(combo);
        QCOMPARE(combo->currentData().toInt(), exposure::Auto);
        const int manual = combo->findData(exposure::Manual);
        combo->setCurrentIndex(manual);
        emit combo->activated(manual);
        QVERIFY(combo->property("pending").toBool());
        QCOMPARE(mode->state(), ControlRow::State::Pending);
        QTRY_COMPARE(mode->state(), ControlRow::State::Confirmed);
        QVERIFY(!combo->property("pending").toBool());
        QCOMPARE(r.truth(Control::ExposureMode), std::optional<int>(exposure::Manual));

        // Boot mode has ten choices: a combo too, showing the camera's value.
        ControlRow *boot = r.open(Control::BootMode);
        QVERIFY(boot->combo());
        QCOMPARE(boot->combo()->currentText(), QStringLiteral("Off"));
        // Sleep time offers sensible steps; another value shows as "Other".
        ControlRow *sleep = r.open(Control::AutoSleep);
        QCOMPARE(sleep->combo()->currentText(), QStringLiteral("Never"));
        r.fake->setControlTruth(Control::AutoSleep, 450);
        QTRY_COMPARE(sleep->combo()->currentText(), QStringLiteral("Other: 7 min 30 s"));
    }

    void slidersShowValueUnitsPendingAndReset()
    {
        Rig r;
        r.connected();
        ControlRow *ev = r.open(Control::ExposureCompensation);
        QCOMPARE(ev->valueLabel()->text(), QStringLiteral("0 EV"));
        QVERIFY(!ev->resetButton()->isEnabled());  // already the default
        QCOMPARE(ev->resetButton()->toolTip(), QStringLiteral("Back to the default, 0 EV"));
        ev->slider()->setValue(ev->slider()->value() + 2);  // two thirds of a stop
        QCOMPARE(ev->state(), ControlRow::State::Pending);
        QVERIFY(ev->valueLabel()->property("pending").toBool());
        QCOMPARE(ev->valueLabel()->text(), QStringLiteral("+⅔ EV"));
        QTRY_COMPARE(ev->state(), ControlRow::State::Confirmed);
        QVERIFY(!ev->valueLabel()->property("pending").toBool());
        QCOMPARE(r.truth(Control::ExposureCompensation), std::optional<int>(2));
        QVERIFY(ev->resetButton()->isEnabled());
        ev->resetButton()->click();
        QTRY_COMPARE(r.truth(Control::ExposureCompensation), std::optional<int>(0));
        QTRY_VERIFY(!ev->resetButton()->isEnabled());

        // Steps of 100 K; the slider moves in the camera's steps.
        ControlRow *wb = r.open(Control::WhiteBalanceTemperature);
        r.panel()->row(Control::WhiteBalanceAuto)->toggle()->click();
        QTRY_COMPARE(wb->state(), ControlRow::State::Confirmed);
        QCOMPARE(wb->valueLabel()->text(), QStringLiteral("5000 K"));
        wb->slider()->setValue(wb->slider()->value() + 13);
        QTRY_COMPARE(r.truth(Control::WhiteBalanceTemperature), std::optional<int>(6300));
        QTRY_COMPARE(wb->valueLabel()->text(), QStringLiteral("6300 K"));

        // Units people read.
        QCOMPARE(formatControlValue(Control::ExposureTime, 330), QStringLiteral("1/30 s"));
        QCOMPARE(formatControlValue(Control::ExposureCompensation, -4), QStringLiteral("−1⅓ EV"));
        QCOMPARE(formatControlValue(Control::ExposureCompensation, 3), QStringLiteral("+1 EV"));
        QCOMPARE(formatControlValue(Control::AutoSleep, 0), QStringLiteral("Never"));
        QCOMPARE(formatControlValue(Control::AutoSleep, 5400), QStringLiteral("1 h 30 min"));
        QCOMPARE(formatControlValue(Control::ZoneYawMin, -100), QStringLiteral("−100°"));
        QCOMPARE(formatControlValue(Control::GestureZoomFactor, 200), QStringLiteral("2.0×"));
        QCOMPARE(formatControlValue(Control::VoiceZoomFactor, 100), QStringLiteral("100 % (4.0×)"));
        QCOMPARE(formatControlValue(Control::ExposureTime, 20000), QStringLiteral("2.0 s"));
        QCOMPARE(formatControlValue(Control::Hdr, 1), QStringLiteral("On"));
        // Every slider in the table has a working reset.
        for (Control c : allControls()) {
            ControlRow *row = r.panel()->row(c);
            if (row->slider() && controlSpec(c).writable) QVERIFY2(row->resetButton(), qPrintable(controlSpec(c).key));
        }
    }

    void hdrShowsThatItIsWaiting()
    {
        Rig r;
        r.connected();
        ControlRow *hdr = r.open(Control::Hdr);
        QVERIFY(hdr->statusText().contains(QStringLiteral("once every 3 s")));
        hdr->toggle()->click();
        QTRY_COMPARE(hdr->state(), ControlRow::State::Confirmed);
        hdr->toggle()->click();  // within the interval: the camera makes it wait
        QTRY_COMPARE(hdr->state(), ControlRow::State::Waiting);
        QVERIFY2(hdr->statusText().startsWith(QStringLiteral("Waiting")), qPrintable(hdr->statusText()));
        QCOMPARE(hdr->toggle()->look(), ToggleSwitch::Look::Pending);
        QVERIFY(!hdr->toggle()->pendingOn());
        QTRY_COMPARE_WITH_TIMEOUT(hdr->state(), ControlRow::State::Confirmed, 3000);
        QCOMPARE(r.truth(Control::Hdr), std::optional<int>(0));
    }

    void inactiveSettingsSayWhy()
    {
        Rig r;
        r.connected();
        ControlRow *shutter = r.open(Control::ExposureTime);
        QCOMPARE(shutter->state(), ControlRow::State::Inactive);
        QVERIFY(!shutter->slider()->isEnabled());
        QCOMPARE(shutter->statusText(), QStringLiteral("Only used with manual exposure. Exposure is automatic now."));
        QCOMPARE(shutter->valueLabel()->text(), QStringLiteral("1/30 s"));  // the value is still shown
        QCOMPARE(r.panel()->row(Control::Gain)->state(), ControlRow::State::Inactive);
        QCOMPARE(r.panel()->row(Control::FocusPosition)->statusText(), QStringLiteral("Only used while autofocus is off."));
        QCOMPARE(r.panel()->row(Control::WhiteBalanceTemperature)->statusText(),
                 QStringLiteral("Only used while automatic white balance is off."));
        r.client->setControl(Control::ExposureMode, exposure::AperturePriority);
        QTRY_VERIFY(shutter->statusText().contains(QStringLiteral("aperture priority")));
        r.client->setControl(Control::ExposureMode, exposure::Manual);
        QTRY_COMPARE(shutter->state(), ControlRow::State::Confirmed);
        QVERIFY(shutter->slider()->isEnabled());
        QVERIFY(!shutter->statusText().contains(QStringLiteral("Only used")));
    }

    void missingAndReadOnlySettingsAreShownNotHidden()
    {
        Rig r({}, {1280, 840}, TrackMode::Off, [](FakeBackend &f, CameraClient &) {
            f.setCaps(Control::Hue, ControlCaps{});
            ControlCaps k = defaultCaps(Control::Sharpness);
            k.readable = false;
            f.setCaps(Control::Sharpness, k);
        });
        r.connected();
        ControlRow *hue = r.open(Control::Hue);
        QCOMPARE(hue->state(), ControlRow::State::Unsupported);
        QVERIFY(hue->isVisible());
        QCOMPARE(hue->valueLabel()->text(), QStringLiteral("Not on this camera"));
        QVERIFY(!hue->slider()->isVisible());
        ControlRow *sharp = r.open(Control::Sharpness);
        QCOMPARE(sharp->state(), ControlRow::State::Unknown);
        QCOMPARE(sharp->statusText(), QStringLiteral("The camera has not reported this yet."));
        QVERIFY(sharp->slider()->isEnabled());
        ControlRow *noise = r.open(Control::NoiseCancellation);
        QCOMPARE(noise->state(), ControlRow::State::ReadOnly);
        QVERIFY(noise->isVisible());
        QVERIFY(noise->valueLabel()->text().contains(QStringLiteral("read only")));
        QVERIFY(noise->valueLabel()->text().startsWith(QStringLiteral("On")));
        QVERIFY(!noise->toggle()->isVisible());
        ControlRow *orient = r.open(Control::Orientation);
        QVERIFY(orient->valueLabel()->text().startsWith(QStringLiteral("Landscape")));
        // Every setting in the table has a row on some page: a new table row
        // shows up without UI work.
        for (Control c : allControls()) {
            QVERIFY2(r.panel()->row(c), qPrintable(controlSpec(c).key));
            QVERIFY2(r.panel()->sectionOf(c), qPrintable(controlSpec(c).key));
        }
    }

    void disconnectedSettingsAreDisabledAndQuiet()
    {
        FakeBackend::Options o;
        o.plugged = false;
        Rig r(o);
        r.client->setSearchWindowMs(0);
        r.openPage(SettingsPanel::PicturePage);
        ControlRow *row = r.panel()->row(Control::Brightness);
        QCOMPARE(row->state(), ControlRow::State::Disconnected);
        QVERIFY(!row->slider()->isEnabled());
        QCOMPARE(row->valueLabel()->text(), QStringLiteral("—"));
        QVERIFY(row->statusText().isEmpty());
        r.fake->plug();
        QTRY_COMPARE(row->state(), ControlRow::State::Confirmed);
        QVERIFY(row->slider()->isEnabled());
    }

    // ---- safety ---------------------------------------------------------------

    void nothingChangesOnConnectOrOpening()
    {
        Rig r;
        r.connected();
        for (int p = 0; p < SettingsPanel::PageCount; ++p) {
            r.openPage(SettingsPanel::Page(p));
            QTest::qWait(60);
        }
        QCOMPARE(r.fake->setterCallCount(), 0);
    }

    void wheelNeverChangesASettingWithoutFocus()
    {
        Rig r({}, {600, 700});
        r.connected();
        r.openPage(SettingsPanel::PicturePage);
        QScrollArea *area = r.panel()->pageArea(SettingsPanel::PicturePage);
        QScrollBar *bar = area->verticalScrollBar();
        QVERIFY(bar->maximum() > 0);
        r.fake->clearCalls();
        for (Control c : {Control::Brightness, Control::ExposureMode, Control::Contrast}) {
            QWidget *w = r.panel()->row(c)->editor();
            area->ensureWidgetVisible(w, 10, 60);
            QApplication::processEvents();
            QCOMPARE(QApplication::widgetAt(w->mapToGlobal(w->rect().center())), w);
            const int before = bar->value();
            const bool down = before < bar->maximum();
            wheel(w, down ? -120 : 120);
            QVERIFY2(down ? bar->value() > before : bar->value() < before, qPrintable(controlSpec(c).key));
        }
        QTest::qWait(200);
        QCOMPARE(r.callsLike("setControl"), 0);
        // With focus the slider takes the wheel.
        QSlider *s = r.panel()->row(Control::Brightness)->slider();
        area->ensureWidgetVisible(s, 10, 60);
        s->setFocus();
        wheel(s, 120);
        QTRY_VERIFY(r.callsLike("setControl:brightness") >= 1);
    }

    void tabReachesEverySettingWithARing()
    {
        Rig r({}, {980, 700});
        r.connected();
        r.win->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(r.win.get()));
        // Ctrl+, opens the panel with focus on the page's tab.
        QTest::keyClick(r.win.get(), Qt::Key_Comma, Qt::ControlModifier);
        QVERIFY(r.win->settingsOpen());
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget *>(r.panel()->tabs()->button(r.panel()->page())));
        for (int p = 0; p < SettingsPanel::PageCount; ++p) {
            r.panel()->setPage(SettingsPanel::Page(p));
            QApplication::processEvents();
            r.panel()->tabs()->button(p)->setFocus(Qt::TabFocusReason);
            QSet<QWidget *> seen;
            for (int i = 0; i < 160; ++i) {
                QWidget *f = QApplication::focusWidget();
                seen.insert(f);
                // The focused control is scrolled into view.
                QScrollArea *area = r.panel()->pageArea(SettingsPanel::Page(p));
                if (area->widget()->isAncestorOf(f)) {
                    const QRect g(f->mapTo(area->viewport(), QPoint(0, 0)), f->size());
                    QVERIFY2(area->viewport()->rect().intersects(g), qPrintable(f->metaObject()->className()));
                }
                QTest::keyClick(f, Qt::Key_Tab);
            }
            for (QWidget *w : r.panel()->pageFocusOrder(SettingsPanel::Page(p))) {
                if (!w->isVisible() || !w->isEnabled()) continue;
                if (auto *seg = qobject_cast<SegmentedControl *>(w->parentWidget())) {
                    bool any = false;  // one tab stop per segmented control
                    for (QWidget *b : seg->findChildren<QPushButton *>()) any = any || seen.contains(b);
                    QVERIFY(any);
                    continue;
                }
                QVERIFY2(seen.contains(w), qPrintable(QStringLiteral("page %1: %2 %3").arg(p).arg(w->metaObject()->className(),
                                                                                                  w->accessibleName() + w->toolTip())));
            }
            QVERIFY(seen.contains(r.panel()->closeButton()));
        }
        // A focused switch has a white ring.
        ToggleSwitch *t = r.open(Control::Hdr)->toggle();
        r.win->setFocus();
        const QImage before = t->grab().toImage();
        t->setFocus(Qt::TabFocusReason);
        const QImage after = t->grab().toImage();
        QVERIFY(before != after);
        int white = 0;
        for (int y = 0; y < after.height(); ++y)
            for (int x = 0; x < after.width(); ++x) white += near(after.pixelColor(x, y), theme::focus(), 30) ? 1 : 0;
        QVERIFY(white > 20);
        // Space flips the focused switch; arrows on a focused slider move it, not the camera.
        r.fake->clearCalls();
        QTest::keyClick(t, Qt::Key_Space);
        QTRY_COMPARE(r.truth(Control::Hdr), std::optional<int>(1));
        QSlider *s = r.open(Control::Brightness)->slider();
        s->setFocus(Qt::TabFocusReason);
        QTest::keyClick(s, Qt::Key_Right);
        QTRY_COMPARE(r.truth(Control::Brightness), std::optional<int>(51));
        QCOMPARE(r.callsLike("aim"), 0);
        QCOMPARE(r.callsLike("gimbalSpeed"), 0);
        // Esc goes back to the cards and the focus to the Settings button.
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
        QVERIFY(!r.win->settingsOpen());
        QVERIFY(r.win->cardsArea()->isVisible());
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget *>(r.win->settingsButton()));
    }

    void redStaysForTracking()
    {
        Rig r;
        r.connected();
        for (int p = 0; p < SettingsPanel::PageCount; ++p) {
            r.openPage(SettingsPanel::Page(p));
            QTRY_VERIFY(r.win->previewWidget()->overlayTitle().isEmpty());
            QVERIFY2(!hasSolidRed(r.win->grab().toImage()), qPrintable(SettingsPanel::pageKey(SettingsPanel::Page(p))));
        }
    }

    // ---- hold to move ------------------------------------------------------------

    void heldArrowKeyMovesUntilReleased()
    {
        Rig r;
        r.connected();
        r.win->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(r.win.get()));
        Jogger *j = r.win->aimCard()->jogger();
        j->setHoldDelayMs(120);
        r.fake->clearCalls();
        // A tap is one step, as before.
        QTest::keyClick(r.win.get(), Qt::Key_Right);
        QTest::qWait(250);
        QCOMPARE(r.callsLike("gimbalSpeed"), 0);
        QVERIFY(r.callsLike("aim") >= 1);
        QVERIFY(!r.client->isGimbalMoving());
        // Held: it keeps moving, repeats of the key change nothing.
        QTest::keyPress(r.win.get(), Qt::Key_Left);
        QTRY_VERIFY(r.client->isGimbalMoving());
        QTRY_VERIFY(r.fake->yawSpeed() != 0.0);
        QKeyEvent repeat(QEvent::KeyPress, Qt::Key_Left, Qt::NoModifier, QString(), true);
        QApplication::sendEvent(r.win.get(), &repeat);
        QVERIFY(r.client->isGimbalMoving());
        // Screen left is positive yaw unmirrored; the preview is mirrored by default.
        QCOMPARE(r.fake->yawSpeed() > 0, r.win->aimCard()->pad()->yawSign() < 0);
        QTest::keyRelease(r.win.get(), Qt::Key_Left);
        QVERIFY(!r.client->isGimbalMoving());  // stops the moment it is let go
        QTRY_COMPARE(r.fake->yawSpeed(), 0.0);
        QVERIFY(r.callsLike("gimbalStop") >= 1);
        // Shift is faster.
        QTest::keyPress(r.win.get(), Qt::Key_Up, Qt::ShiftModifier);
        QTRY_VERIFY(std::abs(r.fake->pitchSpeed()) > Jogger::kSpeed);
        QTest::keyRelease(r.win.get(), Qt::Key_Up, Qt::ShiftModifier);
        QTRY_COMPARE(r.fake->pitchSpeed(), 0.0);
    }

    void heldMovesStopOnFocusLoss()
    {
        Rig r;
        r.connected();
        r.win->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(r.win.get()));
        Jogger *j = r.win->aimCard()->jogger();
        j->setHoldDelayMs(80);
        // An arrow button held, then another window takes focus: it stops.
        QPushButton *right = r.win->aimCard()->arrowButton(3);
        QTest::mousePress(right, Qt::LeftButton);
        QTRY_VERIFY(r.client->isGimbalMoving());
        QWidget other;
        other.resize(100, 100);
        other.show();
        other.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&other));
        QTRY_VERIFY(!r.client->isGimbalMoving());
        QTRY_COMPARE(r.fake->yawSpeed(), 0.0);
        QTest::mouseRelease(right, Qt::LeftButton);
        other.hide();
        r.win->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(r.win.get()));
        // The arrow button: held moves, released stops.
        QTest::mousePress(right, Qt::LeftButton);
        QTRY_VERIFY(r.client->isGimbalMoving());
        QTest::mouseRelease(right, Qt::LeftButton);
        QVERIFY(!r.client->isGimbalMoving());

        // The pad: speed grows with the distance from the centre; letting go,
        // losing focus or hiding stops it.
        r.openPage(SettingsPanel::MovementPage);
        JogPad *pad = r.panel()->jogPad();
        QVERIFY(pad->isVisible());
        QCOMPARE(pad->vectorAt(QRectF(pad->rect()).center()), QPointF());
        const QPointF nearRight = pad->vectorAt(QPointF(pad->width() * 0.7, pad->height() / 2.0));
        const QPointF farRight = pad->vectorAt(QPointF(pad->width() - 2, pad->height() / 2.0));
        QVERIFY(nearRight.x() > 0 && farRight.x() > nearRight.x());
        QVERIFY(pad->vectorAt(QPointF(pad->width() / 2.0, 2)).y() > 0.9);  // the top is up
        QTest::mousePress(pad, Qt::LeftButton, {}, QPoint(pad->width() - 4, pad->height() / 2));
        QVERIFY(r.client->isGimbalMoving());
        QTRY_VERIFY(std::abs(r.fake->yawSpeed()) > 40);
        QTest::mouseRelease(pad, Qt::LeftButton, {}, QPoint(pad->width() - 4, pad->height() / 2));
        QVERIFY(!r.client->isGimbalMoving());
        QTRY_COMPARE(r.fake->yawSpeed(), 0.0);
        QTest::mousePress(pad, Qt::LeftButton, {}, QPoint(pad->width() / 2, 4));
        QVERIFY(r.client->isGimbalMoving());
        r.panel()->closeButton()->setFocus();  // focus leaves the pad
        QVERIFY(!r.client->isGimbalMoving());
        QTest::mousePress(pad, Qt::LeftButton, {}, QPoint(4, pad->height() / 2));
        QVERIFY(r.client->isGimbalMoving());
        r.win->setSettingsOpen(false);  // the pad goes out of view
        QVERIFY(!r.client->isGimbalMoving());
        QTRY_COMPARE(r.fake->yawSpeed(), 0.0);
    }

    // The worker stops the camera on its own (here: the tilt limit). The UI's
    // hold ends with it: the key still being held does not restart the move,
    // and letting it go later sends nothing more. While moving, a second
    // direction adds to the first; dragging on the pad changes the speed.
    void workerStopEndsTheHoldAndMovesCombine()
    {
        Rig r({}, {1280, 840}, TrackMode::Off, [](FakeBackend &f, CameraClient &) {
            CameraState t = f.truth();
            t.pitch = 45;
            f.setTruth(t);
        });
        r.connected();
        r.win->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(r.win.get()));
        Jogger *j = r.win->aimCard()->jogger();
        j->setHoldDelayMs(60);
        QSignalSpy moving(j, &Jogger::movingChanged);
        QTest::keyPress(r.win.get(), Qt::Key_Down);
        QTRY_VERIFY(r.fake->pitchSpeed() > 0);
        QTRY_VERIFY_WITH_TIMEOUT(!r.client->isGimbalMoving(), 3000);
        QCOMPARE(r.fake->pitchSpeed(), 0.0);
        QVERIFY(!j->isHeld());
        QVERIFY(r.fake->truth().pitch <= kPitchMax + 0.5);
        QVERIFY(r.win->messageLabel()->text().contains(QStringLiteral("sleep gesture")));
        QVERIFY(!moving.isEmpty() && !moving.last().at(0).toBool());
        r.fake->clearCalls();
        QTest::qWait(200);
        QTest::keyRelease(r.win.get(), Qt::Key_Down);
        QTest::qWait(100);
        QCOMPARE(r.callsLike("gimbalSpeed"), 0);
        QCOMPARE(r.callsLike("aim"), 0);

        // Two directions at once, then let go of both.
        QTest::keyPress(r.win.get(), Qt::Key_Left);
        QTRY_VERIFY(r.fake->yawSpeed() != 0.0);
        QTest::keyPress(r.win.get(), Qt::Key_Up);
        QTRY_VERIFY(r.fake->pitchSpeed() < 0);
        QVERIFY(r.fake->yawSpeed() != 0.0);
        QTest::keyRelease(r.win.get(), Qt::Key_Left);
        QTRY_COMPARE(r.fake->yawSpeed(), 0.0);
        QVERIFY(r.client->isGimbalMoving());
        QTest::keyRelease(r.win.get(), Qt::Key_Up);
        QVERIFY(!r.client->isGimbalMoving());
        QTRY_COMPARE(r.fake->pitchSpeed(), 0.0);

        // The pad: dragging toward the centre slows it, into the centre stops it.
        r.openPage(SettingsPanel::MovementPage);
        JogPad *pad = r.panel()->jogPad();
        const int cy = pad->height() / 2;
        QTest::mousePress(pad, Qt::LeftButton, {}, QPoint(pad->width() - 4, cy));
        QTRY_VERIFY(std::abs(r.fake->yawSpeed()) > 40);
        auto drag = [pad](QPoint at) {
            QMouseEvent e(QEvent::MouseMove, at, pad->mapToGlobal(at), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(pad, &e);
        };
        drag(QPoint(pad->width() * 3 / 4, cy));
        QTRY_VERIFY(std::abs(r.fake->yawSpeed()) > 0 && std::abs(r.fake->yawSpeed()) < 30);
        QVERIFY(!pad->grab().isNull());  // paints the hold (line, knob, speed)
        drag(QPoint(pad->width() / 2, cy));
        QVERIFY(!r.client->isGimbalMoving());
        QTRY_COMPARE(r.fake->yawSpeed(), 0.0);
        QTest::mouseRelease(pad, Qt::LeftButton, {}, QPoint(pad->width() / 2, cy));
        QVERIFY(!r.client->isGimbalMoving());
    }

    // ---- camera presets and start position -------------------------------------------

    void cameraPresetsSaveRenameDeleteAndUndo()
    {
        Rig r;
        r.connected();
        r.openPage(SettingsPanel::MovementPage);
        CameraPresetsCard *card = r.panel()->presetsCard();
        QCOMPARE(card->note()->text(), SettingsPanel::storedNote());
        QVERIFY(card->hint()->text().contains(QStringLiteral("this app keeps them on this computer")));
        QCOMPARE(card->goButton(0)->text(), QStringLiteral("1 · Empty"));
        QVERIFY(!card->goButton(0)->isEnabled());
        QVERIFY(!card->renameButton(0)->isEnabled());

        // Save into an empty slot: pending, then confirmed; Undo empties it again.
        card->saveButton(0)->click();
        QVERIFY(card->goButton(0)->property("pending").toBool());
        QCOMPARE(card->status()->text(), QStringLiteral("Saving in the camera…"));
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldPresets));
        QTRY_VERIFY(!card->goButton(0)->property("pending").toBool());
        QCOMPARE(card->goButton(0)->text(), QStringLiteral("1 · No name"));
        QVERIFY(r.win->messageAction()->isVisible());
        QCOMPARE(r.win->messageAction()->text(), QStringLiteral("Undo"));
        r.win->messageAction()->click();
        QTRY_COMPARE(r.client->cameraPresets().size(), 0);
        QTRY_COMPARE(card->goButton(0)->text(), QStringLiteral("1 · Empty"));

        // Save, rename inline (no dialog), Esc cancels a rename without closing the panel.
        card->saveButton(0)->click();
        QTRY_COMPARE(r.client->cameraPresets().size(), 1);
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldPresets));
        const CameraPreset saved = r.client->cameraPresets().first();
        card->renameButton(0)->click();
        QVERIFY(card->nameEdit(0)->isVisible());
        QVERIFY(!card->goButton(0)->isVisible());
        QVERIFY(!QApplication::activeModalWidget());
        QTest::keyClicks(card->nameEdit(0), QStringLiteral("Desk T"));  // T would toggle tracking as a window key
        shot(r.win.get(), "rename-inline");
        QTest::keyClick(card->nameEdit(0), Qt::Key_Escape);
        QVERIFY(!card->nameEdit(0)->isVisible());
        QVERIFY(r.win->settingsOpen());
        QCOMPARE(r.callsLike("setTrackMode"), 0);
        QCOMPARE(card->goButton(0)->text(), QStringLiteral("1 · No name"));
        card->renameButton(0)->click();
        card->nameEdit(0)->clear();
        QTest::keyClicks(card->nameEdit(0), QStringLiteral("Desk"));
        QTest::keyClick(card->nameEdit(0), Qt::Key_Return);
        QTRY_COMPARE(card->goButton(0)->text(), QStringLiteral("1 · Desk"));
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldPresets));
        QTest::keyClick(r.win.get(), Qt::Key_Z, Qt::ControlModifier);  // Ctrl+Z undoes the rename
        QTRY_COMPARE(card->goButton(0)->text(), QStringLiteral("1 · No name"));
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldPresets));
        card->renameButton(0)->click();
        card->nameEdit(0)->setText(QStringLiteral("Desk"));
        card->renameButton(0)->click();  // "OK"
        QTRY_COMPARE(card->goButton(0)->text(), QStringLiteral("1 · Desk"));
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldPresets));

        // Save over it from somewhere else; Undo puts the old position back exactly.
        r.client->aim(-40, 12);
        QTRY_VERIFY(std::abs(r.fake->truth().yaw + 40) < 0.1);
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldAim));
        card->saveButton(0)->click();
        QTRY_VERIFY(std::abs(r.client->cameraPresets().first().position.yaw + 40) < 0.5);
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldPresets));
        QCOMPARE(r.client->cameraPresets().first().name, QStringLiteral("Desk"));  // the name stays
        QVERIFY(r.win->undoLast());
        QTRY_VERIFY(std::abs(r.client->cameraPresets().first().position.yaw - saved.position.yaw) < 0.01);
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldPresets));

        // Go there, then delete and undo the delete.
        card->goButton(0)->click();
        QTRY_VERIFY(r.callsLike("gotoPreset") >= 1);
        card->deleteButton(0)->click();
        QTRY_COMPARE(card->goButton(0)->text(), QStringLiteral("1 · Empty"));
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldPresets));
        QVERIFY(r.win->undoLast());
        QTRY_COMPARE(card->goButton(0)->text(), QStringLiteral("1 · Desk"));
        QVERIFY(!r.win->undoLast());  // nothing more

        // A failure is said in the card, in red.
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldPresets));
        r.fake->failNextCalls(1, -3);
        card->saveButton(1)->click();
        QTRY_VERIFY(card->status()->property("error").toBool());
        QVERIFY(card->status()->isVisible());
    }

    void startPositionIsStoredInTheCameraAndUndoable()
    {
        Rig r;
        r.connected();
        r.openPage(SettingsPanel::MovementPage);
        StartPositionCard *card = r.panel()->startCard();
        QCOMPARE(card->note()->text(), SettingsPanel::storedNote());
        QTRY_COMPARE(card->value()->text(), QStringLiteral("Pan 0°, tilt 0°, 1.0×"));
        const GimbalPosition before = *r.client->bootPosition();
        r.client->aim(30, -10);
        QTRY_VERIFY(std::abs(r.fake->truth().yaw - 30) < 0.1);
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldAim));
        card->setButton()->click();
        QVERIFY(card->value()->property("pending").toBool());
        QCOMPARE(card->hint()->text(), QStringLiteral("Saving in the camera…"));
        QVERIFY(r.win->messageLabel()->text().contains(QStringLiteral("in the camera")));
        QCOMPARE(r.win->messageAction()->text(), QStringLiteral("Undo"));
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldBootPosition));
        QTRY_COMPARE(card->value()->text(), QStringLiteral("Pan 30°, tilt −10°, 1.4×"));
        QVERIFY(!card->value()->property("pending").toBool());
        r.win->messageAction()->click();
        QTRY_VERIFY(r.client->bootPosition() && *r.client->bootPosition() == before);
        // Go there.
        card->goButton()->click();
        QTRY_VERIFY(std::abs(r.fake->truth().yaw) < 0.1);
        // Reset is undoable too.
        r.client->setBootPosition({-15, 5, 2.0});
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldBootPosition));
        card->resetButton()->click();
        QTRY_COMPARE(card->value()->text(), QStringLiteral("Pan 0°, tilt 0°, 1.0×"));
        QTest::keyClick(r.win.get(), Qt::Key_Z, Qt::ControlModifier);
        QTRY_COMPARE(card->value()->text(), QStringLiteral("Pan −15°, tilt 5°, 2.0×"));
        // A refusal is said in the card.
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldBootPosition));
        r.fake->ignoreCalls(QStringLiteral("setBootPosition"));
        card->setButton()->click();
        QTRY_VERIFY_WITH_TIMEOUT(card->hint()->property("error").toBool(), 3000);
        QVERIFY(card->hint()->text().contains(QStringLiteral("start position")));
    }

    void storedSettingsAreLabelled()
    {
        Rig r;
        r.connected();
        for (Control c : {Control::BootMode, Control::AutoSleep, Control::SleepMicrophone, Control::AudioAutoGain,
                          Control::SleepBackground, Control::SleepBackgroundMirror, Control::VoiceHiTiny,
                          Control::VoiceLanguage, Control::VoiceZoomFactor})
            QVERIFY2(r.panel()->sectionOf(c)->note()->text() == SettingsPanel::storedNote(), qPrintable(controlSpec(c).key));
        // Picture settings are not labelled as stored (nothing says they persist).
        QVERIFY(r.panel()->sectionOf(Control::Brightness)->note()->text().isEmpty());
        r.openPage(SettingsPanel::DevicePage);
        QVERIFY(r.panel()->sectionOf(Control::BootMode)->note()->isVisible());
        // The camera's own identity is shown.
        auto sawSerial = [&r]() {
            for (QLabel *l : r.panel()->findChildren<QLabel *>())
                if (l->text().contains(QStringLiteral("FAKE00000000001"))) return true;
            return false;
        };
        QTRY_VERIFY(sawSerial());
    }

    // A change to a setting the camera stores can be undone, like a preset.
    void storedSettingChangesAreUndoable()
    {
        Rig r;
        r.connected();
        const std::optional<int> sleep0 = r.truth(Control::AutoSleep);
        const std::optional<int> hiTiny0 = r.truth(Control::VoiceHiTiny);
        QVERIFY(sleep0 && hiTiny0);
        // A switch in a stored section: Undo puts the camera's old value back.
        ControlRow *voice = r.open(Control::VoiceHiTiny);
        voice->toggle()->click();
        QTRY_COMPARE(r.truth(Control::VoiceHiTiny), std::optional<int>(1 - *hiTiny0));
        QVERIFY(r.win->messageAction()->isVisible());
        QCOMPARE(r.win->messageAction()->text(), QStringLiteral("Undo"));
        QVERIFY(r.win->messageLabel()->text().contains(QStringLiteral("in the camera")));
        r.win->messageAction()->click();
        QTRY_COMPARE(r.truth(Control::VoiceHiTiny), hiTiny0);
        // A list (sleep timer) and Ctrl+Z.
        QTRY_VERIFY(!r.client->isPending(Control::VoiceHiTiny));
        ControlRow *sleep = r.open(Control::AutoSleep);
        const int other = sleep->combo()->findData(600);
        QVERIFY(other >= 0);
        sleep->combo()->setCurrentIndex(other);
        emit sleep->combo()->activated(other);
        QTRY_COMPARE(r.truth(Control::AutoSleep), std::optional<int>(600));
        QTRY_VERIFY(!r.client->isPending(Control::AutoSleep));
        QVERIFY(r.win->undoLast());
        QTRY_COMPARE(r.truth(Control::AutoSleep), sleep0);
        // Settings that are not stored need no Undo (the row has Reset).
        QTRY_VERIFY(!r.client->isPending(Control::AutoSleep));
        r.open(Control::Brightness)->slider()->setValue(80);
        QTRY_COMPARE(r.truth(Control::Brightness), std::optional<int>(80));
        QVERIFY(!r.win->undoLast());
    }

    // Undo of a camera change goes to the camera it was made on: after the
    // camera is unplugged (and maybe another plugged in) there is nothing to
    // undo, and nothing is written.
    void cameraUndoDoesNotOutliveTheConnection()
    {
        Rig r;
        r.connected();
        r.openPage(SettingsPanel::MovementPage);
        CameraPresetsCard *card = r.panel()->presetsCard();
        card->saveButton(0)->click();
        QTRY_COMPARE(r.client->cameraPresets().size(), 1);
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldPresets));
        QVERIFY(r.win->messageAction()->isVisible());
        r.fake->unplug();
        QTRY_VERIFY(!r.client->isConnected());
        QVERIFY(!r.win->messageAction()->isVisible());
        r.fake->plug();
        r.connected();
        r.fake->clearCalls();
        QVERIFY(!r.win->undoLast());
        QTest::qWait(100);
        QCOMPARE(r.fake->setterCallCount(), 0);
        QCOMPARE(r.client->cameraPresets().size(), 1);
    }

    // ---- layout -------------------------------------------------------------------------

    void settingsKeepThePictureInViewAndNothingClips_data()
    {
        QTest::addColumn<QSize>("size");
        QTest::addColumn<bool>("beside");
        QTest::newRow("520x400 (minimum)") << QSize(520, 400) << false;
        QTest::newRow("600x1000 tall tile") << QSize(600, 1000) << false;
        QTest::newRow("800x600") << QSize(800, 600) << true;
        QTest::newRow("980x700") << QSize(980, 700) << true;
        QTest::newRow("1280x840") << QSize(1280, 840) << true;
        QTest::newRow("2048x1152") << QSize(2048, 1152) << true;
    }
    void settingsKeepThePictureInViewAndNothingClips()
    {
        QFETCH(QSize, size);
        QFETCH(bool, beside);
        Rig r({}, size);
        r.connected();
        for (int p = 0; p < SettingsPanel::PageCount; ++p) {
            r.openPage(SettingsPanel::Page(p));
            SettingsPanel *panel = r.panel();
            QVERIFY(!r.win->cardsArea()->isVisible());
            QCOMPARE(r.win->arrangement() != MainWindow::Arrangement::Below, beside);
            QCOMPARE(r.win->presetsBar()->isVisible(), beside);
            // The picture stays, at a usable size, and does not overlap the panel.
            PreviewWidget *pv = r.win->previewWidget();
            QVERIFY(pv->isVisible());
            QVERIFY(pv->height() >= MainWindow::kMinPreviewHeight);
            const QRect pvg(pv->mapTo(r.win.get(), QPoint()), pv->size());
            const QRect pg(panel->mapTo(r.win.get(), QPoint()), panel->size());
            QVERIFY(!pvg.intersects(pg));
            QVERIFY(r.win->rect().contains(pg));
            // The tabs and Done fit.
            for (QWidget *w : {static_cast<QWidget *>(panel->tabs()), static_cast<QWidget *>(panel->closeButton())}) {
                const QRect g(w->mapTo(panel, QPoint()), w->size());
                QVERIFY(panel->rect().contains(g));
                QVERIFY(w->width() >= w->minimumSizeHint().width());
            }
            for (int t = 0; t < SettingsPanel::PageCount; ++t) {
                QPushButton *b = panel->tabs()->button(t);
                QVERIFY2(b->width() >= b->fontMetrics().horizontalAdvance(b->text()) + 8, qPrintable(b->text()));
            }
            // No card or row is squeezed or cut sideways; every one can be scrolled to.
            QScrollArea *area = panel->pageArea(SettingsPanel::Page(p));
            const QRect view = area->viewport()->rect();
            for (Card *card : panel->cards(SettingsPanel::Page(p))) {
                const QRect g(card->mapTo(area->viewport(), QPoint()), card->size());
                QVERIFY2(g.left() >= view.left() && g.right() <= view.right(), qPrintable(card->note()->text()));
                QVERIFY(card->geometry().bottom() <= area->widget()->height());
                for (QWidget *w : card->findChildren<QWidget *>()) {
                    if (!w->isVisible() || qobject_cast<QLabel *>(w)) continue;
                    QVERIFY2(w->width() >= std::min(w->minimumSizeHint().width(), w->sizeHint().width()) - 1,
                             qPrintable(QStringLiteral("%1 %2 at %3: %4 < %5")
                                            .arg(w->metaObject()->className(), w->accessibleName())
                                            .arg(size.width())
                                            .arg(w->width())
                                            .arg(w->minimumSizeHint().width())));
                    const QRect wg(w->mapTo(card, QPoint()), w->size());
                    QVERIFY2(card->rect().contains(wg), qPrintable(w->metaObject()->className()));
                }
                for (QLabel *l : card->findChildren<QLabel *>()) {
                    if (!l->isVisible() || l->text().isEmpty()) continue;
                    // Words are never cut: a label is as tall as its text needs.
                    const int need = l->wordWrap() ? l->heightForWidth(l->width()) : l->sizeHint().height();
                    QVERIFY2(l->height() >= need - 1, qPrintable(l->text()));
                    if (!l->wordWrap()) QVERIFY2(l->width() >= l->minimumSizeHint().width() - 1, qPrintable(l->text()));
                }
            }
        }
        // Header: nothing squeezed, the Settings button included.
        for (QWidget *w : r.win->header()->findChildren<QWidget *>(Qt::FindDirectChildrenOnly)) {
            if (!w->isVisible()) continue;
            QVERIFY(r.win->header()->rect().contains(w->geometry()));
            if (auto *b = qobject_cast<QPushButton *>(w)) QVERIFY2(b->width() >= b->sizeHint().width(), qPrintable(b->text()));
        }
        // Closing brings the cards back as they were.
        r.win->setSettingsOpen(false);
        QApplication::processEvents();
        QVERIFY(r.win->cardsArea()->isVisible());
        QVERIFY(r.win->presetsBar()->isVisible());
        QVERIFY(!r.panel()->isVisible());
    }

    void pageIsRememberedAndHelpListsTheKeys()
    {
        QTemporaryDir dir;
        {
            Rig r;
            r.connected();
            r.openPage(SettingsPanel::DevicePage);
            r.settings.sync();
            QCOMPARE(r.settings.value(QStringLiteral("settings/page")).toString(), QStringLiteral("device"));
            QFile::copy(r.settings.fileName(), dir.filePath("keep.ini"));
            bool ctrlComma = false, hold = false;
            for (QLabel *l : r.win->helpSheet()->findChildren<QLabel *>()) {
                ctrlComma = ctrlComma || l->text() == QStringLiteral("Ctrl+,");
                hold = hold || l->text().contains(QStringLiteral("hold"));
            }
            r.win->toggleHelp();
            QApplication::processEvents();
            shot(r.win.get(), "help-sheet");
            r.win->toggleHelp();
            QVERIFY(ctrlComma);
            QVERIFY(hold);
            // The Settings button toggles the panel; it starts closed.
            r.win->setSettingsOpen(false);
            r.win->settingsButton()->click();
            QVERIFY(r.win->settingsOpen());
            QVERIFY(r.win->settingsButton()->isChecked());
            r.panel()->closeButton()->click();
            QVERIFY(!r.win->settingsOpen());
            QVERIFY(!r.win->settingsButton()->isChecked());
        }
        QSettings s(dir.filePath("keep.ini"), QSettings::IniFormat);
        auto b = std::make_unique<FakeBackend>();
        CameraClient client(std::move(b));
        MainWindow win(&client, nullptr, &s);
        QCOMPARE(win.settingsPanel()->page(), SettingsPanel::DevicePage);
        QVERIFY(!win.settingsOpen());
        client.shutdown();
    }

    // ---- zoom and field of view are one thing --------------------------------------

    void zoomAndFieldOfViewAgree()
    {
        Rig r;
        r.connected();
        ZoomCard *z = r.win->zoomCard();
        r.client->setFov(Fov::Narrow65);
        QCOMPARE(z->value()->text(), QStringLiteral("1.45×"));  // shown at once, as pending
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldFov) && !r.client->isPending(CameraClient::FieldZoom));
        QTRY_COMPARE(z->fov()->current(), int(Fov::Narrow65));
        QCOMPARE(z->fovNote()->text(), QStringLiteral("Reads as 1.45× zoom"));
        QTRY_COMPARE(z->value()->text(), QStringLiteral("1.45×"));
        QTRY_COMPARE(r.win->previewWidget()->bottomChip(), QStringLiteral("1.45×"));
        // A zoom afterwards: no view is claimed that the picture does not show.
        r.client->setZoom(2.0);
        QTRY_COMPARE(z->fov()->current(), -1);
        QTRY_COMPARE(z->fovNote()->text(), QStringLiteral("Zoomed in past 65°"));
        r.client->setZoom(1.3);
        QTRY_COMPARE(z->fovNote()->text(), QStringLiteral("Between 78° and 65°"));
        r.client->setZoom(1.1);
        QTRY_COMPARE(z->fovNote()->text(), QStringLiteral("Between 86° and 78°"));
        // Zooming to where a view lands selects that view.
        r.client->setZoom(1.15);
        QTRY_COMPARE(z->fov()->current(), int(Fov::Medium78));
        r.client->setZoom(1.0);
        QTRY_COMPARE(z->fov()->current(), int(Fov::Wide86));
        QTRY_COMPARE(z->fovNote()->text(), QString());
    }
};

QTEST_MAIN(TestSettingsUi)
#include "test_settings_ui.moc"
