// The window against the fake camera and fake preview, offscreen.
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
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QSlider>
#include <QTemporaryDir>
#include <QtTest>

using namespace obsbot;

class TestMainWindow : public QObject {
    Q_OBJECT

    struct Rig {
        QTemporaryDir dir;
        QString settingsPath;
        QSettings settings;
        FakeBackend *fake;
        std::unique_ptr<CameraClient> client;
        std::unique_ptr<FakePreviewSource> preview;
        std::unique_ptr<MainWindow> win;

        explicit Rig(FakeBackend::Options o = {}, bool start = true, const QString &settingsFile = {})
            : settingsPath(settingsFile.isEmpty() ? dir.filePath("s.ini") : settingsFile),
              settings(settingsPath, QSettings::IniFormat)
        {
            auto b = std::make_unique<FakeBackend>(o);
            fake = b.get();
            client = std::make_unique<CameraClient>(std::move(b));
            CameraController::Timing t;
            t.connectedPollMs = 25;
            t.searchPollMs = 25;
            t.afterCommandMs = 5;
            client->setControllerTiming(t);
            preview = std::make_unique<FakePreviewSource>([this]() { return client->state(); });
            win = std::make_unique<MainWindow>(client.get(), preview.get(), &settings);
            if (settingsFile.isEmpty()) win->resize(1280, 840);  // else: what the file says
            win->show();
            if (start) client->start();
        }
        ~Rig()
        {
            win.reset();
            preview.reset();
            client->shutdown();
        }
        void connected()
        {
            QTRY_VERIFY(client->isConnected());
            QApplication::processEvents();
        }
        void key(int k, Qt::KeyboardModifiers m = Qt::NoModifier)
        {
            QTest::keyClick(win.get(), Qt::Key(k), m);
        }
    };

private slots:
    void init()
    {
        // Any Qt warning fails, except Qt Multimedia's note that offscreen
        // runs have no GPU for frame conversion.
        QTest::failOnWarning(QRegularExpression(QStringLiteral("^(?!.*No RHI backend).*")));
    }
    void initTestCase()
    {
        theme::apply(*qApp);
        QVERIFY(!theme::styleSheet().isEmpty());
        QVERIFY(!theme::styleSheet().contains(QLatin1Char('@')));
    }

    void windowIsUpBeforeTheCameraIsFound()
    {
        FakeBackend::Options o;
        o.detectDelayMs = 400;
        Rig r(o);
        QVERIFY(r.win->isVisible());
        QCOMPARE(r.win->connectionPill()->text(), QStringLiteral("Looking for camera…"));
        QCOMPARE(r.win->previewWidget()->overlayTitle(), QStringLiteral("Looking for the camera…"));
        QVERIFY(!r.win->trackingCard()->toggle()->isEnabled());
        r.connected();
        QCOMPARE(r.win->connectionPill()->text(), QStringLiteral("Connected"));
        QTRY_COMPARE(r.win->trackingPill()->text(), QStringLiteral("Tracking · Upper body"));
        QCOMPARE(r.win->trackingCard()->toggle()->look(), SwitchButton::Look::On);
        QCOMPARE(r.win->trackingCard()->framing()->current(), int(TrackMode::UpperBody));
        QTRY_VERIFY(r.win->previewWidget()->overlayTitle().isEmpty());
        QVERIFY(r.win->previewWidget()->hasFrame());
        QCOMPARE(r.fake->setterCallCount(), 0);  // connecting changed nothing
    }

    void disconnectedStateIsExplained()
    {
        FakeBackend::Options o;
        o.plugged = false;
        Rig r(o, false);
        r.client->setSearchWindowMs(0);
        r.client->start();
        QTRY_COMPARE(r.win->connectionPill()->text(), QStringLiteral("Not connected"));
        QCOMPARE(r.win->previewWidget()->overlayTitle(), QStringLiteral("Camera not connected"));
        QVERIFY(!r.win->zoomCard()->slider()->isEnabled());
        QVERIFY(!r.win->aimCard()->pad()->isEnabled());
        QVERIFY(!r.win->powerButton()->isEnabled());
        r.key(Qt::Key_T);
        QVERIFY2(r.win->messageLabel()->text().contains("No camera is connected"), qPrintable(r.win->messageLabel()->text()));
        QCOMPARE(r.win->messageLabel()->property("error").toBool(), true);
        r.fake->plug();
        QTRY_COMPARE(r.win->connectionPill()->text(), QStringLiteral("Connected"));
        QTRY_VERIFY(r.win->messageLabel()->text().contains("Camera connected"));
        r.fake->unplug();
        QTRY_VERIFY(r.win->messageLabel()->text().contains("disconnected"));
    }

    void keyboardDrivesTheCamera()
    {
        Rig r;
        r.connected();
        r.key(Qt::Key_T);
        QTRY_COMPARE(r.fake->truth().mode, TrackMode::Off);
        QTRY_COMPARE(r.win->trackingPill()->text(), QStringLiteral("Manual"));
        QCOMPARE(r.win->trackingCard()->toggle()->text(), QStringLiteral("Tracking off"));
        r.key(Qt::Key_T);
        QTRY_COMPARE(r.fake->truth().mode, TrackMode::UpperBody);
        r.key(Qt::Key_F);
        QTRY_COMPARE(r.fake->truth().mode, TrackMode::CloseUp);

        r.key(Qt::Key_Plus);
        QTRY_VERIFY(std::abs(r.fake->truth().zoom - 1.5) < 1e-6);
        r.key(Qt::Key_Minus);
        r.key(Qt::Key_Minus);
        QTRY_VERIFY(std::abs(r.fake->truth().zoom - 1.3) < 1e-6);
        r.key(Qt::Key_0);
        QTRY_COMPARE(r.fake->truth().zoom, 1.0);

        r.key(Qt::Key_V);
        QTRY_COMPARE(r.fake->truth().fov, Fov::Wide86);
        r.key(Qt::Key_A);
        QTRY_COMPARE(r.fake->truth().autoZoom, std::optional<bool>(true));
        QTRY_COMPARE(r.win->zoomCard()->autoZoom()->checkState(), Qt::Checked);

        // Arrow: tracking goes off (visibly) and the camera turns.
        const double yaw0 = r.fake->truth().yaw;
        r.key(Qt::Key_Right);
        QTRY_COMPARE(r.fake->truth().mode, TrackMode::Off);
        QVERIFY(r.win->messageLabel()->text().contains("Tracking is off"));
        QTRY_VERIFY(r.fake->truth().yaw != yaw0);
        const double pitch0 = r.fake->truth().pitch;
        r.key(Qt::Key_Up, Qt::ShiftModifier);  // up = look up = negative pitch on this camera
        QTRY_COMPARE(r.fake->truth().pitch, pitch0 - 10);
        r.key(Qt::Key_Down);
        QTRY_COMPARE(r.fake->truth().pitch, pitch0 - 7);
        r.key(Qt::Key_Left, Qt::ShiftModifier);
        r.key(Qt::Key_Up);
        r.key(Qt::Key_Down, Qt::ShiftModifier);
        r.key(Qt::Key_Right, Qt::ShiftModifier);
        r.key(Qt::Key_C);
        QTRY_COMPARE(r.fake->truth().yaw, 0.0);
        QTRY_COMPARE(r.fake->truth().pitch, 0.0);

        r.key(Qt::Key_S, Qt::ShiftModifier);
        QTRY_COMPARE(r.fake->truth().run, RunState::Asleep);
        QTRY_COMPARE(r.win->previewWidget()->overlayTitle(), QStringLiteral("Camera is asleep"));
        QCOMPARE(r.win->powerButton()->text(), QStringLiteral("Wake"));
        QTRY_VERIFY(!r.win->zoomCard()->slider()->isEnabled());
        r.key(Qt::Key_S);
        QTRY_COMPARE(r.fake->truth().run, RunState::Awake);
        QTRY_COMPARE(r.win->powerButton()->text(), QStringLiteral("Sleep camera"));
    }

    void previewAndHelpToggles()
    {
        Rig r;
        r.connected();
        QTRY_VERIFY(r.win->previewWidget()->hasFrame());
        r.key(Qt::Key_P);
        QVERIFY(!r.win->previewButton()->isChecked());
        QCOMPARE(r.win->previewWidget()->overlayTitle(), QStringLiteral("Preview is off"));
        QVERIFY(!r.preview->isActive());
        QCOMPARE(r.settings.value("preview/on").toBool(), false);
        r.key(Qt::Key_P);
        QVERIFY(r.preview->isActive());
        QTRY_VERIFY(r.win->previewWidget()->overlayTitle().isEmpty());

        const bool mirrored = r.win->previewWidget()->isMirrored();
        const int sign = r.win->aimCard()->pad()->yawSign();
        r.key(Qt::Key_M);
        QCOMPARE(r.win->previewWidget()->isMirrored(), !mirrored);
        QCOMPARE(r.win->aimCard()->pad()->yawSign(), -sign);

        QVERIFY(!r.win->helpVisible());
        r.key(Qt::Key_F1);
        QVERIFY(r.win->helpVisible());
        r.key(Qt::Key_Escape);
        QVERIFY(!r.win->helpVisible());
        r.win->toggleHelp();
        QVERIFY(r.win->helpVisible());
    }

    void busyVideoIsExplained()
    {
        Rig r;
        r.connected();
        r.preview->setBusy(true);
        r.preview->retry();  // the video is (re)opened only on request
        QTRY_COMPARE(r.win->previewWidget()->overlayTitle(), QStringLiteral("Another app is using the video"));
        QVERIFY(!r.win->previewWidget()->hasFrame());
        r.preview->setBusy(false);
        QTest::qWait(200);  // no polling: still no picture
        QCOMPARE(r.win->previewWidget()->overlayTitle(), QStringLiteral("Another app is using the video"));
        r.key(Qt::Key_P);  // off...
        r.key(Qt::Key_P);  // ...and on again retries
        QTRY_VERIFY(r.win->previewWidget()->overlayTitle().isEmpty());
    }

    void positionsSaveAndRecall()
    {
        Rig r;
        r.connected();
        r.key(Qt::Key_2);  // empty
        QVERIFY(r.win->messageLabel()->text().contains("empty"));
        r.key(Qt::Key_2, Qt::ControlModifier);
        QVERIFY(r.win->messageLabel()->text().contains("Saved position 2"));
        QVERIFY(r.win->presetsBar()->slotButton(2)->text().startsWith("2 · 12°"));
        r.client->aim(-40, 20);
        r.client->setZoom(3.0);
        QTRY_COMPARE(r.fake->truth().yaw, -40.0);
        QTRY_COMPARE(r.fake->truth().zoom, 3.0);
        r.key(Qt::Key_2);
        QTRY_COMPARE(r.fake->truth().yaw, 12.0);
        QTRY_COMPARE(r.fake->truth().pitch, -6.0);
        QTRY_COMPARE(r.fake->truth().zoom, 1.4);
        // Save mode button, then a click on a slot.
        r.win->presetsBar()->saveModeButton()->click();
        QVERIFY(r.win->presetsBar()->saveModeButton()->isChecked());
        r.win->presetsBar()->slotButton(3)->click();
        QVERIFY(!r.win->presetsBar()->saveModeButton()->isChecked());
        QVERIFY(r.settings.value("presets/3/set").toBool());
        r.win->presetsBar()->slotButton(3)->click();  // recall
        QVERIFY(r.win->messageLabel()->text().contains("Moving to position 3"));
    }

    void clickingControls()
    {
        Rig r;
        r.connected();
        auto *tc = r.win->trackingCard();
        tc->framing()->button(int(TrackMode::Group))->click();
        QTRY_COMPARE(r.fake->truth().mode, TrackMode::Group);
        tc->more()->setCurrentIndex(tc->more()->findData(int(TrackMode::Desk)));
        emit tc->more()->activated(tc->more()->currentIndex());
        QTRY_COMPARE(r.fake->truth().mode, TrackMode::Desk);
        QTRY_VERIFY(tc->more()->property("active").toBool());
        tc->toggle()->click();
        QTRY_COMPARE(r.fake->truth().mode, TrackMode::Off);

        auto *zc = r.win->zoomCard();
        zc->slider()->setValue(250);
        QTRY_COMPARE(r.fake->truth().zoom, 2.5);
        QTRY_COMPARE(zc->value()->text(), QStringLiteral("2.5×"));
        zc->fov()->button(int(Fov::Narrow65))->click();
        QTRY_COMPARE(r.fake->truth().fov, Fov::Narrow65);
        // The view is a crop the camera reports as zoom: both say the same.
        QTRY_COMPARE(zc->fovNote()->text(), QStringLiteral("Reads as 1.45× zoom"));
        QTRY_COMPARE(zc->value()->text(), QStringLiteral("1.45×"));
        zc->autoZoom()->click();
        QTRY_COMPARE(r.fake->truth().autoZoom, std::optional<bool>(true));

        auto *pad = r.win->aimCard()->pad();
        // Drag from anywhere moves the aim by the drag: from the dot's spot to (30, 15).
        QTRY_VERIFY(r.client->isPending(CameraClient::FieldAim) == false);
        const QPointF from = pad->pointFor(r.fake->truth().yaw, r.fake->truth().pitch);
        const QPointF to = pad->pointFor(30, 15);
        QTest::mousePress(pad, Qt::LeftButton, {}, from.toPoint());
        QMouseEvent move(QEvent::MouseMove, to, pad->mapToGlobal(to), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(pad, &move);
        QTest::mouseRelease(pad, Qt::LeftButton, {}, to.toPoint());
        QTRY_VERIFY(std::abs(r.fake->truth().yaw - 30) < 2.0);
        QTRY_VERIFY(std::abs(r.fake->truth().pitch - 15) < 2.0);
        QTest::mouseDClick(pad, Qt::LeftButton, {}, pad->pointFor(0, 0).toPoint());
        QTRY_COMPARE(r.fake->truth().yaw, 0.0);
        r.win->aimCard()->recentreButton()->click();
        r.win->powerButton()->click();
        QTRY_COMPARE(r.fake->truth().run, RunState::Asleep);
    }

    void aimPadGeometry()
    {
        AimPad pad;
        pad.resize(300, 150);
        pad.setRange(120, 60);
        for (int sign : {1, -1}) {
            pad.setYawSign(sign);
            pad.setPitchSign(-sign);
            const QPointF p = pad.pointFor(45, -20);
            const QPointF a = pad.anglesAt(p);
            QVERIFY(std::abs(a.x() - 45) < 0.01);
            QVERIFY(std::abs(a.y() + 20) < 0.01);
        }
        QCOMPARE(pad.heightForWidth(300), 150);
        pad.setPitchSign(1);
        QCOMPARE(pad.anglesAt(QPointF(-1000, -1000)).y(), 60.0);  // clamped; top = positive when sign is +1
        pad.setPitchSign(-1);
        QCOMPARE(pad.anglesAt(QPointF(-1000, -1000)).y(), -60.0);
    }

    void reflowsWhenResized()
    {
        Rig r;
        r.connected();
        QVERIFY(!r.win->isNarrow());
        r.win->resize(760, 700);
        QApplication::processEvents();
        QVERIFY(r.win->isNarrow());
        r.win->resize(600, 440);
        QApplication::processEvents();
        QVERIFY(r.win->width() >= r.win->minimumWidth());
        QCOMPARE(r.win->minimumWidth(), MainWindow::kMinWidth);
        r.win->resize(1600, 1000);
        QApplication::processEvents();
        QVERIFY(!r.win->isNarrow());
        const QImage img = r.win->grab().toImage();
        QCOMPARE(img.size(), QSize(1600, 1000));
        // The theme is in effect: the window background is near-black.
        const QColor bg = img.pixelColor(img.width() - 5, img.height() / 2);
        QVERIFY2(bg.lightness() < 40, qPrintable(bg.name()));
    }

    void errorsShowInRed()
    {
        Rig r;
        r.connected();
        r.fake->failNextCalls(1, -3);
        r.key(Qt::Key_V);
        QTRY_VERIFY(r.win->messageLabel()->property("error").toBool());
        QVERIFY(r.win->messageLabel()->text().contains("field of view"));
    }

    void uiStaysResponsiveWithSlowCamera()
    {
        FakeBackend::Options o;
        o.latencyMs = 400;
        Rig r(o);
        r.connected();
        // Drag the zoom slider for a while; the UI thread must never stall.
        QElapsedTimer t;
        t.start();
        qint64 worst = 0, last = 0;
        for (int i = 0; i < 120; ++i) {
            r.win->zoomCard()->slider()->setValue(100 + (i * 7) % 300);
            r.win->aimCard()->nudge(i % 2 ? 1 : -1, 0, 1);
            QApplication::processEvents();
            QTest::qWait(5);
            const qint64 now = t.elapsed();
            worst = std::max(worst, now - last);
            last = now;
        }
        QVERIFY2(worst < 150, qPrintable(QStringLiteral("worst UI stall %1 ms").arg(worst)));
        QVERIFY(r.fake->setterCallCount() < 20);  // coalesced, not 240 calls
    }

    void settingsPersist()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath("persist.ini");
        bool mirrored = false;
        QSize closedSize;
        {
            Rig r({}, true, file);
            r.connected();
            mirrored = !r.win->previewWidget()->isMirrored();
            r.key(Qt::Key_M);
            r.key(Qt::Key_P);  // preview off
            r.client->setTrackMode(TrackMode::Group);
            r.win->resize(700, 500);
            QApplication::processEvents();
            closedSize = r.win->size();
            r.win->close();
        }
        // A new window on the same file comes back as it was left.
        FakeBackend::Options o;
        o.plugged = false;  // nothing reported by a camera overrides the saved framing
        Rig r(o, true, file);
        QCOMPARE(r.win->previewWidget()->isMirrored(), mirrored);
        QVERIFY(!r.win->previewButton()->isChecked());
        QVERIFY(!r.preview->isActive());
        QCOMPARE(r.client->preferredFraming(), TrackMode::Group);
        QCOMPARE(r.win->size(), closedSize);
    }

    void corruptSettingsAreSurvived()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath("bad.ini");
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[tracking]\npreferred=99\n[window]\ngeometry=garbage\n[preview]\nmirror=maybe\n"
                "[presets]\n1\\set=true\n1\\yaw=nan\n1\\pitch=abc\n1\\zoom=1e308\n\x01\x02 not ini\n");
        f.close();
        FakeBackend::Options o;
        o.plugged = false;
        Rig r(o, true, file);
        QCOMPARE(r.client->preferredFraming(), TrackMode::FullBody);  // 99 rejected
        QVERIFY(r.win->isVisible());
        QVERIFY(r.win->presetsBar()->slotButton(1)->text().contains("0°"));  // nan/abc clamp to 0
        QVERIFY(r.win->presetsBar()->slotButton(1)->text().contains("4.0×"));
    }

    void fakePictureFollowsState()
    {
        CameraState s;
        s.connected = true;
        s.run = RunState::Awake;
        s.mode = TrackMode::Off;
        s.zoomKnown = true;
        s.zoom = 2;
        s.yaw = 20;
        const QImage a = FakePreviewSource::render(s, QSize(160, 90));
        s.yaw = -20;
        const QImage b = FakePreviewSource::render(s, QSize(160, 90));
        QVERIFY(a != b);
        s.run = RunState::Asleep;
        QCOMPARE(FakePreviewSource::render(s, QSize(16, 9)).pixelColor(1, 1), QColor(6, 6, 7));
    }

    void converterScalesFrames()
    {
        QImage src(1280, 720, QImage::Format_RGB32);
        src.fill(Qt::red);
        const QImage out = FrameConverter::convert(QVideoFrame(src), QSize(640, 640));
        QCOMPARE(out.size(), QSize(640, 360));
        QCOMPARE(FrameConverter::convert(QVideoFrame(src), QSize()).size(), QSize(1280, 720));
        QVERIFY(FrameConverter::convert(QVideoFrame(), QSize(10, 10)).isNull());
        FrameConverter conv;
        QSignalSpy done(&conv, &FrameConverter::done);
        conv.process(QVideoFrame(src), QSize(320, 320), 7);
        QCOMPARE(done.size(), 1);
        QCOMPARE(done.first().at(1).toULongLong(), 7ull);
    }

    void cameraPreviewWithoutCameraSaysSo()
    {
        // A sysfs root with no Tiny 2 in it: no video device qualifies, so
        // nothing is opened (whatever cameras the machine has).
        CameraPreviewSource src(nullptr, QStringLiteral("/nonexistent-sysfs"));
        src.setActive(true);
        QCOMPARE(src.status(), PreviewSource::Status::NoCamera);
        QCOMPARE(src.matchingDevices(), 0);
        QVERIFY(!src.holdsVideo());
        src.setActive(false);
        QCOMPARE(src.status(), PreviewSource::Status::Off);
        QVERIFY(CameraPreviewSource::pickFormat({}).isNull());
    }

    void previewWidgetPaintsTheFrameMirroredOrNot()
    {
        PreviewWidget w;
        w.resize(320, 180);
        QImage img(64, 36, QImage::Format_RGB32);
        img.fill(Qt::blue);
        for (int y = 0; y < 36; ++y)
            for (int x = 0; x < 32; ++x) img.setPixelColor(x, y, Qt::red);  // left half red
        w.setImage(img);
        w.setMirrored(false);
        QImage shot = w.grab().toImage();
        QCOMPARE(shot.pixelColor(80, 90), QColor(Qt::red));
        QCOMPARE(shot.pixelColor(240, 90), QColor(Qt::blue));
        w.setMirrored(true);
        shot = w.grab().toImage();
        QCOMPARE(shot.pixelColor(80, 90), QColor(Qt::blue));
        QCOMPARE(shot.pixelColor(240, 90), QColor(Qt::red));
        // An overlay darkens the picture.
        w.setOverlay("Title", "Detail");
        QVERIFY(w.grab().toImage().pixelColor(240, 20).red() < 128);
        w.clearFrame();
        QVERIFY(!w.hasFrame());
    }
};

QTEST_MAIN(TestMainWindow)
#include "test_mainwindow.moc"
