#pragma once
// The testable parts of main(): command line, settings choice, the instance
// lock, the fake-camera situations, and the UI-stall watcher.

#include "FakeBackend.h"

#include <QElapsedTimer>
#include <QObject>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <memory>
#include <optional>

class QLockFile;
class QSettings;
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
};

// Parses `args` (args[0] is the program). On --help/--version or an error,
// returns nothing and puts what to print in `text` (and whether it is an error).
std::optional<Options> parseArguments(const QStringList &args, QString *text, bool *isError);

bool isKnownFakeState(const QString &state);
// The simulated camera for a --fake-state situation.
FakeBackend::Options fakeOptions(const QString &state, int latencyMs);
CameraState fakeTruth(const QString &state, CameraState truth);

// The settings to use. Screenshots run on a throw-away copy so they never
// change the user's window size or preview choice; --fake-camera without
// --settings uses a separate file. `defaultPath` is the normal settings file.
std::unique_ptr<QSettings> openSettings(const Options &o, const QString &defaultPath, const QString &tempDir);

// One instance per session for the real camera. Null if another one runs.
std::unique_ptr<QLockFile> acquireInstanceLock(const QString &runtimeDir);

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
