// main()'s logic: command line, settings choice, instance lock, stall watcher.
#include "AppSupport.h"
#include "CameraClient.h"
#include "FakeBackend.h"
#include "FakePreviewSource.h"
#include "MainWindow.h"
#include "SettingControls.h"
#include "SettingsPanel.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QLockFile>
#include <QScrollArea>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest>
#include <atomic>
#include <csignal>
#include <thread>

using namespace obsbot;
using namespace obsbot::app;

class TestApp : public QObject {
    Q_OBJECT
    static std::optional<Options> parse(QStringList args, QString *text = nullptr, bool *err = nullptr)
    {
        args.prepend(QStringLiteral("obsbot-gui"));
        return parseArguments(args, text, err);
    }
    QTemporaryDir m_config;  // XDG_CONFIG_HOME for the whole run

private slots:
    void initTestCase()
    {
        // Before anything reads the user config path: no test touches ~/.config.
        QVERIFY(m_config.isValid());
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_config.path()));
    }
    void init() { QTest::failOnWarning(); }

    void defaults()
    {
        const auto o = parse({});
        QVERIFY(o);
        QVERIFY(!o->fake);
        QCOMPARE(o->fakeState, QStringLiteral("connected"));
        QVERIFY(o->screenshot.isEmpty());
        QVERIFY(!o->size.isValid());
        QCOMPARE(o->quitAfterMs, -1);
    }

    void allOptions()
    {
        const auto o = parse({"--fake-camera", "--fake-state", "asleep", "--fake-latency", "5", "--screenshot", "/x.png",
                              "--size", "800x600", "--delay", "10", "--no-preview", "--quit-after", "99",
                              "--watch-stalls", "--settings", "/s.ini"});
        QVERIFY(o);
        QVERIFY(o->fake);
        QCOMPARE(o->fakeState, QStringLiteral("asleep"));
        QCOMPARE(o->fakeLatencyMs, 5);
        QCOMPARE(o->screenshot, QStringLiteral("/x.png"));
        QCOMPARE(o->size, QSize(800, 600));
        QCOMPARE(o->screenshotDelayMs, 10);
        QVERIFY(o->noPreview);
        QCOMPARE(o->quitAfterMs, 99);
        QVERIFY(o->watchStalls);
        QCOMPARE(o->settingsPath, QStringLiteral("/s.ini"));
    }

    void badInputIsAnErrorNotAGuess()
    {
        for (const QStringList &args : {QStringList{"--size", "800"}, QStringList{"--size", "axb"},
                                        QStringList{"--fake-state", "exploded"}, QStringList{"--quit-after", "-3"},
                                        QStringList{"--delay", "soon"}, QStringList{"--no-such-flag"}}) {
            QString text;
            bool err = false;
            QVERIFY2(!parse(args, &text, &err), qPrintable(args.join(' ')));
            QVERIFY(err);
            QVERIFY(!text.isEmpty());
        }
        QString help;
        bool err = true;
        QVERIFY(!parse({"--help"}, &help, &err));
        QVERIFY(!err);
        QVERIFY(help.contains("--fake-camera"));
    }

    void fakeSituations()
    {
        QVERIFY(!fakeOptions("disconnected", 0).plugged);
        QVERIFY(fakeOptions("searching", 0).detectDelayMs > 60000);
        QCOMPARE(fakeOptions("connected", 7).latencyMs, 7);
        const CameraState base = FakeBackend().truth();
        QCOMPARE(fakeTruth("asleep", base).run, RunState::Asleep);
        QCOMPARE(fakeTruth("manual", base).mode, TrackMode::Off);
        QCOMPARE(fakeTruth("connected", base), base);
        for (const char *s : {"connected", "manual", "disconnected", "searching", "asleep", "busy", "error",
                              "settings-pending", "settings-failures", "presets"})
            QVERIFY(isKnownFakeState(s));
        QVERIFY(fakeOptions("settings-pending", 0).latencyMs >= 300);
    }

    void settingsPageFlag()
    {
        auto o = parse({"--settings-page", "ai:gesture-zoom"});
        QVERIFY(o);
        QCOMPARE(o->settingsPage, QStringLiteral("ai:gesture-zoom"));
        QVERIFY(parse({"--settings-page", "device"}));
        for (const char *bad : {"nowhere", "picture:no-such-setting", ""}) {
            QString text;
            bool err = false;
            QVERIFY2(!parse({"--settings-page", bad}, &text, &err), bad);
            QVERIFY(err);
            QVERIFY(text.contains(QStringLiteral("--settings-page")));
        }

        auto b = std::make_unique<FakeBackend>();
        CameraClient client(std::move(b));
        QTemporaryDir dir;
        QSettings s(dir.filePath("s.ini"), QSettings::IniFormat);
        MainWindow win(&client, nullptr, &s);
        win.resize(1000, 700);
        win.show();
        QVERIFY(!openSettingsPage(win, QStringLiteral("nowhere")));
        QVERIFY(!win.settingsOpen());
        QVERIFY(openSettingsPage(win, QStringLiteral("movement")));
        QVERIFY(win.settingsOpen());
        QCOMPARE(win.settingsPanel()->page(), SettingsPanel::MovementPage);
        // A setting that lives on another page wins: it opens where the setting is.
        QVERIFY(openSettingsPage(win, QStringLiteral("device:hdr")));
        QCOMPARE(win.settingsPanel()->page(), SettingsPanel::PicturePage);
        QVERIFY(openSettingsPage(win, QStringLiteral("picture:audio-auto-gain")));
        QCOMPARE(win.settingsPanel()->page(), SettingsPanel::DevicePage);
        QScrollArea *area = win.settingsPanel()->pageArea(SettingsPanel::DevicePage);
        ControlRow *row = win.settingsPanel()->row(Control::AudioAutoGain);
        QTRY_VERIFY(area->viewport()->rect().contains(QRect(row->mapTo(area->viewport(), QPoint()), row->size())));
        client.shutdown();
    }

    void fakeScenariosPlayOut_data()
    {
        QTest::addColumn<QString>("state");
        for (const char *s : {"settings-pending", "settings-failures", "presets", "error"}) QTest::newRow(s) << QString::fromLatin1(s);
    }
    void fakeScenariosPlayOut()
    {
        QFETCH(QString, state);
        auto b = std::make_unique<FakeBackend>(fakeOptions(state, 0));
        FakeBackend *fake = b.get();
        fake->setTruth(fakeTruth(state, fake->truth()));
        prepareFake(state, *fake);
        CameraClient client(std::move(b));
        CameraController::Timing tm;
        tm.connectedPollMs = 25;
        tm.searchPollMs = 25;
        tm.afterCommandMs = 5;
        tm.settingIntervalScale = 0.1;
        client.setControllerTiming(tm);
        client.setHoldTimeoutMs(600);
        QSignalSpy messages(&client, &CameraClient::message);
        connect(&client, &CameraClient::connectionChanged, &client, [&](bool on) {
            if (on) runFakeScenario(state, client, *fake);
        });
        client.start();
        QTRY_VERIFY(client.isConnected());
        if (state == QLatin1String("presets")) {
            QTRY_COMPARE(client.cameraPresets().size(), 2);
            QTRY_VERIFY(client.bootPosition().has_value());
            QTRY_COMPARE(fake->truth().controls[size_t(Control::ExposureMode)], std::optional<int>(exposure::Manual));
        } else if (state == QLatin1String("settings-failures")) {
            QTRY_VERIFY(!client.isSupported(Control::Hue));
            QTRY_VERIFY_WITH_TIMEOUT(messages.size() >= 2, 4000);  // the refusal and the error
            QCOMPARE(fake->truth().controls[size_t(Control::FaceFocus)], std::optional<int>(1));
        } else if (state == QLatin1String("settings-pending")) {
            QTRY_COMPARE_WITH_TIMEOUT(fake->truth().controls[size_t(Control::ExposureCompensation)], std::optional<int>(3), 4000);
            QTRY_VERIFY_WITH_TIMEOUT(client.cameraPresets().size() >= 1, 4000);
        } else {
            QTRY_VERIFY(messages.size() >= 1);
        }
        client.shutdown(8000);
    }

    void settingsChoice()
    {
        QTemporaryDir dir;
        const QString user = dir.filePath("user.conf");
        {
            QSettings s(user, QSettings::IniFormat);
            s.setValue("window/geometry", QByteArray("abc"));
            s.setValue("preview/on", false);
            s.setValue("presets/1/set", true);
        }
        Options o;
        QCOMPARE(openSettings(o, user, dir.path())->fileName(), user);
        o.settingsPath = dir.filePath("explicit.ini");
        QCOMPARE(openSettings(o, user, dir.path())->fileName(), o.settingsPath);
        o.settingsPath.clear();
        o.fake = true;
        QVERIFY(openSettings(o, user, dir.path())->fileName() != user);  // the simulator never touches real settings

        // A screenshot works on a copy: the user's file is left exactly as it was.
        o.fake = false;
        o.screenshot = dir.filePath("shot.png");
        QFile before(user);
        QVERIFY(before.open(QIODevice::ReadOnly));
        const QByteArray original = before.readAll();
        before.close();
        {
            auto s = openSettings(o, user, dir.path());
            QVERIFY(s->fileName() != user);
            QVERIFY(!s->contains("window/geometry"));
            QCOMPARE(s->value("preview/on").toBool(), true);
            QVERIFY(s->value("presets/1/set").toBool());  // positions still shown
            s->setValue("window/geometry", QByteArray("changed"));
        }
        QFile after(user);
        QVERIFY(after.open(QIODevice::ReadOnly));
        QCOMPARE(after.readAll(), original);
    }

    // The app was called obsbot-client. Its settings file is copied to the new
    // name the first time the new one is missing; the old file is never changed.
    void settingsMigration_data()
    {
        QTest::addColumn<bool>("hadOld");
        QTest::addColumn<bool>("hadNew");
        QTest::newRow("only the old file: copied") << true << false;
        QTest::newRow("both: the new one wins, untouched") << true << true;
        QTest::newRow("only the new file") << false << true;
        QTest::newRow("neither: nothing created") << false << false;
    }
    void settingsMigration()
    {
        QFETCH(bool, hadOld);
        QFETCH(bool, hadNew);
        // XDG_CONFIG_HOME was pointed at m_config before any QSettings use.
        const QString defaultPath = QSettings(QSettings::NativeFormat, QSettings::UserScope, QStringLiteral("obsbot-gui"),
                                              QStringLiteral("obsbot-gui"))
                                        .fileName();
        QCOMPARE(defaultPath, m_config.filePath(QStringLiteral("obsbot-gui/obsbot-gui.conf")));
        const QString oldPath = legacySettingsPath(defaultPath);
        QCOMPARE(oldPath, m_config.filePath(QStringLiteral("obsbot-client/obsbot-client.conf")));
        QDir(m_config.filePath(QStringLiteral("obsbot-gui"))).removeRecursively();
        QDir(m_config.filePath(QStringLiteral("obsbot-client"))).removeRecursively();

        auto write = [](const QString &path, const QString &who) {
            QSettings s(path, QSettings::IniFormat);
            s.setValue("window/geometry", QByteArray("geometry of ") + who.toLatin1());
            s.setValue("presets/1/name", who);
        };
        auto bytes = [](const QString &path) {
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        if (hadOld) write(oldPath, QStringLiteral("old"));
        if (hadNew) write(defaultPath, QStringLiteral("new"));
        const QByteArray oldBefore = bytes(oldPath), newBefore = bytes(defaultPath);

        QTemporaryDir tmp;
        Options o;
        o.fake = true;  // the simulator never reads or copies the real settings
        openSettings(o, defaultPath, tmp.path());
        QCOMPARE(QFile::exists(defaultPath), hadNew);

        o.fake = false;
        {
            auto s = openSettings(o, defaultPath, tmp.path());
            QCOMPARE(s->fileName(), defaultPath);
            if (hadNew)
                QCOMPARE(s->value("presets/1/name").toString(), QStringLiteral("new"));
            else if (hadOld)
                QCOMPARE(s->value("presets/1/name").toString(), QStringLiteral("old"));
            else
                QVERIFY(s->allKeys().isEmpty());
        }
        QCOMPARE(bytes(oldPath), oldBefore);  // old file unchanged (or still absent)
        QCOMPARE(QFile::exists(oldPath), hadOld);
        if (hadNew) QCOMPARE(bytes(defaultPath), newBefore);
        else if (hadOld) QCOMPARE(bytes(defaultPath), oldBefore);
        else QVERIFY(!QFile::exists(defaultPath));
        // Copied once: a second start changes nothing.
        QCOMPARE(migrateLegacySettings(defaultPath, oldPath), false);
    }

    void oneInstanceAtATime()
    {
        QTemporaryDir dir;
        auto first = acquireInstanceLock(dir.path());
        QVERIFY(first);
        QVERIFY(!acquireInstanceLock(dir.path()));
        first.reset();
        QVERIFY(acquireInstanceLock(dir.path()));
    }

    void noPreviewIsNotSaved()
    {
        QTemporaryDir dir;
        QSettings settings(dir.filePath("s.ini"), QSettings::IniFormat);
        settings.setValue("preview/on", true);
        FakeBackend::Options fo;
        fo.plugged = false;
        CameraClient client(std::make_unique<FakeBackend>(fo));
        FakePreviewSource preview({});
        MainWindow window(&client, &preview, &settings);
        QVERIFY(preview.isActive());
        startWithoutPreview(window, settings);
        QVERIFY(!preview.isActive());
        QCOMPARE(settings.value("preview/on").toBool(), true);  // the saved choice is unchanged

        settings.remove("preview/on");
        startWithoutPreview(window, settings);
        QVERIFY(!settings.contains("preview/on"));
    }

    void secondLaunchRaisesTheFirst()
    {
        QTemporaryDir dir;
        InstanceChannel first(dir.path());
        QVERIFY(first.path().startsWith(dir.path()));
        // Nobody listening yet: the second launch learns that quickly.
        QVERIFY(!InstanceChannel(dir.path()).notifyRunning(200));
        // A socket file left by a crash does not stop the next instance.
        QFile stale(first.path());
        QVERIFY(stale.open(QIODevice::WriteOnly));
        stale.close();
        QVERIFY(first.listen());
        QVERIFY(first.listen());  // twice is harmless
        QSignalSpy raised(&first, &InstanceChannel::raiseRequested);
        // The second instance blocks on its socket, so it runs on its own thread
        // while this one serves the first instance's event loop.
        std::atomic<int> answer{-1};
        std::thread second([&] { answer = InstanceChannel(dir.path()).notifyRunning(2000) ? 1 : 0; });
        QTRY_VERIFY(answer != -1);
        second.join();
        QCOMPARE(answer.load(), 1);
        QCOMPARE(raised.size(), 1);
        QCOMPARE(raised.first().at(0).toString(), QString());
        // The second launch's activation token reaches the first (Wayland
        // focus needs it); junk is dropped, not passed on.
        answer = -1;
        std::thread third([&] { answer = InstanceChannel(dir.path()).notifyRunning(2000, QStringLiteral("hypr-123_abc")) ? 1 : 0; });
        QTRY_VERIFY(answer != -1);
        third.join();
        QTRY_COMPARE(raised.size(), 2);
        QCOMPARE(raised.at(1).at(0).toString(), QStringLiteral("hypr-123_abc"));
        QCOMPARE(InstanceChannel::cleanToken("a b"), QString());
        QCOMPARE(InstanceChannel::cleanToken(QByteArray(600, 'x')), QString());
        QCOMPARE(InstanceChannel::cleanToken("tok\n"), QString());
    }

    void raisingShowsAHiddenOrMinimisedWindow()
    {
        // The offscreen platform says it cannot raise; real ones can.
        QTest::ignoreMessage(QtWarningMsg, "This plugin does not support raise()");
        QTest::ignoreMessage(QtWarningMsg, "This plugin does not support raise()");
        QWidget w;
        const QByteArray old = qgetenv("XDG_ACTIVATION_TOKEN");
        raiseWindow(w, QStringLiteral("token-1"));
        QCOMPARE(qgetenv("XDG_ACTIVATION_TOKEN"), QByteArray("token-1"));  // offscreen does not consume it
        old.isEmpty() ? void(qunsetenv("XDG_ACTIVATION_TOKEN")) : void(qputenv("XDG_ACTIVATION_TOKEN", old));
        QVERIFY(w.isVisible());
        w.showMinimized();
        raiseWindow(w);
        QVERIFY(!(w.windowState() & Qt::WindowMinimized));
        QVERIFY(w.isVisible());
    }

    void softwareVideoUnlessTheUserChose()
    {
        const QByteArray dec = "QT_FFMPEG_DECODING_HW_DEVICE_TYPES", enc = "QT_FFMPEG_ENCODING_HW_DEVICE_TYPES";
        const QByteArray oldDec = qgetenv(dec), oldEnc = qgetenv(enc);
        const bool hadDec = qEnvironmentVariableIsSet(dec), hadEnc = qEnvironmentVariableIsSet(enc);
        qunsetenv(dec);
        qputenv(enc, "vaapi");
        preferSoftwareVideo();
        QCOMPARE(qgetenv(dec), QByteArray(","));
        QCOMPARE(qgetenv(enc), QByteArray("vaapi"));  // the user's choice stands
        hadDec ? void(qputenv(dec, oldDec)) : void(qunsetenv(dec));
        hadEnc ? void(qputenv(enc, oldEnc)) : void(qunsetenv(enc));
    }

    void stallWatcherSeesABlockedThread()
    {
        StallWatcher w(60);
        QSignalSpy stalls(&w, &StallWatcher::stalled);
        w.start();
        QTest::qWait(100);
        QCOMPARE(w.stallCount(), 0);
        QThread::msleep(200);  // block the UI thread
        QTest::qWait(50);
        QCOMPARE(w.stallCount(), 1);
        QVERIFY(stalls.first().at(0).toLongLong() >= 190);
        QVERIFY(w.worstGapMs() >= 190);
    }
    // A terminal closing (SIGHUP), Ctrl+C and kill all close the window the
    // orderly way: a held move is stopped and settings saved, exit code 0.
    void signalsCloseTheAppInOrder_data()
    {
        QTest::addColumn<int>("sig");
        QTest::addColumn<int>("afterMs");
        QTest::newRow("SIGHUP") << int(SIGHUP) << 1500;  // then up and connected to the simulated camera
        QTest::newRow("SIGTERM") << int(SIGTERM) << 1500;
        QTest::newRow("SIGINT") << int(SIGINT) << 1500;
        QTest::newRow("SIGHUP as soon as it is caught") << int(SIGHUP) << 0;
    }
    void signalsCloseTheAppInOrder()
    {
        QFETCH(int, sig);
        QFETCH(int, afterMs);
        QTemporaryDir dir;
        QProcess p;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        p.setProcessEnvironment(env);
        p.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        p.start(QStringLiteral(OBSBOT_GUI_BIN),
                {QStringLiteral("--fake-camera"), QStringLiteral("--settings"), dir.filePath(QStringLiteral("s.ini"))});
        QVERIFY(p.waitForStarted());
        // From the moment main() catches the signal (a sanitizer build takes
        // seconds to get there; before main nothing can catch it).
        auto catches = [&p, sig]() {
            QFile f(QStringLiteral("/proc/%1/status").arg(p.processId()));
            if (!f.open(QIODevice::ReadOnly)) return false;
            for (const QByteArray &line : f.readAll().split('\n'))
                if (line.startsWith("SigCgt:")) return ((line.mid(7).trimmed().toULongLong(nullptr, 16) >> (sig - 1)) & 1) != 0;
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(catches(), 20000);
        QTest::qWait(afterMs);
        QCOMPARE(p.state(), QProcess::Running);
        ::kill(pid_t(p.processId()), sig);
        QVERIFY(p.waitForFinished(5000));
        QCOMPARE(p.exitStatus(), QProcess::NormalExit);
        QCOMPARE(p.exitCode(), 0);
    }
};

QTEST_MAIN(TestApp)
#include "test_app.moc"
