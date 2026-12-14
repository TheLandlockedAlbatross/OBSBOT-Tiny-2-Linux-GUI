#pragma once
// The testable parts of main(): command line, settings choice, the instance
// lock, the fake-camera situations, and the UI-stall watcher.

#include "CameraClient.h"
#include "FakeBackend.h"

#include <QElapsedTimer>
#include <QObject>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <memory>
#include <optional>

class QLocalServer;
class QLockFile;
class QSettings;
class QWidget;
class MainWindow;

namespace obsbot::app {

struct Options {
    bool fake = false;
    QString fakeState = QStringLiteral("connected");
    int fakeLatencyMs = 40;
    QString screenshot;      // empty: no screenshot
    QSize size;              // invalid: default size
    int screenshotDelayMs = -1;  // -1: default for the backend
    bool noPreview = false;
    int quitAfterMs = -1;
    bool watchStalls = false;
    QString settingsPath;    // empty: default
    QString settingsPage;    // --settings-page: open the settings panel there ("picture", "ai:gesture-zoom", ...)
};

// Parses `args` (args[0] is the program). On --help/--version or an error,
// returns nothing and puts what to print in `text` (and whether it is an error).
std::optional<Options> parseArguments(const QStringList &args, QString *text, bool *isError);

bool isKnownFakeState(const QString &state);
// The simulated camera for a --fake-state situation.
FakeBackend::Options fakeOptions(const QString &state, int latencyMs);
CameraState fakeTruth(const QString &state, CameraState truth);
// What the simulated camera supports or refuses in a situation (before start).
void prepareFake(const QString &state, FakeBackend &fake);
// What the situation asks of the camera once it is connected (screenshots of
// pending, waiting, refused and failed settings, presets and start position).
void runFakeScenario(const QString &state, CameraClient &client, FakeBackend &fake);

// --settings-page PAGE[:SETTING]: open the settings panel on PAGE, scrolled to
// SETTING (a key from the settings table). False if either is unknown.
bool isValidSettingsPage(const QString &spec);
bool openSettingsPage(MainWindow &window, const QString &spec);

// The settings to use. Screenshots run on a throw-away copy so they never
// change the user's window size or preview choice; --fake-camera without
// --settings uses a separate file. `defaultPath` is the normal settings file;
// when it is the one used and does not exist yet, the settings saved under
// the app's former name (obsbot-client) are copied into it first.
std::unique_ptr<QSettings> openSettings(const Options &o, const QString &defaultPath, const QString &tempDir);

// Where the app kept its settings under its former name: obsbot-client's
// folder beside `settingsPath`'s, in the same config home.
QString legacySettingsPath(const QString &settingsPath);
// Copies `legacyPath` to `settingsPath` if only the former exists; the old
// file is left in place. True if it copied.
bool migrateLegacySettings(const QString &settingsPath, const QString &legacyPath);

// One instance per session for the real camera. Null if another one runs.
std::unique_ptr<QLockFile> acquireInstanceLock(const QString &runtimeDir);

// A second launch asks the running instance to show its window, through a
// local socket next to the instance lock.
class InstanceChannel : public QObject {
    Q_OBJECT
public:
    explicit InstanceChannel(const QString &runtimeDir, QObject *parent = nullptr);
    ~InstanceChannel() override;
    // First instance: start listening (replaces a stale socket; the caller
    // holds the instance lock). False if the socket cannot be created.
    bool listen();
    // Second instance: ask the running one to raise its window. True if it
    // answered within the timeout. `token` is the second launch's activation
    // token (XDG_ACTIVATION_TOKEN, given by the launcher): on Wayland only a
    // token from a fresh user action lets the running window take focus.
    bool notifyRunning(int timeoutMs = 1000, const QString &token = defaultActivationToken()) const;
    QString path() const { return m_path; }
    // This process's activation token, if the launcher gave one.
    static QString defaultActivationToken();
    // A token as passed over the socket: printable ASCII, at most 512 bytes;
    // anything else is dropped (empty).
    static QString cleanToken(const QByteArray &raw);
signals:
    void raiseRequested(const QString &token);

private:
    QString m_path;
    QLocalServer *m_server = nullptr;
};

// Show a window that may be hidden or minimised, in front, with focus where
// the window system allows it. A non-empty activation token (from the second
// launch) is handed to Qt's Wayland activation, which uses it once.
void raiseWindow(QWidget &window, const QString &activationToken = {});

// Qt Multimedia's FFmpeg plugin loads every GPU video driver it can find
// (CUDA, VA-API, VDPAU, EGL) as soon as the camera list is first read, about
// 90 MB of resident memory, although the preview decodes the camera's MJPEG
// on the CPU. Unless the user chose otherwise, tell it to use no hardware
// devices. Call before QApplication.
void preferSoftwareVideo();

// --no-preview: start with the picture off without saving that as the choice.
void startWithoutPreview(MainWindow &window, QSettings &settings);

// Measures gaps in the UI thread's event processing.
class StallWatcher : public QObject {
    Q_OBJECT
public:
    explicit StallWatcher(int thresholdMs = 60, QObject *parent = nullptr);
    void start();
    qint64 worstGapMs() const { return m_worst; }
    int stallCount() const { return m_count; }
signals:
    void stalled(qint64 gapMs, qint64 atMs);

private:
    void tick();
    int m_threshold;
    QTimer m_timer;
    QElapsedTimer m_clock;
    qint64 m_last = 0, m_worst = 0;
    int m_count = 0;
};

}  // namespace obsbot::app
