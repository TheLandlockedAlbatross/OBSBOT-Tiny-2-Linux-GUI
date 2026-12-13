// obsbot-client: control an OBSBOT Tiny 2 from the desktop.

#include "CameraClient.h"
#include "FakeBackend.h"
#include "FakePreviewSource.h"
#include "MainWindow.h"
#include "PreviewSource.h"
#include "Theme.h"

#ifdef OBSBOT_HAVE_SDK
#include "SdkBackend.h"
#endif

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QLockFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <unistd.h>

using namespace obsbot;

namespace {
std::atomic<bool> g_quitRequested{false};
void onSignal(int) { g_quitRequested = true; }
}  // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("obsbot-client"));
    QApplication::setOrganizationName(QStringLiteral("obsbot-client"));
    QApplication::setApplicationVersion(QStringLiteral(PROJECT_VERSION_STRING));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/obsbot-client.svg")));
    QApplication::setDesktopFileName(QStringLiteral("obsbot-client"));

    QCommandLineParser cli;
    cli.setApplicationDescription(QStringLiteral("Control an OBSBOT Tiny 2 webcam."));
    cli.addHelpOption();
    cli.addVersionOption();
    QCommandLineOption fakeOpt(QStringLiteral("fake-camera"), QStringLiteral("Use a simulated camera."));
    QCommandLineOption fakeStateOpt(QStringLiteral("fake-state"),
        QStringLiteral("Simulated situation: connected, manual, disconnected, searching, asleep, busy, error."),
        QStringLiteral("state"), QStringLiteral("connected"));
    QCommandLineOption latencyOpt(QStringLiteral("fake-latency"), QStringLiteral("Simulated delay of every camera call (ms)."),
                                  QStringLiteral("ms"), QStringLiteral("40"));
    QCommandLineOption shotOpt(QStringLiteral("screenshot"), QStringLiteral("Render the window to a PNG and exit."),
                               QStringLiteral("path"));
    QCommandLineOption sizeOpt(QStringLiteral("size"), QStringLiteral("Window size, e.g. 1280x780."), QStringLiteral("WxH"));
    QCommandLineOption delayOpt(QStringLiteral("delay"), QStringLiteral("Wait this long before the screenshot (ms)."),
                                QStringLiteral("ms"));
    QCommandLineOption noPreviewOpt(QStringLiteral("no-preview"), QStringLiteral("Start with the preview off."));
    QCommandLineOption quitOpt(QStringLiteral("quit-after"), QStringLiteral("Quit after this long (ms)."), QStringLiteral("ms"));
    QCommandLineOption stallOpt(QStringLiteral("watch-stalls"),
                                QStringLiteral("Report UI-thread stalls longer than 60 ms on stderr."));
    QCommandLineOption settingsOpt(QStringLiteral("settings"), QStringLiteral("Settings file to use."), QStringLiteral("path"));
    cli.addOptions({fakeOpt, fakeStateOpt, latencyOpt, shotOpt, sizeOpt, delayOpt, noPreviewOpt, quitOpt, settingsOpt, stallOpt});
    cli.process(app);

    const bool fake = cli.isSet(fakeOpt);
#ifndef OBSBOT_HAVE_SDK
    if (!fake) {
        std::fprintf(stderr, "obsbot-client: built without the OBSBOT SDK; only --fake-camera is available\n");
        return 2;
    }
#endif
    const QString fakeState = cli.value(fakeStateOpt);
    const bool screenshot = cli.isSet(shotOpt);

    // One instance per desktop session for the real camera: two would fight
    // over the video stream and the camera.
    std::unique_ptr<QLockFile> lock;
    if (!fake) {
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
        lock = std::make_unique<QLockFile>(QDir(dir.isEmpty() ? QDir::tempPath() : dir).filePath(QStringLiteral("obsbot-client.lock")));
        if (!lock->tryLock(200)) {
            std::fprintf(stderr, "obsbot-client: already running (lock %s)\n", qPrintable(lock->fileName()));
            return 1;
        }
    }

    std::unique_ptr<QSettings> settings;
    if (cli.isSet(settingsOpt))
        settings = std::make_unique<QSettings>(cli.value(settingsOpt), QSettings::IniFormat);
    else if (fake)
        settings = std::make_unique<QSettings>(QDir::temp().filePath(QStringLiteral("obsbot-client-fake.ini")),
                                               QSettings::IniFormat);
    else
        settings = std::make_unique<QSettings>();
    if (cli.isSet(noPreviewOpt)) settings->setValue(QStringLiteral("preview/on"), false);
    else if (screenshot) settings->setValue(QStringLiteral("preview/on"), true);
    if (screenshot) settings->remove(QStringLiteral("window/geometry"));

    theme::apply(app);

    // ---- camera backend ----
    FakeBackend *fakeBackend = nullptr;
    std::unique_ptr<ICameraBackend> backend;
    if (fake) {
        FakeBackend::Options o;
        o.latencyMs = cli.value(latencyOpt).toInt();
        o.modeSwitchMs = 900;
        if (fakeState == QLatin1String("disconnected")) o.plugged = false;
        if (fakeState == QLatin1String("searching")) o.detectDelayMs = 600000;
        auto fb = std::make_unique<FakeBackend>(o);
        CameraState truth = fb->truth();
        if (fakeState == QLatin1String("asleep")) truth.run = RunState::Asleep;
        if (fakeState == QLatin1String("manual")) truth.mode = TrackMode::Off;
        fb->setTruth(truth);
        fakeBackend = fb.get();
        backend = std::move(fb);
    } else {
#ifdef OBSBOT_HAVE_SDK
        backend = std::make_unique<SdkBackend>();
#endif
    }

    CameraClient client(std::move(backend));
    if (fake && fakeState == QLatin1String("disconnected")) client.setSearchWindowMs(0);

    // ---- preview ----
    std::unique_ptr<PreviewSource> preview;
    if (fake) {
        auto fp = std::make_unique<FakePreviewSource>([&client]() { return client.state(); });
        if (fakeState == QLatin1String("busy")) fp->setBusy(true);
        preview = std::move(fp);
    } else {
        preview = std::make_unique<CameraPreviewSource>();
    }

    MainWindow window(&client, preview.get(), settings.get());
    if (cli.isSet(sizeOpt)) {
        const QStringList wh = cli.value(sizeOpt).split(QLatin1Char('x'));
        if (wh.size() == 2) window.resize(wh[0].toInt(), wh[1].toInt());
    }
    window.show();   // the window is up before the camera is found
    client.start();

    if (fake && fakeState == QLatin1String("error")) {
        QObject::connect(&client, &CameraClient::connectionChanged, &client, [&client, fakeBackend](bool on) {
            if (!on) return;
            fakeBackend->failNextCalls(1, -3);
            client.setZoom(2.2);
        });
    }

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    QTimer signalPoll;
    QObject::connect(&signalPoll, &QTimer::timeout, &app, [&window]() {
        if (g_quitRequested) window.close();
    });
    signalPoll.start(200);

    int shotResult = 0;
    if (screenshot) {
        const int delay = cli.isSet(delayOpt) ? cli.value(delayOpt).toInt() : (fake ? 700 : 7000);
        QTimer::singleShot(delay, &window, [&]() {
            const QString path = cli.value(shotOpt);
            if (!window.grab().save(path)) {
                std::fprintf(stderr, "obsbot-client: could not write %s\n", qPrintable(path));
                shotResult = 1;
            } else {
                std::fprintf(stderr, "obsbot-client: wrote %s (%dx%d)\n", qPrintable(path), window.width(), window.height());
            }
            window.close();
        });
    }
    if (cli.isSet(quitOpt)) QTimer::singleShot(cli.value(quitOpt).toInt(), &window, &QWidget::close);

    // Responsiveness check: a 10 ms timer on the UI thread; any gap well beyond
    // that means the UI thread was busy.
    QTimer stallTimer;
    QElapsedTimer stallClock;
    qint64 stallLast = 0, stallWorst = 0;
    int stallCount = 0;
    if (cli.isSet(stallOpt)) {
        stallClock.start();
        QObject::connect(&stallTimer, &QTimer::timeout, &app, [&]() {
            const qint64 now = stallClock.elapsed();
            const qint64 gap = now - stallLast;
            stallLast = now;
            if (gap > 60) {
                ++stallCount;
                std::fprintf(stderr, "obsbot-client: UI thread stalled %lld ms at %lld ms\n", (long long)gap, (long long)now);
            }
            stallWorst = std::max(stallWorst, gap);
        });
        stallTimer.start(10);
    }

    int rc = app.exec();
    if (cli.isSet(stallOpt))
        std::fprintf(stderr, "obsbot-client: worst UI-thread gap %lld ms, %d stalls over 60 ms\n", (long long)stallWorst,
                     stallCount);
    if (shotResult) rc = shotResult;

    // Orderly shutdown: release the video, stop the worker, save settings.
    preview->setActive(false);
    const bool stopped = client.shutdown(1500);
    settings->sync();
    if (lock) lock->unlock();
    std::fflush(stdout);
    std::fflush(stderr);
    if (!fake || !stopped) {
        // The SDK's background threads can hang static destruction; everything
        // worth keeping is saved, so leave without running it.
        _exit(rc);
    }
    return rc;
}
