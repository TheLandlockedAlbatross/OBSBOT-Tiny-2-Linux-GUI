#include "AppSupport.h"

#include "MainWindow.h"

#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QSettings>
#include <QWidget>

namespace obsbot::app {

namespace {
const QStringList kFakeStates = {QStringLiteral("connected"), QStringLiteral("manual"),  QStringLiteral("disconnected"),
                                 QStringLiteral("searching"), QStringLiteral("asleep"),  QStringLiteral("busy"),
                                 QStringLiteral("error")};
}

std::optional<Options> parseArguments(const QStringList &args, QString *text, bool *isError)
{
    QCommandLineParser cli;
    cli.setApplicationDescription(QStringLiteral("Control an OBSBOT Tiny 2 webcam."));
    const QCommandLineOption helpOpt = cli.addHelpOption();
    const QCommandLineOption versionOpt = cli.addVersionOption();
    QCommandLineOption fakeOpt(QStringLiteral("fake-camera"), QStringLiteral("Use a simulated camera."));
    QCommandLineOption fakeStateOpt(QStringLiteral("fake-state"),
        QStringLiteral("Simulated situation: %1.").arg(kFakeStates.join(QStringLiteral(", "))), QStringLiteral("state"),
        QStringLiteral("connected"));
    QCommandLineOption latencyOpt(QStringLiteral("fake-latency"), QStringLiteral("Simulated delay of every camera call (ms)."),
                                  QStringLiteral("ms"), QStringLiteral("40"));
    QCommandLineOption shotOpt(QStringLiteral("screenshot"), QStringLiteral("Render the window to a PNG and exit."),
                               QStringLiteral("path"));
    QCommandLineOption sizeOpt(QStringLiteral("size"), QStringLiteral("Window size, e.g. 1280x780."), QStringLiteral("WxH"));
    QCommandLineOption delayOpt(QStringLiteral("delay"), QStringLiteral("Wait this long before the screenshot (ms)."),
                                QStringLiteral("ms"));
    QCommandLineOption noPreviewOpt(QStringLiteral("no-preview"), QStringLiteral("Start with the preview off (not saved)."));
    QCommandLineOption quitOpt(QStringLiteral("quit-after"), QStringLiteral("Quit after this long (ms)."), QStringLiteral("ms"));
    QCommandLineOption stallOpt(QStringLiteral("watch-stalls"),
                                QStringLiteral("Report UI-thread stalls longer than 60 ms on stderr."));
    QCommandLineOption settingsOpt(QStringLiteral("settings"), QStringLiteral("Settings file to use."), QStringLiteral("path"));
    cli.addOptions({fakeOpt, fakeStateOpt, latencyOpt, shotOpt, sizeOpt, delayOpt, noPreviewOpt, quitOpt, settingsOpt, stallOpt});

    auto fail = [&](const QString &msg) -> std::optional<Options> {
        if (text) *text = msg;
        if (isError) *isError = true;
        return std::nullopt;
    };
    if (!cli.parse(args)) return fail(cli.errorText());
    if (cli.isSet(helpOpt)) {
        if (text) *text = cli.helpText();
        if (isError) *isError = false;
        return std::nullopt;
    }
    if (cli.isSet(versionOpt)) {
        if (text) *text = QStringLiteral("%1 %2").arg(QCoreApplication::applicationName(),
                                                      QCoreApplication::applicationVersion());
        if (isError) *isError = false;
        return std::nullopt;
    }

    auto number = [&](const QCommandLineOption &opt, int &out) {
        bool ok = false;
        const int v = cli.value(opt).toInt(&ok);
        if (!ok || v < 0) return false;
        out = v;
        return true;
    };
    Options o;
    o.fake = cli.isSet(fakeOpt);
    o.fakeState = cli.value(fakeStateOpt);
    if (!isKnownFakeState(o.fakeState)) return fail(QStringLiteral("unknown --fake-state: %1").arg(o.fakeState));
    if (!number(latencyOpt, o.fakeLatencyMs)) return fail(QStringLiteral("--fake-latency needs a number of ms"));
    if (cli.isSet(shotOpt)) o.screenshot = cli.value(shotOpt);
    if (cli.isSet(sizeOpt)) {
        const QStringList wh = cli.value(sizeOpt).split(QLatin1Char('x'));
        bool okw = false, okh = false;
        const int w = wh.value(0).toInt(&okw), h = wh.value(1).toInt(&okh);
        if (wh.size() != 2 || !okw || !okh || w <= 0 || h <= 0) return fail(QStringLiteral("--size needs WxH, e.g. 1280x780"));
        o.size = QSize(w, h);
    }
    if (cli.isSet(delayOpt) && !number(delayOpt, o.screenshotDelayMs)) return fail(QStringLiteral("--delay needs a number of ms"));
    if (cli.isSet(quitOpt) && !number(quitOpt, o.quitAfterMs)) return fail(QStringLiteral("--quit-after needs a number of ms"));
    o.noPreview = cli.isSet(noPreviewOpt);
    o.watchStalls = cli.isSet(stallOpt);
    if (cli.isSet(settingsOpt)) o.settingsPath = cli.value(settingsOpt);
    return o;
}

bool isKnownFakeState(const QString &state)
{
    return kFakeStates.contains(state);
}

FakeBackend::Options fakeOptions(const QString &state, int latencyMs)
{
    FakeBackend::Options o;
    o.latencyMs = latencyMs;
    o.modeSwitchMs = 900;
    if (state == QLatin1String("disconnected")) o.plugged = false;
    if (state == QLatin1String("searching")) o.detectDelayMs = 600000;
    return o;
}

CameraState fakeTruth(const QString &state, CameraState truth)
{
    if (state == QLatin1String("asleep")) truth.run = RunState::Asleep;
    if (state == QLatin1String("manual")) truth.mode = TrackMode::Off;
    return truth;
}

std::unique_ptr<QSettings> openSettings(const Options &o, const QString &defaultPath, const QString &tempDir)
{
    QString path = o.settingsPath;
    if (path.isEmpty()) path = o.fake ? QDir(tempDir).filePath(QStringLiteral("obsbot-client-fake.ini")) : defaultPath;
    if (!o.screenshot.isEmpty()) {
        // Work on a copy: a screenshot run must not change saved choices.
        const QString copy = QDir(tempDir).filePath(QStringLiteral("obsbot-client-screenshot.ini"));
        QFile::remove(copy);
        if (QFile::exists(path)) QFile::copy(path, copy);
        QFile::setPermissions(copy, QFile::ReadOwner | QFile::WriteOwner);
        auto s = std::make_unique<QSettings>(copy, QSettings::IniFormat);
        s->remove(QStringLiteral("window/geometry"));
        s->setValue(QStringLiteral("preview/on"), true);
        return s;
    }
    return std::make_unique<QSettings>(path, QSettings::IniFormat);
}

std::unique_ptr<QLockFile> acquireInstanceLock(const QString &runtimeDir)
{
    const QString dir = runtimeDir.isEmpty() ? QDir::tempPath() : runtimeDir;
    auto lock = std::make_unique<QLockFile>(QDir(dir).filePath(QStringLiteral("obsbot-client.lock")));
    if (!lock->tryLock(200)) return nullptr;
    return lock;
}

InstanceChannel::InstanceChannel(const QString &runtimeDir, QObject *parent)
    : QObject(parent),
      m_path(QDir(runtimeDir.isEmpty() ? QDir::tempPath() : runtimeDir).filePath(QStringLiteral("obsbot-client.sock")))
{
}

InstanceChannel::~InstanceChannel()
{
    if (m_server) m_server->close();  // removes the socket file
}

bool InstanceChannel::listen()
{
    if (m_server) return m_server->isListening();
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    QLocalServer::removeServer(m_path);  // left over from a crash
    if (!m_server->listen(m_path)) return false;
    connect(m_server, &QLocalServer::newConnection, this, [this]() {
        while (QLocalSocket *c = m_server->nextPendingConnection()) {
            connect(c, &QLocalSocket::readyRead, c, [this, c]() {
                const QByteArray line = c->readAll().trimmed();
                if (line.startsWith("raise")) {
                    c->write("ok\n");
                    c->flush();
                    emit raiseRequested(cleanToken(line.mid(5).trimmed()));
                }
                c->disconnectFromServer();
            });
            connect(c, &QLocalSocket::disconnected, c, &QObject::deleteLater);
        }
    });
    return true;
}

QString InstanceChannel::defaultActivationToken()
{
    return qEnvironmentVariable("XDG_ACTIVATION_TOKEN");
}

QString InstanceChannel::cleanToken(const QByteArray &raw)
{
    if (raw.size() > 512) return {};
    for (char ch : raw)
        if (ch <= ' ' || ch > '~') return {};
    return QString::fromLatin1(raw);
}

bool InstanceChannel::notifyRunning(int timeoutMs, const QString &token) const
{
    QLocalSocket s;
    s.connectToServer(m_path);
    if (!s.waitForConnected(timeoutMs)) return false;
    const QString t = cleanToken(token.toLatin1());
    s.write(t.isEmpty() ? QByteArray("raise\n") : "raise " + t.toLatin1() + "\n");
    if (!s.waitForBytesWritten(timeoutMs)) return false;
    return s.waitForReadyRead(timeoutMs) && s.readAll().startsWith("ok");
}

void raiseWindow(QWidget &window, const QString &activationToken)
{
    // Qt's Wayland activation reads (and then clears) this variable when the
    // window asks for focus.
    if (!activationToken.isEmpty()) qputenv("XDG_ACTIVATION_TOKEN", activationToken.toLatin1());
    if (window.isMinimized()) window.setWindowState(window.windowState() & ~Qt::WindowMinimized);
    window.show();
    window.raise();
    window.activateWindow();
}

void preferSoftwareVideo()
{
    // "," is a list with no device types; an empty value counts as unset.
    for (const char *var : {"QT_FFMPEG_DECODING_HW_DEVICE_TYPES", "QT_FFMPEG_ENCODING_HW_DEVICE_TYPES"})
        if (!qEnvironmentVariableIsSet(var)) qputenv(var, ",");
}

void startWithoutPreview(MainWindow &window, QSettings &settings)
{
    const QString key = QStringLiteral("preview/on");
    const QVariant saved = settings.value(key);
    window.setPreviewOn(false);
    if (saved.isValid()) settings.setValue(key, saved);
    else settings.remove(key);
}

StallWatcher::StallWatcher(int thresholdMs, QObject *parent) : QObject(parent), m_threshold(thresholdMs)
{
    connect(&m_timer, &QTimer::timeout, this, &StallWatcher::tick);
}

void StallWatcher::start()
{
    m_clock.start();
    m_last = 0;
    m_timer.start(10);
}

void StallWatcher::tick()
{
    const qint64 now = m_clock.elapsed();
    const qint64 gap = now - m_last;
    m_last = now;
    if (gap > m_threshold) {
        ++m_count;
        emit stalled(gap, now);
    }
    m_worst = std::max(m_worst, gap);
}

}  // namespace obsbot::app
