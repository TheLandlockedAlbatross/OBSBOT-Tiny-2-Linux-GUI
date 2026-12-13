// Usability fixes from the UI audit. Each test fails on the code before the
// fixes (see the comment on each). Offscreen, fake camera, fake preview.
#include "AimPad.h"
#include "CameraClient.h"
#include "FakeBackend.h"
#include "FakePreviewSource.h"
#include "MainWindow.h"
#include "Panels.h"
#include "PreviewSource.h"
#include "PreviewWidget.h"
#include "SegmentedControl.h"
#include "Theme.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSlider>
#include <QTemporaryDir>
#include <QWheelEvent>
#include <QtTest>
#include <cmath>
#include <qpa/qwindowsysteminterface.h>

using namespace obsbot;

namespace {
double luminance(const QColor &c)
{
    auto ch = [](double v) {
        v /= 255.0;
        return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * ch(c.red()) + 0.7152 * ch(c.green()) + 0.0722 * ch(c.blue());
}
double contrast(const QColor &a, const QColor &b)
{
    const double la = luminance(a), lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}
// The brightest pixel in a widget's rendering: its text colour on a dark button.
QColor brightest(QWidget *w)
{
    const QImage img = w->grab().toImage();
    QColor best(0, 0, 0);
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = img.pixelColor(x, y);
            if (c.lightness() > best.lightness()) best = c;
        }
    return best;
}
bool near(const QColor &a, const QColor &b, int tol = 12)
{
    return std::abs(a.red() - b.red()) <= tol && std::abs(a.green() - b.green()) <= tol &&
           std::abs(a.blue() - b.blue()) <= tol;
}
// How many pixels of the window are the solid accent red.
int accentPixels(const QImage &img)
{
    const QColor a = theme::accent();
    int n = 0;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x)
            if (near(img.pixelColor(x, y), a, 6)) ++n;
    return n;
}
// A real wheel notch through the window system, so Qt propagates it to the
// parent when the widget ignores it (a sent QWheelEvent never propagates).
void wheel(QWidget *w, int dy = -120)
{
    QWidget *top = w->window();
    const QPointF local = w->mapTo(top, QPointF(QRectF(w->rect()).center()));
    QWindowSystemInterface::handleWheelEvent(top->windowHandle(), local, top->mapToGlobal(local), QPoint(),
                                             QPoint(0, dy));
    QCoreApplication::processEvents();
}
// Is any 6x6 block of the image the solid accent red? (Outlines and the
// hollow "pending" dots are 2 px wide and do not count.)
bool hasSolidRed(const QImage &img)
{
    const QColor a = theme::accent();
    const int W = img.width(), H = img.height();
    std::vector<int> run(W, 0);
    for (int y = 0; y < H; ++y) {
        int across = 0;
        for (int x = 0; x < W; ++x) {
            run[x] = near(img.pixelColor(x, y), a, 6) ? run[x] + 1 : 0;
            across = run[x] >= 6 ? across + 1 : 0;
            if (across >= 6) return true;
        }
    }
    return false;
}
}  // namespace

// A preview whose video device is missing while the camera itself answers.
class NoDeviceSource : public PreviewSource {
public:
    using PreviewSource::PreviewSource;
    int opens = 0;

protected:
    void run(bool on) override
    {
        if (on) ++opens;
        setStatus(on ? Status::NoCamera : Status::Off);
    }
};

class TestUx : public QObject {
    Q_OBJECT

    struct Rig {
        QTemporaryDir dir;
        QSettings settings{dir.filePath("s.ini"), QSettings::IniFormat};
        FakeBackend *fake;
        std::unique_ptr<CameraClient> client;
        std::unique_ptr<FakePreviewSource> preview;
        std::unique_ptr<MainWindow> win;

        explicit Rig(FakeBackend::Options o = {}, QSize size = {1280, 840}, TrackMode mode = TrackMode::UpperBody,
                     bool start = true)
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
            client->setControllerTiming(tm);
            preview = std::make_unique<FakePreviewSource>([this]() { return client->state(); });
            win = std::make_unique<MainWindow>(client.get(), preview.get(), &settings);
            win->resize(size);
            win->show();
            if (start) client->start();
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
            QTRY_VERIFY(!client->isPending(CameraClient::FieldMode));
            QApplication::processEvents();
        }
        void key(int k, Qt::KeyboardModifiers m = Qt::NoModifier) { QTest::keyClick(win.get(), Qt::Key(k), m); }
        int callsLike(const QString &prefix) const
        {
            int n = 0;
            for (const QString &c : fake->calls())
                if (c.startsWith(prefix)) ++n;
            return n;
        }
    };

private slots:
    void init()
    {
        QTest::failOnWarning(QRegularExpression(QStringLiteral("^(?!.*No RHI backend).*")));
    }
    void initTestCase() { theme::apply(*qApp); }

    // Finding 1: one wheel notch over "More…" switched to Hand tracking, and over
    // the slider it zoomed, while the person only meant to scroll the cards.
    void wheelScrollsTheCardsNotTheCamera()
    {
        Rig r({}, {600, 440});
        r.connected();
        r.fake->clearCalls();
        QScrollBar *bar = r.win->cardsArea()->verticalScrollBar();
        QVERIFY(bar->maximum() > 0);  // the cards scroll at this size
        for (QWidget *w : {static_cast<QWidget *>(r.win->trackingCard()->more()),
                           static_cast<QWidget *>(r.win->zoomCard()->slider())}) {
            r.win->cardsArea()->ensureWidgetVisible(w, 10, 10);
            QApplication::processEvents();
            QCOMPARE(QApplication::widgetAt(w->mapToGlobal(w->rect().center())), w);  // the wheel lands on it
            const int before = bar->value();
            const bool down = before < bar->maximum();
            wheel(w, down ? -120 : 120);
            QVERIFY2(down ? bar->value() > before : bar->value() < before, "the wheel should scroll the cards");
        }
        QTest::qWait(300);
        QCOMPARE(r.callsLike("setTrackMode"), 0);
        QCOMPARE(r.callsLike("setZoom"), 0);
        // With keyboard focus the slider does take the wheel (it is not dead).
        r.win->zoomCard()->slider()->setFocus();
        r.win->cardsArea()->ensureWidgetVisible(r.win->zoomCard()->slider(), 10, 10);
        wheel(r.win->zoomCard()->slider(), 120);
        QTRY_COMPARE(r.callsLike("setZoom"), 1);
    }

    // Finding 2: the switch, the pill and the preview chip said "Tracking on"
    // the moment it was asked for, before the camera did anything.
    void trackingRequestLooksPendingUntilConfirmed()
    {
        FakeBackend::Options o;
        o.modeSwitchMs = 700;
        Rig r(o, {1280, 840}, TrackMode::Off);
        r.connected();
        QTRY_VERIFY(r.win->previewWidget()->overlayTitle().isEmpty());
        r.client->setTrackMode(TrackMode::UpperBody);
        auto *tc = r.win->trackingCard();
        QCOMPARE(tc->toggle()->look(), SwitchButton::Look::Pending);
        QVERIFY(tc->toggle()->text().startsWith(QStringLiteral("Starting upper body")));
        QCOMPARE(tc->framing()->current(), -1);
        QCOMPARE(tc->framing()->pending(), int(TrackMode::UpperBody));
        QVERIFY(r.win->trackingPill()->text().startsWith(QStringLiteral("Starting")));
        QCOMPARE(r.win->previewWidget()->topChipDot(), PreviewWidget::ChipDot::Pending);
        QVERIFY(!r.win->previewWidget()->topChip().startsWith(QStringLiteral("TRACKING")));
        // No solid red anywhere until the camera confirms; the pending look is
        // a dashed red outline.
        QVERIFY(!hasSolidRed(r.win->grab().toImage()));
        QVERIFY(accentPixels(tc->toggle()->grab().toImage()) > 50);

        QTRY_COMPARE_WITH_TIMEOUT(tc->toggle()->look(), SwitchButton::Look::On, 4000);
        QCOMPARE(tc->toggle()->text(), QStringLiteral("Tracking on"));
        QCOMPARE(tc->framing()->current(), int(TrackMode::UpperBody));
        QCOMPARE(tc->framing()->pending(), -1);
        QCOMPARE(r.win->trackingPill()->text(), QStringLiteral("Tracking · Upper body"));
        QCOMPARE(r.win->previewWidget()->topChipDot(), PreviewWidget::ChipDot::Live);
        QCOMPARE(r.win->previewWidget()->topChip(), QStringLiteral("TRACKING · UPPER BODY"));
        QVERIFY(hasSolidRed(r.win->grab().toImage()));  // the switch is solid red now
        QVERIFY(accentPixels(r.win->grab().toImage()) > 500);  // the switch is solid red now
    }

    // Finding 2: the zoom chip on the picture showed the requested zoom while the
    // picture was still at the old one.
    void zoomChipShowsTheCamerasZoom()
    {
        FakeBackend::Options o;
        o.latencyMs = 500;
        Rig r(o);
        r.connected();
        QTRY_COMPARE(r.win->previewWidget()->bottomChip(), QStringLiteral("1.4×"));
        r.client->setZoom(3.0);
        QCOMPARE(r.win->zoomCard()->value()->text(), QStringLiteral("3.0×"));  // the control answers at once
        QCOMPARE(r.win->zoomCard()->note()->text(), QStringLiteral("Zooming…"));
        QCOMPARE(r.win->previewWidget()->bottomChip(), QStringLiteral("1.4×"));  // the picture has not changed
        QTRY_COMPARE_WITH_TIMEOUT(r.win->previewWidget()->bottomChip(), QStringLiteral("3.0×"), 4000);
    }

    // Finding 11: a refusal was only a footer line that vanished; now the
    // tracking card says it until the next tracking request.
    void refusalStaysInTheTrackingCard()
    {
        FakeBackend::Options o;
        o.personInView = false;
        Rig r(o, {1280, 840}, TrackMode::Off);
        r.connected();
        r.client->setTrackMode(TrackMode::FullBody);
        auto *hint = r.win->trackingCard()->hint();
        QTRY_VERIFY_WITH_TIMEOUT(hint->property("error").toBool(), 4000);
        QVERIFY2(hint->text().contains(QStringLiteral("needs to see a person")), qPrintable(hint->text()));
        QCOMPARE(r.win->trackingCard()->toggle()->look(), SwitchButton::Look::Off);
        QTest::qWait(300);
        QVERIFY(hint->property("error").toBool());  // still there
        r.fake->setPersonInView(true);
        r.key(Qt::Key_T);
        QVERIFY(!hint->property("error").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(r.win->trackingCard()->toggle()->look(), SwitchButton::Look::On, 4000);
    }

    // Finding 11: a failed zoom now says so in the zoom card.
    void failedZoomIsShownInTheCard()
    {
        Rig r;
        r.connected();
        r.fake->failNextCalls(1, -3);
        r.client->setZoom(2.5);
        QTRY_COMPARE(r.win->zoomCard()->note()->text(), QStringLiteral("Zoom did not change"));
        QVERIFY(r.win->zoomCard()->note()->property("error").toBool());
        r.client->setZoom(2.0);
        QTRY_VERIFY(!r.win->zoomCard()->note()->property("error").toBool());
    }

    // Finding 3: disabled positions and "Save…" were drawn in the same colour
    // as enabled ones.
    void disabledControlsLookDisabled()
    {
        QColor enabledSlot, enabledSave;
        {
            Rig r;
            r.connected();
            QApplication::processEvents();
            enabledSlot = brightest(r.win->presetsBar()->slotButton(1));
            enabledSave = brightest(r.win->presetsBar()->saveModeButton());
        }
        FakeBackend::Options o;
        o.plugged = false;
        Rig r(o, {1280, 840}, TrackMode::UpperBody, false);
        r.client->setSearchWindowMs(0);
        r.client->start();
        QTRY_COMPARE(r.win->connectionPill()->text(), QStringLiteral("Not connected"));
        auto *slot = r.win->presetsBar()->slotButton(1);
        QVERIFY(!slot->isEnabled());
        const QColor disabledSlot = brightest(slot), disabledSave = brightest(r.win->presetsBar()->saveModeButton());
        QVERIFY2(near(disabledSlot, theme::dim()), qPrintable(disabledSlot.name()));
        QVERIFY2(near(disabledSave, theme::dim()), qPrintable(disabledSave.name()));
        QVERIFY2(near(enabledSlot, theme::muted()), qPrintable(enabledSlot.name()));
        QVERIFY(enabledSave.lightness() > disabledSave.lightness() + 25);
    }

    // Finding 7: no control took keyboard focus, and focus had no ring.
    void tabReachesEveryControlWithAVisibleRing()
    {
        Rig r;
        r.connected();
        r.win->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(r.win.get()));
        // No control has focus at start (no stray ring), and Tab starts at the switch.
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget *>(r.win.get()));
        const QImage unfocused = r.win->trackingCard()->toggle()->grab().toImage();
        QTest::keyClick(r.win.get(), Qt::Key_Tab);
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget *>(r.win->trackingCard()->toggle()));
        auto *tc = r.win->trackingCard();
        auto *zc = r.win->zoomCard();
        QList<QWidget *> want = {tc->toggle(), tc->framing()->button(int(TrackMode::FullBody)), tc->more(),
                                 r.win->aimCard()->arrowButton(0), r.win->aimCard()->recentreButton(),
                                 zc->slider(), zc->autoZoom(), zc->fov()->button(int(Fov::Wide86)),
                                 r.win->presetsBar()->slotButton(1), r.win->presetsBar()->saveModeButton(),
                                 r.win->previewButton(), r.win->mirrorButton(), r.win->powerButton(),
                                 r.win->helpButton()};
        tc->toggle()->setFocus(Qt::TabFocusReason);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget *>(tc->toggle()));
        // The ring: a white edge that was not there before.
        const QImage focused = tc->toggle()->grab().toImage();
        QVERIFY(focused != unfocused);
        QVERIFY(near(focused.pixelColor(focused.width() / 2, 0), QColor(Qt::white), 30) ||
                near(focused.pixelColor(focused.width() / 2, 1), QColor(Qt::white), 30));
        // Selected and focused look different: selection is a light grey fill,
        // focus a white ring. (Both used to be a white outline.)
        QPushButton *sel = tc->framing()->button(int(TrackMode::UpperBody));
        QPushButton *unsel = tc->framing()->button(int(TrackMode::Group));
        QVERIFY(sel->isChecked());
        auto fillOf = [](QWidget *w) { return w->grab().toImage().pixelColor(6, w->height() / 2); };
        QVERIFY2(near(fillOf(sel), theme::muted()), qPrintable(fillOf(sel).name()));
        QVERIFY(fillOf(unsel).lightness() < 60);
        unsel->setFocus(Qt::TabFocusReason);
        QTRY_VERIFY(unsel->hasFocus());
        QVERIFY(fillOf(unsel).lightness() < 60);  // focus does not look selected
        tc->toggle()->setFocus(Qt::TabFocusReason);
        QSet<QWidget *> seen;
        for (int i = 0; i < 80; ++i) {
            seen.insert(QApplication::focusWidget());
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
        }
        // A segmented control is one tab stop: the option that last had focus.
        want.replace(1, unsel);
        for (QWidget *w : want) QVERIFY2(seen.contains(w), qPrintable(w->metaObject()->className() + QStringLiteral(" ") + w->toolTip()));
        // Tab order follows the cards: the switch, then its framing options.
        tc->toggle()->setFocus(Qt::TabFocusReason);
        QTest::keyClick(tc->toggle(), Qt::Key_Tab);
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget *>(unsel));
        tc->framing()->button(int(TrackMode::FullBody))->setFocus(Qt::TabFocusReason);
        // Inside a segmented control the arrow keys reach every option.
        for (int i = 0; i < 3; ++i) QTest::keyClick(QApplication::focusWidget(), Qt::Key_Right);
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget *>(tc->framing()->button(int(TrackMode::Group))));
        zc->fov()->button(int(Fov::Wide86))->setFocus(Qt::TabFocusReason);
        for (int i = 0; i < 2; ++i) QTest::keyClick(QApplication::focusWidget(), Qt::Key_Right);
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget *>(zc->fov()->button(int(Fov::Narrow65))));
        // A focused slider takes the arrow keys (they do not aim the camera).
        r.fake->clearCalls();
        zc->slider()->setFocus(Qt::TabFocusReason);
        const int z0 = zc->slider()->value();
        QTest::keyClick(zc->slider(), Qt::Key_Right);
        QVERIFY(zc->slider()->value() > z0);
        QTest::qWait(200);
        QCOMPARE(r.callsLike("aim"), 0);
        // Space on the focused switch acts on it; T stays a window shortcut.
        tc->toggle()->setFocus(Qt::TabFocusReason);
        QTest::keyClick(tc->toggle(), Qt::Key_Space);
        QTRY_COMPARE(r.fake->truth().mode, TrackMode::Off);
    }

    // Finding 8: a single click on the pad swung the camera there.
    void aimPadClickAloneDoesNotMoveTheCamera()
    {
        Rig r;
        r.connected();
        auto *pad = r.win->aimCard()->pad();
        r.fake->clearCalls();
        QTest::mouseClick(pad, Qt::LeftButton, {}, pad->rect().center() + QPoint(80, 20));
        QTest::qWait(300);
        QCOMPARE(r.callsLike("aim"), 0);
        QCOMPARE(r.callsLike("setTrackMode"), 0);  // tracking stays on
        // A drag moves by the drag; Shift moves a quarter as far.
        const double yaw0 = r.fake->truth().yaw;
        const QPoint start = pad->rect().center();
        const QPointF to = start + QPointF(40, 0);
        const double perPx = 2 * kYawMax / pad->padRect().width();
        QTest::mousePress(pad, Qt::LeftButton, {}, start);
        QMouseEvent move(QEvent::MouseMove, to, pad->mapToGlobal(to), Qt::NoButton, Qt::LeftButton, Qt::ShiftModifier);
        QApplication::sendEvent(pad, &move);
        QTest::mouseRelease(pad, Qt::LeftButton, Qt::ShiftModifier, to.toPoint());
        const double expect = yaw0 + pad->yawSign() * 40 * perPx * AimPad::kFineFactor;
        QTRY_VERIFY2(std::abs(r.fake->truth().yaw - expect) < 1.0,
                     qPrintable(QStringLiteral("%1 vs %2").arg(r.fake->truth().yaw).arg(expect)));
        // Double-click recentres without first aiming at the clicked point.
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldAim));
        r.fake->clearCalls();
        QTest::mouseDClick(pad, Qt::LeftButton, {}, pad->rect().topLeft() + QPoint(30, 30));
        QTRY_COMPARE(r.callsLike("recentre"), 1);
        QCOMPARE(r.callsLike("aim"), 0);
        // The pad covers the camera's real tilt range.
        QCOMPARE(pad->anglesAt(QPointF(pad->width() / 2.0, -100)).y(), kPitchMin);
        QCOMPARE(pad->anglesAt(QPointF(pad->width() / 2.0, 10000)).y(), kPitchMax);
    }

    // Finding 9: Save mode stayed armed for ever and a save could not be undone.
    void saveModeDisarmsAndSavesCanBeUndone()
    {
        Rig r;
        r.connected();
        auto *bar = r.win->presetsBar();
        bar->setArmTimeoutMs(200);
        bar->saveModeButton()->click();
        QVERIFY(bar->isArmed());
        QCOMPARE(bar->slotButton(1)->text(), QStringLiteral("Save to 1"));
        QCOMPARE(bar->slotButton(1)->property("armed").toBool(), true);
        r.key(Qt::Key_Escape);
        QVERIFY(!bar->isArmed());
        QVERIFY(bar->slotButton(1)->text().startsWith(QStringLiteral("1 · ")));

        bar->arm(true);
        QTest::mouseClick(r.win->aimCard()->recentreButton(), Qt::LeftButton);  // a click elsewhere
        QVERIFY(!bar->isArmed());

        bar->arm(true);
        QTRY_VERIFY(!bar->isArmed());  // times out

        // Save over a slot, then undo (button and Ctrl+Z).
        r.key(Qt::Key_1, Qt::ControlModifier);
        const Preset first = PresetStore(&r.settings).get(1);
        QVERIFY(first.set);
        r.client->aim(-30, 10);
        QTRY_VERIFY(std::abs(r.fake->truth().yaw + 30) < 0.1);
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldAim));
        r.key(Qt::Key_1, Qt::ControlModifier);
        QVERIFY(PresetStore(&r.settings).get(1) != first);
        QVERIFY(r.win->messageAction()->isVisible());
        QCOMPARE(r.win->messageAction()->text(), QStringLiteral("Undo"));
        r.win->messageAction()->click();
        QCOMPARE(PresetStore(&r.settings).get(1), first);
        r.key(Qt::Key_2, Qt::ControlModifier);
        r.key(Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(!PresetStore(&r.settings).get(2).set);
        // A name shows on the slot.
        bar->rename(1, QStringLiteral("Desk"));
        QCOMPARE(bar->slotButton(1)->text(), QStringLiteral("1 · Desk"));
    }

    // Finding 10: a bare S put the camera to sleep mid-call.
    void sleepNeedsShiftS()
    {
        Rig r;
        r.connected();
        r.fake->clearCalls();
        r.key(Qt::Key_S);
        QTest::qWait(200);
        QCOMPARE(r.callsLike("setAwake"), 0);
        QVERIFY(r.win->messageLabel()->text().contains(QStringLiteral("Shift+S")));
        r.key(Qt::Key_S, Qt::ShiftModifier);
        QTRY_COMPARE(r.fake->truth().run, RunState::Asleep);
        QTRY_COMPARE(r.win->powerButton()->text(), QStringLiteral("Wake"));
        r.key(Qt::Key_S);  // S wakes
        QTRY_COMPARE(r.fake->truth().run, RunState::Awake);
    }

    // Finding 10: F while tracking was off started tracking (always full body).
    void nextFramingWhileOffOnlyChoosesTheFraming()
    {
        Rig r({}, {1280, 840}, TrackMode::Off);
        r.connected();
        r.fake->clearCalls();
        const TrackMode before = r.client->preferredFraming();
        r.key(Qt::Key_F);
        QTest::qWait(200);
        QCOMPARE(r.callsLike("setTrackMode"), 0);
        QVERIFY(r.client->preferredFraming() != before);
        QVERIFY(r.win->messageLabel()->text().contains(QStringLiteral("T will start")));
        r.key(Qt::Key_T);
        QTRY_COMPARE(r.fake->truth().mode, r.client->preferredFraming());
    }

    // Finding 12: asleep still showed "Tracking · Upper body" in solid red.
    void asleepIsNotShownAsTracking()
    {
        Rig r;
        r.connected();
        r.key(Qt::Key_S, Qt::ShiftModifier);
        QTRY_COMPARE(r.fake->truth().run, RunState::Asleep);
        QTRY_COMPARE(r.win->trackingPill()->text(), QStringLiteral("Upper body (paused)"));
        QCOMPARE(r.win->trackingPill()->property("tone").toString(), QString());
        QVERIFY(r.win->trackingCard()->toggle()->look() != SwitchButton::Look::On);
        QCOMPARE(accentPixels(r.win->grab().toImage()), 0);
        // The overlay offers the one thing to do.
        QVERIFY(r.win->previewWidget()->overlayButton()->isVisible());
        r.win->previewWidget()->overlayButton()->click();
        QTRY_COMPARE(r.fake->truth().run, RunState::Awake);
    }

    // Finding 6: red marked selections, toggles and the slider too. Now, with
    // tracking off, nothing on screen is solid red.
    void redOnlyMeansTracking()
    {
        Rig r({}, {1280, 840}, TrackMode::Off);
        r.connected();
        r.client->setFov(Fov::Narrow65);
        r.client->setAutoZoom(true);
        QTRY_VERIFY(!r.client->isPending(CameraClient::FieldFov));
        QTRY_VERIFY(r.win->zoomCard()->fov()->button(int(Fov::Narrow65))->isChecked());
        QTRY_VERIFY(r.win->previewWidget()->overlayTitle().isEmpty());
        QCOMPARE(accentPixels(r.win->grab().toImage()), 0);
    }

    // Finding 4: the preview held the video with nothing saying so, and a busy
    // video had no way to try again but P twice.
    void videoStatesAreShownWithAWayOut()
    {
        Rig r;
        r.connected();
        QTRY_VERIFY(r.win->previewWidget()->hasFrame());
        QVERIFY(r.preview->holdsVideo());
        QVERIFY(r.win->previewWidget()->bottomRightChip().contains(QStringLiteral("has the video")));
        QTRY_VERIFY(!r.win->previewWidget()->drawnBottomRightChip().isEmpty());
        QVERIFY(r.win->previewButton()->toolTip().contains(QStringLiteral("using the camera's video")));

        r.preview->setBusy(true);
        r.preview->retry();
        QTRY_COMPARE(r.win->previewWidget()->overlayTitle(), QStringLiteral("Another app is using the video"));
        QVERIFY(r.win->previewWidget()->overlayIsProblem());
        QPushButton *b = r.win->previewWidget()->overlayButton();
        QVERIFY(b->isVisible());
        QCOMPARE(b->text(), QStringLiteral("Try again"));
        QVERIFY(r.win->previewWidget()->bottomRightChip().isEmpty());
        r.preview->setBusy(false);
        const int opens = r.preview->openCount();
        b->click();
        QCOMPARE(r.preview->openCount(), opens + 1);
        QTRY_VERIFY(r.win->previewWidget()->overlayTitle().isEmpty());

        // Preview off: a button brings it back (finding 15).
        r.key(Qt::Key_P);
        QCOMPARE(r.win->previewButton()->text(), QStringLiteral("Preview off"));
        QCOMPARE(b->text(), QStringLiteral("Show preview (P)"));
        QVERIFY(!r.win->previewWidget()->overlayIsProblem());
        b->click();
        QVERIFY(r.win->previewButton()->isChecked());
        QTRY_VERIFY(r.win->previewWidget()->overlayTitle().isEmpty());
    }

    // The camera plugged in but not answering says so plainly.
    void notRespondingIsShown()
    {
        Rig r({}, {1280, 840}, TrackMode::UpperBody, false);
        r.client->setStuckTimeoutMs(300);
        r.client->start();
        r.connected();
        r.fake->setLatency(2500);
        r.client->setZoom(3.0);
        QTRY_COMPARE_WITH_TIMEOUT(r.win->connectionPill()->text(), QStringLiteral("Not responding"), 2500);
        QCOMPARE(r.win->previewWidget()->overlayTitle(), QStringLiteral("The camera is not answering"));
        QVERIFY(r.win->windowTitle().contains(QStringLiteral("Not responding")));
        // Its last word is not shown as "tracking now".
        QVERIFY(r.win->trackingPill()->isHidden());
        QCOMPARE(r.win->trackingCard()->toggle()->look(), SwitchButton::Look::Off);
        QVERIFY(!hasSolidRed(r.win->grab().toImage()));
        r.fake->setLatency(0);
        QTRY_COMPARE_WITH_TIMEOUT(r.win->connectionPill()->text(), QStringLiteral("Connected"), 6000);
    }

    // Two matching cameras: the picture may not be the camera being controlled.
    void twoCamerasAreWarned()
    {
        Rig r;
        r.connected();
        QVERIFY(r.win->notice().isEmpty());
        r.preview->setMatchingDevices(2);
        r.preview->retry();
        QTRY_VERIFY(r.win->notice().contains(QStringLiteral("2 OBSBOT cameras")));
        // It stays in view under the header, whatever passing message is up.
        r.win->showMessage(QStringLiteral("Saved position 2."), false);
        QVERIFY(r.win->noticeBar()->isVisible());
        QVERIFY(r.win->noticeBar()->text().contains(QStringLiteral("2 OBSBOT cameras")));
        QVERIFY(r.win->noticeBar()->y() >= r.win->header()->geometry().bottom());
        r.preview->setMatchingDevices(1);
        r.preview->retry();
        QTRY_VERIFY(r.win->noticeBar()->isHidden());
    }

    // Finding 13: "not connected" only said to plug it in.
    void notConnectedGivesTheNextStep()
    {
        FakeBackend::Options o;
        o.plugged = false;
        Rig r(o, {1280, 840}, TrackMode::UpperBody, false);
        r.client->setSearchWindowMs(0);
        r.client->start();
        QTRY_COMPARE(r.win->previewWidget()->overlayTitle(), QStringLiteral("Camera not connected"));
        QVERIFY(r.win->previewWidget()->overlayDetail().contains(QStringLiteral("Already plugged in")));
        QVERIFY(r.win->windowTitle().contains(QStringLiteral("Not connected")));
    }

    // Finding 22: "the camera's video device was not found" gave no next step.
    void noVideoDeviceGivesTheNextStep()
    {
        QTemporaryDir dir;
        QSettings settings(dir.filePath("s.ini"), QSettings::IniFormat);
        auto b = std::make_unique<FakeBackend>(FakeBackend::Options{});
        CameraClient client(std::move(b));
        NoDeviceSource src;
        {
            MainWindow win(&client, &src, &settings);
            win.resize(1280, 840);
            win.show();
            client.start();
            QTRY_VERIFY(client.isConnected());
            QTRY_COMPARE(win.previewWidget()->overlayTitle(), QStringLiteral("No picture"));
            QVERIFY(win.previewWidget()->overlayDetail().contains(QStringLiteral("try another USB port")));
            QPushButton *b2 = win.previewWidget()->overlayButton();
            QVERIFY(b2->isVisible());
            QCOMPARE(b2->text(), QStringLiteral("Try again"));
            const int opens = src.opens;
            b2->click();
            QVERIFY(src.opens > opens);
        }
        client.shutdown(8000);
    }

    // Findings 5 and 17: cards clipped near the layout switch, a gap in one
    // column, scrolling where everything could fit. At every size: no card is
    // squeezed or cut sideways, every card can be scrolled to, the tracking
    // switch is in view, the picture keeps a usable size, the header fits.
    void layoutDoesNotClip_data()
    {
        QTest::addColumn<QSize>("size");
        QTest::addColumn<bool>("allVisible");  // everything fits without scrolling
        QTest::newRow("600x440") << QSize(600, 440) << false;
        QTest::newRow("520x400 (minimum)") << QSize(520, 400) << false;
        QTest::newRow("800x600") << QSize(800, 600) << false;
        QTest::newRow("979x700") << QSize(979, 700) << true;
        QTest::newRow("980x700") << QSize(980, 700) << true;
        QTest::newRow("1280x840") << QSize(1280, 840) << true;
        QTest::newRow("1600x500") << QSize(1600, 500) << true;
        QTest::newRow("1920x1080") << QSize(1920, 1080) << true;
        QTest::newRow("600x1000 tall tile") << QSize(600, 1000) << false;
        QTest::newRow("700x1300 tall tile") << QSize(700, 1300) << true;
        QTest::newRow("540x1400 narrow tall tile") << QSize(540, 1400) << true;
    }
    void layoutDoesNotClip()
    {
        QFETCH(QSize, size);
        QFETCH(bool, allVisible);
        Rig r({}, size);
        r.connected();
        QApplication::processEvents();
        QCOMPARE(r.win->size(), size.expandedTo(QSize(MainWindow::kMinWidth, MainWindow::kMinHeight)));
        QScrollArea *area = r.win->cardsArea();
        QWidget *viewport = area->viewport();
        const QRect view = viewport->rect();
        for (QWidget *card : {static_cast<QWidget *>(r.win->trackingCard()), static_cast<QWidget *>(r.win->aimCard()),
                              static_cast<QWidget *>(r.win->zoomCard())}) {
            const QRect g(card->mapTo(viewport, QPoint(0, 0)), card->size());
            QVERIFY2(card->width() >= card->minimumSizeHint().width(), qPrintable(card->metaObject()->className()));
            QVERIFY2(g.left() >= view.left() && g.right() <= view.right(),
                     qPrintable(QStringLiteral("%1 cut sideways").arg(card->metaObject()->className())));
            QVERIFY(card->geometry().bottom() <= area->widget()->height());  // reachable
            if (allVisible)
                QVERIFY2(view.contains(g), qPrintable(QStringLiteral("%1 not fully visible").arg(card->metaObject()->className())));
        }
        if (allVisible) QCOMPARE(area->verticalScrollBar()->maximum(), 0);
        // One column: cards stack top-down with the normal gap (no floating gaps).
        if (r.win->cardColumns() == 1) {
            const int gap = r.win->aimCard()->y() - r.win->trackingCard()->geometry().bottom();
            QVERIFY2(gap <= 14, qPrintable(QString::number(gap)));
        }
        const QRect sw(r.win->trackingCard()->toggle()->mapTo(viewport, QPoint(0, 0)),
                       r.win->trackingCard()->toggle()->size());
        QVERIFY2(view.contains(sw), "the tracking switch must be in view without scrolling");
        QVERIFY(r.win->previewWidget()->height() >= MainWindow::kMinPreviewHeight);
        // Header: nothing squeezed below its natural size or outside the header.
        for (QWidget *w : r.win->header()->findChildren<QWidget *>(Qt::FindDirectChildrenOnly)) {
            if (!w->isVisible()) continue;
            QVERIFY2(r.win->header()->rect().contains(w->geometry()), qPrintable(w->objectName() + w->toolTip()));
            if (qobject_cast<QPushButton *>(w) || qobject_cast<QLabel *>(w))
                QVERIFY2(w->width() >= w->sizeHint().width(),
                         qPrintable(QStringLiteral("%1 squeezed: %2 < %3")
                                        .arg(qobject_cast<QPushButton *>(w) ? qobject_cast<QPushButton *>(w)->text()
                                                                            : qobject_cast<QLabel *>(w)->text())
                                        .arg(w->width())
                                        .arg(w->sizeHint().width())));
        }
        for (int s = 1; s <= PresetStore::kSlots; ++s)
            QVERIFY(r.win->presetsBar()->slotButton(s)->width() >= 40);
    }

    // Finding 16: the shortcut sheet lived inside the picture and pushed the
    // cards down when opened at small sizes.
    void helpSheetFloatsOverTheWindow()
    {
        Rig r({}, {600, 440});
        r.connected();
        const int previewH = r.win->previewWidget()->height();
        r.key(Qt::Key_F1);
        QVERIFY(r.win->helpVisible());
        QApplication::processEvents();
        QCOMPARE(r.win->previewWidget()->height(), previewH);
        QVERIFY(r.win->centralWidget()->rect().contains(r.win->helpSheet()->geometry()));
        r.key(Qt::Key_Escape);
        QVERIFY(!r.win->helpVisible());
    }

    // Findings 18, 19, 20.
    void smallerStateDetails()
    {
        Rig r;
        r.connected();
        QCOMPARE(r.win->zoomCard()->autoZoom()->checkState(), Qt::PartiallyChecked);
        QVERIFY(r.win->zoomCard()->autoNote()->text().startsWith(QStringLiteral("Unknown")));
        QCOMPARE(r.win->windowTitle(), QStringLiteral("OBSBOT · Tracking: Upper body"));
        // Status pills are words with a dot, not bordered buttons.
        QVERIFY(!theme::styleSheet().contains(QRegularExpression(
            QStringLiteral("QLabel\\[role=\"pill\"\\]\\s*\\{[^}]*border:"))));
        r.key(Qt::Key_T);
        QTRY_COMPARE(r.win->windowTitle(), QStringLiteral("OBSBOT · Manual"));
    }

    // Finding 21: a click on the zoom track jumps there (it used to step 0.1x).
    void sliderClickJumps()
    {
        Rig r;
        r.connected();
        QSlider *s = r.win->zoomCard()->slider();
        QStyleOptionSlider opt;
        opt.initFrom(s);
        opt.orientation = Qt::Horizontal;
        opt.minimum = s->minimum();
        opt.maximum = s->maximum();
        const QRect groove = s->style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderGroove, s);
        QTest::mouseClick(s, Qt::LeftButton, {}, QPoint(groove.left() + groove.width() * 3 / 4, s->height() / 2));
        QVERIFY2(std::abs(s->value() - 325) < 25, qPrintable(QString::number(s->value())));
        QTRY_VERIFY(r.fake->truth().zoom > 2.9);
    }

    // Finding 14: contrast of the main pairs, from the theme tokens.
    void themeContrast()
    {
        using namespace theme;
        const QColor white(Qt::white);
        for (const QColor &bgc : {bg(), surface(), surface2()}) {
            QVERIFY(contrast(text(), bgc) >= 7.0);
            QVERIFY(contrast(muted(), bgc) >= 4.5);
            QVERIFY(contrast(accentText(), bgc) >= 4.5);
            QVERIFY2(contrast(dim(), bgc) >= 3.5, qPrintable(QString::number(contrast(dim(), bgc))));
            QVERIFY2(contrast(line(), bgc) >= 3.0 || bgc == surface2(), qPrintable(QString::number(contrast(line(), bgc))));
        }
        QVERIFY(contrast(white, accent()) >= 4.5);
        QVERIFY(contrast(white, accentHover()) >= 4.5);
        QVERIFY(contrast(track(), surface()) >= 2.0);
        QVERIFY(contrast(bg(), text()) >= 7.0);  // the white "Wake" and overlay buttons
        QVERIFY(contrast(focus(), surface()) >= 7.0);
    }
};

QTEST_MAIN(TestUx)
#include "test_ux.moc"
