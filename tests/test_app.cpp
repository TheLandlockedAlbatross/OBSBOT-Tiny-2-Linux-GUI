// main()'s logic: command line, settings choice, instance lock, stall watcher.
#include "AppSupport.h"
#include "CameraClient.h"
#include "FakeBackend.h"
#include "FakePreviewSource.h"
#include "MainWindow.h"

#include <QFile>
#include <QLockFile>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest>
#include <atomic>
#include <thread>

using namespace obsbot;
using namespace obsbot::app;

class TestApp : public QObject {
    Q_OBJECT
    static std::optional<Options> parse(QStringList args, QString *text = nullptr, bool *err = nullptr)
    {
        args.prepend(QStringLiteral("obsbot-client"));
        return parseArguments(args, text, err);
    }
private slots:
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
        for (const char *s : {"connected", "manual", "disconnected", "searching", "asleep", "busy", "error"})
            QVERIFY(isKnownFakeState(s));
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
};

QTEST_MAIN(TestApp)
#include "test_app.moc"
