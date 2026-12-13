// Preview plumbing: camera identity via sysfs, frame dropping, releasing the
// video device, and no polling of a busy device.
#include "FakePreviewSource.h"
#include "PreviewSource.h"
#include "UsbIdentity.h"

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QWidget>
#include <QtTest>
#include <atomic>
#include <thread>

using namespace obsbot;

namespace {
// A sysfs tree: videoN -> USB interface -> USB device with idVendor/idProduct.
void addNode(const QString &root, int n, const QString &vid, const QString &pid)
{
    const QString usb = QStringLiteral("%1/devices/usb1/1-%2").arg(root).arg(n);
    const QString iface = usb + QStringLiteral("/1-%1:1.0").arg(n);
    QVERIFY(QDir().mkpath(iface));
    QFile v(usb + "/idVendor"), p(usb + "/idProduct");
    QVERIFY(v.open(QIODevice::WriteOnly));
    v.write(vid.toLatin1() + "\n");
    QVERIFY(p.open(QIODevice::WriteOnly));
    p.write(pid.toLatin1() + "\n");
    const QString cls = QStringLiteral("%1/class/video4linux/video%2").arg(root).arg(n);
    QVERIFY(QDir().mkpath(cls));
    QVERIFY(QFile::link(iface, cls + "/device"));
}

QVideoFrame frame(int w = 640, int h = 360)
{
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(Qt::green);
    return QVideoFrame(img);
}
}  // namespace

class TestPreview : public QObject {
    Q_OBJECT
private slots:
    void init()
    {
        // Any Qt warning fails, except Qt Multimedia's note that offscreen
        // runs have no GPU for frame conversion.
        QTest::failOnWarning(QRegularExpression(QStringLiteral("^(?!.*No RHI backend).*")));
    }

    void usbIdentityFromSysfs()
    {
        QTemporaryDir dir;
        addNode(dir.path(), 0, "345f", "2131");  // a capture card
        addNode(dir.path(), 2, "3564", "FEF8");  // the Tiny 2 (case does not matter)
        QCOMPARE(usbIdForVideoNode("/dev/video2", dir.path()), QStringLiteral("3564:fef8"));
        QCOMPARE(usbIdForVideoNode("/dev/video0", dir.path()), QStringLiteral("345f:2131"));
        QCOMPARE(usbIdForVideoNode("/dev/video7", dir.path()), QString());
        QCOMPARE(usbIdForVideoNode("/dev/sda", dir.path()), QString());
    }

    void pickByIdentityNotIndexOrName()
    {
        const QHash<QString, QString> ids = {{"/dev/video0", "345f:2131"},
                                             {"/dev/video4", "3564:fef8"},
                                             {"/dev/video12", "3564:fef8"},
                                             {"/dev/video2", ""}};
        auto of = [&](const QString &n) { return ids.value(n); };
        int matches = 0;
        const QStringList order = {"/dev/video12", "/dev/video0", "/dev/video4", "/dev/video2"};
        QCOMPARE(pickVideoNode(order, of, QString::fromLatin1(kTiny2UsbId), &matches), 2);  // video4, lowest number
        QCOMPARE(matches, 2);
        QCOMPARE(pickVideoNode({"/dev/video0", "/dev/video2"}, of, QString::fromLatin1(kTiny2UsbId), &matches), -1);
        QCOMPARE(matches, 0);
    }

    void pipelineDropsInsteadOfQueueing()
    {
        FramePipeline p;
        p.setTarget(QSize(320, 320));
        QSignalSpy images(&p, &FramePipeline::imageReady);
        std::atomic<int> accepted{0};
        // A capture thread offering frames far faster than they convert.
        std::thread capture([&]() {
            const QVideoFrame f = frame();
            for (int i = 0; i < 500; ++i)
                if (p.offer(f)) ++accepted;
        });
        capture.join();
        QVERIFY2(accepted.load() <= 2, qPrintable(QString::number(accepted.load())));  // the rest dropped at once
        QTRY_COMPARE(images.size(), accepted.load());
        QCOMPARE(images.last().at(0).value<QImage>().size(), QSize(320, 180));  // scaled to fit
        QCOMPARE(p.droppedCount(), quint64(500 - accepted.load()));
        // Once converted, the next frame is taken again.
        QVERIFY(p.offer(frame()));
        QTRY_COMPARE(images.size(), accepted.load() + 1);
        QVERIFY(!p.offer(QVideoFrame()));  // invalid frames are not taken
    }

    void pipelineResetDropsFramesInFlight()
    {
        FramePipeline p;
        QSignalSpy images(&p, &FramePipeline::imageReady);
        QVERIFY(p.offer(frame(1920, 1080)));
        p.reset();  // e.g. the preview was turned off meanwhile
        QTest::qWait(300);
        QCOMPARE(images.size(), 0);
        QVERIFY(p.offer(frame()));  // and the gate was released
        QTRY_COMPARE(images.size(), 1);
    }

    void handleOutlivesPipeline()
    {
        std::shared_ptr<FramePipeline::Handle> h;
        {
            FramePipeline p;
            h = p.handle();
            QVERIFY(h->offer(frame()));
        }
        QVERIFY(!h->offer(frame()));  // safe, and dropped
    }

    void busyVideoIsNotPolled()
    {
        FakePreviewSource src([]() {
            CameraState s;
            s.connected = true;
            s.run = RunState::Awake;
            return s;
        });
        QSignalSpy busy(&src, &PreviewSource::videoBusyChanged);
        QSignalSpy holds(&src, &PreviewSource::holdsVideoChanged);
        src.setBusy(true);
        src.setActive(true);
        QVERIFY(src.videoBusy());
        QVERIFY(!src.holdsVideo());
        QCOMPARE(busy.size(), 1);
        QCOMPARE(src.openCount(), 1);
        QTest::qWait(3500);  // the old code retried every 3 s
        QCOMPARE(src.openCount(), 1);
        src.setBusy(false);
        src.retry();  // the user asks
        QCOMPARE(src.openCount(), 2);
        QVERIFY(!src.videoBusy());
        QVERIFY(src.holdsVideo());
        QCOMPARE(busy.size(), 2);
        QCOMPARE(holds.size(), 1);
        QVERIFY(holds.last().at(0).toBool());
    }

    void hiddenOrMinimisedWindowReleasesTheVideo()
    {
        QWidget window;
        FakePreviewSource src([]() {
            CameraState s;
            s.connected = true;
            return s;
        });
        auto *watcher = new PreviewWindowWatcher(&src, &window);
        src.setActive(true);
        QVERIFY(src.isSuspended());  // not shown yet
        QVERIFY(!src.holdsVideo());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(!src.isSuspended());
        QVERIFY(src.holdsVideo());
        window.showMinimized();
        QTRY_VERIFY(src.isSuspended());
        QVERIFY(!src.holdsVideo());
        QVERIFY(src.isActive());  // still wanted: comes back with the window
        window.showNormal();
        QTRY_VERIFY(src.holdsVideo());
        window.hide();
        QVERIFY(!src.holdsVideo());
        window.show();
        QTRY_VERIFY(src.holdsVideo());

        // Busy: retried when the app becomes active again, not before.
        src.setBusy(true);
        src.retry();
        QVERIFY(src.videoBusy());
        const int opens = src.openCount();
        src.setBusy(false);
        watcher->onApplicationStateChanged(Qt::ApplicationInactive);
        QCOMPARE(src.openCount(), opens);
        watcher->onApplicationStateChanged(Qt::ApplicationActive);
        QCOMPARE(src.openCount(), opens + 1);
        QVERIFY(src.holdsVideo());
        watcher->onApplicationStateChanged(Qt::ApplicationActive);  // not busy: nothing to do
        QCOMPARE(src.openCount(), opens + 1);
    }

    void turningOnAgainRetries()
    {
        FakePreviewSource src({});
        src.setBusy(true);
        src.setActive(true);
        QCOMPARE(src.openCount(), 1);
        src.setActive(true);  // pressing "on" while it failed is a retry
        QCOMPARE(src.openCount(), 2);
        src.setActive(false);
        QCOMPARE(src.status(), PreviewSource::Status::Off);
        QVERIFY(!src.videoBusy());
    }
};

QTEST_MAIN(TestPreview)
#include "test_preview.moc"
