// obsbot-client: control an OBSBOT Tiny 2 from the desktop.

#include "AppSupport.h"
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
#include <QDir>
#include <QLockFile>
#include <QMessageBox>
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
    // A closed terminal (SIGHUP) ends the app like kill does: in order, so a
    // held move is stopped rather than left to its last target. Installed
    // first, so a signal during start-up is not fatal either; it is acted on
    // once the window is up.
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    std::signal(SIGHUP, onSignal);
    app::preferSoftwareVideo();  // before Qt Multimedia loads (see AppSupport.h)
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("obsbot-client"));
    QApplication::setOrganizationName(QStringLiteral("obsbot-client"));
    QApplication::setApplicationVersion(QStringLiteral(PROJECT_VERSION_STRING));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/obsbot-client.svg")));
    QApplication::setDesktopFileName(QStringLiteral("obsbot-client"));

    QString text;
    bool isError = false;
    const auto parsed = app::parseArguments(QApplication::arguments(), &text, &isError);
    if (!parsed) {
        std::fprintf(isError ? stderr : stdout, "%s\n", qPrintable(text));
        return isError ? 2 : 0;
    }
    const app::Options opt = *parsed;
#ifndef OBSBOT_HAVE_SDK
    if (!opt.fake) {
        std::fprintf(stderr, "obsbot-client: built without the OBSBOT SDK; only --fake-camera is available\n");
        return 2;
    }
#endif

    // One instance per desktop session for the real camera: two would fight
    // over the video stream and the camera.
    std::unique_ptr<QLockFile> lock;
    const QString runtimeDir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    app::InstanceChannel channel(runtimeDir);
    if (!opt.fake) {
        lock = app::acquireInstanceLock(runtimeDir);
        if (!lock) {
            // The running instance shows its window; nothing else to do.
            if (opt.screenshot.isEmpty() && channel.notifyRunning()) {
                std::fprintf(stderr, "obsbot-client: already running; raised its window\n");
                return 0;
            }
            std::fprintf(stderr, "obsbot-client: already running\n");
            // Started from a launcher there is no terminal to read that line.
            if (opt.screenshot.isEmpty())
                QMessageBox::information(nullptr, QStringLiteral("OBSBOT"),
                                         QStringLiteral("OBSBOT is already open. Look for its window."));
            return 1;
        }
        channel.listen();
    }

    auto settings = app::openSettings(opt, QSettings().fileName(), QDir::tempPath());
    theme::apply(app);

    // ---- camera backend ----
    FakeBackend *fakeBackend = nullptr;
    std::unique_ptr<ICameraBackend> backend;
    if (opt.fake) {
        auto fb = std::make_unique<FakeBackend>(app::fakeOptions(opt.fakeState, opt.fakeLatencyMs));
        fb->setTruth(app::fakeTruth(opt.fakeState, fb->truth()));
        app::prepareFake(opt.fakeState, *fb);
        fakeBackend = fb.get();
        backend = std::move(fb);
    } else {
#ifdef OBSBOT_HAVE_SDK
        backend = std::make_unique<SdkBackend>();
#endif
    }

    CameraClient client(std::move(backend));
    if (opt.fake && opt.fakeState == QLatin1String("disconnected")) client.setSearchWindowMs(0);

    // ---- preview ----
    std::unique_ptr<PreviewSource> preview;
    if (opt.fake) {
        auto fp = std::make_unique<FakePreviewSource>([&client]() { return client.state(); });
        if (opt.fakeState == QLatin1String("busy")) fp->setBusy(true);
        preview = std::move(fp);
    } else {
        preview = std::make_unique<CameraPreviewSource>();
    }

    MainWindow window(&client, preview.get(), settings.get());
    if (opt.noPreview) app::startWithoutPreview(window, *settings);
    if (opt.size.isValid()) window.resize(opt.size);
    if (!opt.settingsPage.isEmpty()) app::openSettingsPage(window, opt.settingsPage);
    new PreviewWindowWatcher(preview.get(), &window);  // owned by the window
    QObject::connect(&channel, &app::InstanceChannel::raiseRequested, &window,
                     [&window](const QString &token) { app::raiseWindow(window, token); });
    window.show();   // the window is up before the camera is found
    client.start();

    if (opt.fake) {
        QObject::connect(&client, &CameraClient::connectionChanged, &client, [&client, fakeBackend, &opt](bool on) {
            if (on) app::runFakeScenario(opt.fakeState, client, *fakeBackend);
        });
    }

    QTimer signalPoll;
    QObject::connect(&signalPoll, &QTimer::timeout, &app, [&window]() {
        if (g_quitRequested) window.close();
    });
    signalPoll.start(200);

    int shotResult = 0;
    if (!opt.screenshot.isEmpty()) {
        const int delay = opt.screenshotDelayMs >= 0 ? opt.screenshotDelayMs : (opt.fake ? 700 : 7000);
        QTimer::singleShot(delay, &window, [&]() {
            if (!window.grab().save(opt.screenshot)) {
                std::fprintf(stderr, "obsbot-client: could not write %s\n", qPrintable(opt.screenshot));
                shotResult = 1;
            } else {
                std::fprintf(stderr, "obsbot-client: wrote %s (%dx%d)\n", qPrintable(opt.screenshot), window.width(),
                             window.height());
            }
            window.close();
        });
    }
    if (opt.quitAfterMs >= 0) QTimer::singleShot(opt.quitAfterMs, &window, &QWidget::close);

    app::StallWatcher stalls;
    if (opt.watchStalls) {
        QObject::connect(&stalls, &app::StallWatcher::stalled, [](qint64 gap, qint64 at) {
            std::fprintf(stderr, "obsbot-client: UI thread stalled %lld ms at %lld ms\n", (long long)gap, (long long)at);
        });
        stalls.start();
    }

    int rc = app.exec();
    if (opt.watchStalls)
        std::fprintf(stderr, "obsbot-client: worst UI-thread gap %lld ms, %d stalls over 60 ms\n",
                     (long long)stalls.worstGapMs(), stalls.stallCount());
    if (shotResult) rc = shotResult;

    // Orderly shutdown: release the video, stop the worker, save settings.
    preview->setActive(false);
    const bool stopped = client.shutdown(1500);
    settings->sync();
    if (lock) lock->unlock();
    std::fflush(stdout);
    std::fflush(stderr);
    if (!opt.fake || !stopped) {
        // The SDK's background threads can hang static destruction; everything
        // worth keeping is saved, so leave without running it.
        _exit(rc);
    }
    return rc;
}
