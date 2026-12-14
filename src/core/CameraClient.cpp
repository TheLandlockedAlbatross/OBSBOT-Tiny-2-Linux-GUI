#include "CameraClient.h"

#include <QElapsedTimer>
#include <algorithm>
#include <cmath>

namespace obsbot {

namespace {
constexpr double kAimTolerance = 1.5;   // degrees
constexpr double kZoomTolerance = 0.06; // 1x..4x units

bool samePosition(const GimbalPosition &a, const GimbalPosition &b)
{
    return std::abs(a.yaw - b.yaw) <= kAimTolerance && std::abs(a.pitch - b.pitch) <= kAimTolerance &&
           std::abs(a.zoom - b.zoom) <= kZoomTolerance;
}

bool samePresets(const std::optional<QList<CameraPreset>> &a, const std::optional<QList<CameraPreset>> &b)
{
    if (a.has_value() != b.has_value()) return false;
    if (!a) return true;
    if (a->size() != b->size()) return false;
    for (qsizetype i = 0; i < a->size(); ++i) {
        const CameraPreset &x = (*a)[i], &y = (*b)[i];
        if (x.id != y.id || x.name != y.name || !samePosition(x.position, y.position)) return false;
    }
    return true;
}

void sortPresets(QList<CameraPreset> &l)
{
    std::sort(l.begin(), l.end(), [](const CameraPreset &a, const CameraPreset &b) { return a.id < b.id; });
}
}  // namespace

CameraClient::CameraClient(std::unique_ptr<ICameraBackend> backend, QObject *parent)
    : QObject(parent), m_thread(new QThread)
{
    qRegisterMetaType<obsbot::CameraState>();
    qRegisterMetaType<obsbot::Command>();
    qRegisterMetaType<obsbot::TrackMode>();
    qRegisterMetaType<obsbot::Control>();
    qRegisterMetaType<obsbot::FailureKind>();
    qRegisterMetaType<obsbot::CameraClient::Field>();

    auto mono = std::make_shared<QElapsedTimer>();
    mono->start();
    m_clock = [mono]() { return mono->elapsed(); };

    m_thread->setObjectName(QStringLiteral("camera-worker"));
    m_controller = new CameraController(std::move(backend));
    m_controller->moveToThread(m_thread);
    connect(m_controller, &CameraController::stateChanged, this, &CameraClient::onDeviceState, Qt::QueuedConnection);
    connect(m_controller, &CameraController::commandFinished, this, &CameraClient::onCommandFinished,
            Qt::QueuedConnection);
    connect(m_controller, &CameraController::pollCompleted, this, &CameraClient::onPollCompleted, Qt::QueuedConnection);
    // Emitted from the backend's thread; queued so it reaches us even while
    // the worker is stuck in a camera call.
    connect(m_controller, &CameraController::deviceEvent, this, &CameraClient::onDeviceEvent, Qt::QueuedConnection);
    connect(m_controller, &CameraController::gimbalSpeedStopped, this, &CameraClient::onGimbalSpeedStopped,
            Qt::QueuedConnection);

    for (auto &ch : m_channels) ch.setSender([this](const Command &c) { dispatch(c); });

    m_holdTimer.setInterval(250);
    connect(&m_holdTimer, &QTimer::timeout, this, [this]() {
        checkResponding();
        releaseHolds();
        recompute();
    });
    m_searchTimer.setSingleShot(true);
    connect(&m_searchTimer, &QTimer::timeout, this, &CameraClient::stateChanged);
    // Renew a speed move well inside the worker's dead-man time.
    m_speedTimer.setInterval(250);
    connect(&m_speedTimer, &QTimer::timeout, this, &CameraClient::sendSpeed);
}

CameraClient::~CameraClient()
{
    shutdown();
}

void CameraClient::start()
{
    if (m_started) return;
    m_started = true;
    m_startedAt = now();
    m_lastHeard = m_startedAt;
    m_thread->start();
    QMetaObject::invokeMethod(m_controller, &CameraController::start, Qt::QueuedConnection);
    m_holdTimer.start();
    m_searchTimer.start(m_searchMs);
}

bool CameraClient::shutdown(int timeoutMs)
{
    if (m_stopped) return true;
    m_stopped = true;
    m_holdTimer.stop();
    m_searchTimer.stop();
    m_speedTimer.stop();
    CameraController *ctl = m_controller;
    m_controller = nullptr;
    if (!m_thread->isRunning()) {
        delete ctl;
        delete m_thread;
        m_thread = nullptr;
        return true;
    }
    // Stop the backend, schedule the controller's deletion and end the event
    // loop, all on the worker and in that order, after whatever call it is in.
    // Deferred deletions run when the thread finishes, so the controller (and
    // its timers) die on their own thread.
    QMetaObject::invokeMethod(ctl, [ctl]() {
        ctl->stop();
        ctl->deleteLater();
        QThread::currentThread()->quit();
    }, Qt::QueuedConnection);
    if (!m_thread->wait(timeoutMs)) {
        // A camera call is stuck. The steps above still run once it returns;
        // the thread object then deletes itself. Don't wait for it.
        QThread *t = m_thread;
        m_thread = nullptr;
        connect(t, &QThread::finished, t, &QObject::deleteLater);
        return false;
    }
    delete m_thread;
    m_thread = nullptr;
    return true;
}

bool CameraClient::isSearching() const
{
    if (m_everConnected || m_stopped) return false;
    if (m_startedAt < 0) return true;  // about to start looking
    return now() - m_startedAt < m_searchMs;
}

void CameraClient::setPreferredFraming(TrackMode m)
{
    if (isSelectable(m)) m_preferred = m;
}

// ---- worker messages ----------------------------------------------------

void CameraClient::heard()
{
    m_lastHeard = now();
    if (!m_responding) {
        m_responding = true;
        emit respondingChanged(true);
    }
}

void CameraClient::checkResponding()
{
    if (!m_started || m_stopped || !m_responding) return;
    if (now() - m_lastHeard <= m_stuckMs) return;
    m_responding = false;
    // Show the camera's last known values instead of "pending" forever.
    for (auto &h : m_holds) h.active = false;
    for (auto &h : m_controlHolds) h.active = false;
    emit respondingChanged(false);
    if (m_device.connected)
        emit message(QStringLiteral("The camera is not answering. If this lasts, unplug it and plug it back in."), true);
    recompute();
}

void CameraClient::onDeviceEvent(const QString &serial, bool added)
{
    if (added) {
        m_lostLocally = false;
        return;
    }
    // Normally the worker notices an unplug within a poll. If it is stuck in a
    // camera call it cannot, so show the loss now.
    if (!m_responding && m_device.connected && (serial.isEmpty() || serial == m_device.info.serial)) {
        m_lostLocally = true;
        applyDeviceState(CameraState{});
    }
}

void CameraClient::onDeviceState(const CameraState &s)
{
    heard();
    if (m_lostLocally) {
        if (s.connected) return;  // stale: the worker has not seen the unplug yet
        m_lostLocally = false;
    }
    applyDeviceState(s);
}

void CameraClient::applyDeviceState(const CameraState &s)
{
    const bool wasConnected = m_device.connected;
    m_device = s;
    if (s.connected) m_everConnected = true;
    if (isSelectable(s.mode)) m_preferred = s.mode;

    if (wasConnected != s.connected) {
        for (auto &ch : m_channels) ch.reset();
        for (auto &h : m_holds) h = Hold{};
        for (auto &h : m_controlHolds) h = Hold{};
        m_speedTimer.stop();
        m_desired = s;
        emit connectionChanged(s.connected);
    }

    // A mode change the camera started but then abandoned (the Tiny 2 does this
    // for single-person tracking when nobody is in view) is reported, not hidden.
    Hold &mh = m_holds[FieldMode];
    if (mh.active && s.connected) {
        if (s.mode == TrackMode::Switching) {
            mh.sawSwitching = true;
        } else if (mh.sawSwitching && s.mode != m_desired.mode && !channelBusy(mh.channel)) {
            mh.active = false;
            modeRefused(m_desired.mode);
        }
    }
    releaseHolds();
    recompute();
}

void CameraClient::onPollCompleted(bool ok)
{
    heard();
    if (ok) checkRefusal();
}

// The Tiny 2 drops a refused mode within a few hundred ms, often between two
// polls, so "Switching" is not always seen. After the command has finished, a
// couple of fresh reads that still disagree are enough.
void CameraClient::checkRefusal()
{
    Hold &mh = m_holds[FieldMode];
    if (!mh.active || !mh.finished || !m_device.connected || channelBusy(mh.channel)) return;
    const TrackMode seen = m_device.mode;
    if (seen == m_desired.mode || seen == TrackMode::Switching || seen == TrackMode::Unknown) return;
    ++mh.mismatches;
    if (mh.mismatches >= m_refusalPolls && now() - mh.finishedAt >= m_refusalMinMs) {
        mh.active = false;
        modeRefused(m_desired.mode);
        recompute();
    }
}

CameraClient::TrackingPhase CameraClient::trackingPhase() const
{
    if (!m_holds[FieldMode].active) return TrackingPhase::Settled;
    return isTracking(m_desired.mode) ? TrackingPhase::Starting : TrackingPhase::Stopping;
}

QString CameraClient::modeRefusedText(TrackMode wanted)
{
    switch (wanted) {
    case TrackMode::FullBody:
    case TrackMode::UpperBody:
    case TrackMode::CloseUp:
    case TrackMode::Headless:
    case TrackMode::LowerBody:
        return QStringLiteral("The camera did not start %1 tracking: it needs to see a person. "
                              "Step into the picture and try again (T).")
            .arg(trackModeLabel(wanted).toLower());
    case TrackMode::Off: return QStringLiteral("The camera did not turn tracking off. Try again (T).");
    default: break;
    }
    return QStringLiteral("The camera did not switch to %1 mode. Try again.").arg(trackModeLabel(wanted).toLower());
}

void CameraClient::modeRefused(TrackMode wanted)
{
    const QString text = modeRefusedText(wanted);
    emit trackingRefused(wanted);
    emit fieldFailed(FieldMode, FailureKind::Refused, text);
    emit message(text, true);
}

void CameraClient::failField(Field f, FailureKind kind, const QString &text)
{
    emit fieldFailed(f, kind, text);
    emit message(text, true);
}

void CameraClient::failControl(Control c, FailureKind kind, const QString &text)
{
    emit controlFailed(c, kind, text);
    emit message(text, true);
}

QString CameraClient::refusedText(Field f, const CameraState &desired)
{
    switch (f) {
    case FieldZoom: return QStringLiteral("The camera did not change zoom.");
    case FieldFov: return QStringLiteral("The camera did not change its field of view.");
    case FieldAim: return QStringLiteral("The camera did not move to the position asked for.");
    case FieldRun:
        return desired.run == RunState::Asleep ? QStringLiteral("The camera did not go to sleep.")
                                               : QStringLiteral("The camera did not wake up.");
    case FieldAutoZoom: return QStringLiteral("The camera did not change auto-zoom.");
    case FieldPresets: return QStringLiteral("The camera's saved positions did not change as asked.");
    case FieldBootPosition: return QStringLiteral("The camera did not change its start position.");
    case FieldMode:
    case FieldCount: break;
    }
    return modeRefusedText(desired.mode);
}

void CameraClient::onGimbalSpeedStopped(bool atLimit)
{
    heard();
    // Whatever stopped it, the move is over: renewing would restart it
    // without anyone asking. Holding again starts a new one.
    m_speedTimer.stop();
    if (atLimit)
        emit message(QStringLiteral("The camera stops tilting down here: further down is its sleep gesture."), false);
    emit gimbalSpeedStopped(atLimit);
}

void CameraClient::onCommandFinished(const Command &cmd, bool ok, const QString &error, int code)
{
    heard();
    m_channels[cmd.channel()].finished(cmd.id);
    if (!ok) {
        const FailureKind kind = code == kUnsupportedCode ? FailureKind::Unsupported : FailureKind::Error;
        // If the camera went away meanwhile, the disconnect message says it all.
        const bool tell = !error.isEmpty() && m_device.connected;
        for (int f = 0; f < FieldCount; ++f) {
            Hold &h = m_holds[f];
            if (!h.active || h.id != cmd.id) continue;
            h.active = false;
            if (tell && !h.silent) emit fieldFailed(Field(f), kind, error);
        }
        for (int c = 0; c < kControlCount; ++c) {
            Hold &h = m_controlHolds[c];
            if (!h.active || h.id != cmd.id) continue;
            h.active = false;
            if (tell) emit controlFailed(Control(c), kind, error);
        }
        if (cmd.kind == Command::GimbalSpeed) m_speedTimer.stop();
        if (tell) emit message(error, true);
    } else {
        // The time a setting has to show its new value starts when it was
        // written, not when it was asked for (the HDR interval, a busy
        // worker or a slow camera may have held the write back).
        for (auto &h : m_controlHolds)
            if (h.active && h.id == cmd.id) h.until = std::max(h.until, now() + m_holdMs);
        Hold &mh = m_holds[FieldMode];
        if (mh.active && mh.id == cmd.id) {
            mh.finished = true;
            mh.finishedAt = now();
            mh.mismatches = 0;
        }
    }
    releaseHolds();
    recompute();
}

// ---- holds (optimistic values) -------------------------------------------

bool CameraClient::channelBusy(Command::Channel ch) const
{
    return m_channels[ch].inFlight() || m_channels[ch].hasPending();
}

bool CameraClient::matches(Field f) const
{
    switch (f) {
    case FieldMode: return m_device.mode == m_desired.mode;
    case FieldZoom: return m_device.zoomKnown && std::abs(m_device.zoom - m_desired.zoom) <= kZoomTolerance;
    case FieldFov: return m_device.fov == m_desired.fov;
    case FieldAim:
        return m_device.gimbalKnown && std::abs(m_device.yaw - m_desired.yaw) <= kAimTolerance &&
               std::abs(m_device.pitch - m_desired.pitch) <= kAimTolerance;
    case FieldRun: return m_device.run == m_desired.run;
    case FieldAutoZoom: return m_device.autoZoom == m_desired.autoZoom;
    case FieldPresets: return samePresets(m_device.cameraPresets, m_desired.cameraPresets);
    case FieldBootPosition:
        return m_device.bootPosition && m_desired.bootPosition &&
               samePosition(*m_device.bootPosition, *m_desired.bootPosition);
    case FieldCount: break;
    }
    return true;
}

bool CameraClient::matchesControl(int c) const
{
    return m_device.controls[size_t(c)] == m_desired.controls[size_t(c)];
}

void CameraClient::releaseHolds()
{
    const qint64 t = now();
    for (int f = 0; f < FieldCount; ++f) {
        Hold &h = m_holds[f];
        if (!h.active) continue;
        // While a command is on its way the camera's reading is not yet
        // meaningful, unless the camera has stopped answering altogether.
        const bool busy = channelBusy(h.channel);
        if (busy && m_responding) continue;
        if (!busy && matches(Field(f))) {
            h.active = false;
        } else if (t >= h.until) {
            h.active = false;
            if (!m_device.connected || busy || h.silent) continue;
            if (f == FieldMode) modeRefused(m_desired.mode);
            else failField(Field(f), FailureKind::Refused, refusedText(Field(f), m_desired));
        }
    }
    for (int c = 0; c < kControlCount; ++c) {
        Hold &h = m_controlHolds[c];
        if (!h.active) continue;
        const bool busy = channelBusy(h.channel);
        if (busy && m_responding) continue;
        if (!busy && matchesControl(c)) {
            h.active = false;
            if (m_desired.controls[size_t(c)]) emit controlConfirmed(Control(c), *m_desired.controls[size_t(c)]);
        } else if (t >= h.until) {
            h.active = false;
            if (!m_device.connected || busy) continue;
            failControl(Control(c), FailureKind::Refused,
                        QStringLiteral("The camera kept %1 at %2.")
                            .arg(controlSpec(Control(c)).label.toLower(),
                                 m_device.controls[size_t(c)]
                                     ? controlValueLabel(Control(c), *m_device.controls[size_t(c)])
                                     : QStringLiteral("its value")));
        }
    }
}

void CameraClient::hold(Field f, quint64 id, int extraMs)
{
    Hold &h = m_holds[f];
    h.active = true;
    h.id = id;
    h.until = now() + m_holdMs + extraMs;
    h.finished = false;
    h.mismatches = 0;
    h.silent = false;
}

void CameraClient::recompute()
{
    CameraState d = m_device;
    if (m_holds[FieldMode].active) d.mode = m_desired.mode;
    if (m_holds[FieldZoom].active) {
        d.zoom = m_desired.zoom;
        d.zoomKnown = true;
    }
    if (m_holds[FieldFov].active) d.fov = m_desired.fov;
    if (m_holds[FieldAim].active) {
        d.yaw = m_desired.yaw;
        d.pitch = m_desired.pitch;
        d.gimbalKnown = true;
    }
    if (m_holds[FieldRun].active) d.run = m_desired.run;
    if (m_holds[FieldAutoZoom].active) d.autoZoom = m_desired.autoZoom;
    if (m_holds[FieldPresets].active) d.cameraPresets = m_desired.cameraPresets;
    if (m_holds[FieldBootPosition].active) d.bootPosition = m_desired.bootPosition;
    for (int c = 0; c < kControlCount; ++c)
        if (m_controlHolds[c].active) d.controls[size_t(c)] = m_desired.controls[size_t(c)];
    m_display = d;
    emit stateChanged();
}

// ---- sending ------------------------------------------------------------

Command CameraClient::make(Command::Kind kind)
{
    Command c;
    c.kind = kind;
    c.id = m_nextId++;
    return c;
}

void CameraClient::dispatch(const Command &cmd)
{
    if (cmd.kind == Command::SetControl && int(cmd.control) >= 0 && int(cmd.control) < kControlCount) {
        // The worker holds a write back until the setting's minimum interval
        // since the last one has passed; mirror that to show the wait.
        qint64 &at = m_controlWriteAt[size_t(cmd.control)];
        const qint64 gap = qint64(controlMinIntervalMs(cmd.control) * m_intervalScale);
        const qint64 t = now();
        at = gap > 0 && at > 0 && t - at < gap ? at + gap : t;
    }
    emit commandSent(cmd);
    if (!m_controller || m_stopped) return;
    CameraController *ctl = m_controller;
    QMetaObject::invokeMethod(ctl, [ctl, cmd]() { ctl->execute(cmd); }, Qt::QueuedConnection);
}

void CameraClient::submit(const Command &cmd)
{
    m_channels[cmd.channel()].submit(cmd);
}

void CameraClient::submitGimbal(const Command &cmd)
{
    Coalescer &ch = m_channels[Command::ChGimbal];
    ch.submit(cmd);
    // If this move replaced one that was to turn tracking off first, it now
    // carries that step, so the pending "tracking off" follows this command.
    const auto &p = ch.pending();
    Hold &mh = m_holds[FieldMode];
    if (p && p->id == cmd.id && p->stopTrackingFirst && !cmd.stopTrackingFirst && mh.active &&
        mh.channel == Command::ChGimbal)
        mh.id = cmd.id;
}

bool CameraClient::guard(bool needsAwake)
{
    if (!m_device.connected) {
        emit message(QStringLiteral("No camera is connected. Plug the OBSBOT in by USB; it is found automatically."),
                     true);
        return false;
    }
    if (!m_responding) {
        // Do not queue requests blind behind a stuck call.
        emit message(QStringLiteral("The camera is not answering, so nothing was sent. If this lasts, unplug it and "
                                    "plug it back in."),
                     true);
        return false;
    }
    if (needsAwake && m_display.run == RunState::Asleep) {
        emit message(QStringLiteral("The camera is asleep. Press S (or Wake) first."), true);
        return false;
    }
    return true;
}

int CameraClient::replacedCommandCount() const
{
    int n = 0;
    for (const auto &c : m_channels) n += c.replacedCount();
    return n;
}

// ---- requests -----------------------------------------------------------

void CameraClient::setTrackMode(TrackMode m)
{
    if (m != TrackMode::Off && !isSelectable(m)) return;
    if (!guard(true)) return;
    Command c = make(Command::SetTrackMode);
    c.mode = m;
    m_desired.mode = m;
    if (isSelectable(m)) m_preferred = m;
    // Mode changes take the camera a second or two; hold a bit longer.
    m_holds[FieldMode].channel = Command::ChMode;
    m_holds[FieldMode].sawSwitching = false;
    hold(FieldMode, c.id, 2500);
    submit(c);
    recompute();
}

void CameraClient::setTracking(bool on)
{
    setTrackMode(on ? m_preferred : TrackMode::Off);
}

void CameraClient::toggleTracking()
{
    setTracking(!isTracking(m_display.mode));
}

void CameraClient::setZoom(double zoom)
{
    if (!guard(true)) return;
    Command c = make(Command::SetZoom);
    c.value = clampZoom(zoom);
    m_desired.zoom = c.value;
    m_holds[FieldZoom].channel = Command::ChZoom;
    hold(FieldZoom, c.id);
    submit(c);
    recompute();
}

void CameraClient::stepZoom(double delta)
{
    setZoom((m_display.zoomKnown ? m_display.zoom : 1.0) + delta);
}

void CameraClient::setAutoZoom(bool on)
{
    if (!guard(true)) return;
    Command c = make(Command::SetAutoZoom);
    c.flag = on;
    m_desired.autoZoom = on;
    m_holds[FieldAutoZoom].channel = Command::ChAutoZoom;
    hold(FieldAutoZoom, c.id);
    submit(c);
    recompute();
}

void CameraClient::setFov(Fov fov)
{
    if (fov == Fov::Unknown || !guard(true)) return;
    Command c = make(Command::SetFov);
    c.fov = fov;
    m_desired.fov = fov;
    m_holds[FieldFov].channel = Command::ChFov;
    hold(FieldFov, c.id);
    // The camera reports a field of view as zoom (a crop): show the zoom it
    // will report, without a refusal of its own if it does not.
    m_desired.zoom = zoomForFov(fov);
    m_holds[FieldZoom].channel = Command::ChFov;
    hold(FieldZoom, c.id);
    m_holds[FieldZoom].silent = true;
    submit(c);
    recompute();
}

void CameraClient::cycleFov()
{
    setFov(nextFov(m_display.fov));
}

void CameraClient::aim(double yaw, double pitch)
{
    if (!guard(true)) return;
    m_speedTimer.stop();  // an aim takes over from a speed move
    Command c = make(Command::Aim);
    c.value = clampYaw(yaw);
    c.value2 = clampPitch(pitch);
    if (isTracking(m_display.mode)) {
        c.stopTrackingFirst = true;
        m_desired.mode = TrackMode::Off;
        m_holds[FieldMode].channel = Command::ChGimbal;
        m_holds[FieldMode].sawSwitching = false;
        hold(FieldMode, c.id, 2500);
        emit message(QStringLiteral("Tracking is off while you aim by hand. Press T to turn it back on."), false);
    }
    m_desired.yaw = c.value;
    m_desired.pitch = c.value2;
    m_holds[FieldAim].channel = Command::ChGimbal;
    hold(FieldAim, c.id);
    submitGimbal(c);
    recompute();
}

void CameraClient::nudgeAim(double dYaw, double dPitch)
{
    const double y = m_display.gimbalKnown ? m_display.yaw : 0.0;
    const double p = m_display.gimbalKnown ? m_display.pitch : 0.0;
    aim(y + dYaw, p + dPitch);
}

void CameraClient::recentre()
{
    if (!guard(true)) return;
    m_speedTimer.stop();
    Command c = make(Command::Recentre);
    if (isTracking(m_display.mode)) {
        c.stopTrackingFirst = true;
        m_desired.mode = TrackMode::Off;
        m_holds[FieldMode].channel = Command::ChGimbal;
        m_holds[FieldMode].sawSwitching = false;
        hold(FieldMode, c.id, 2500);
        emit message(QStringLiteral("Tracking is off so the camera can stay centred. Press T to turn it back on."),
                     false);
    }
    m_desired.yaw = 0;
    m_desired.pitch = 0;
    m_holds[FieldAim].channel = Command::ChGimbal;
    hold(FieldAim, c.id, 1500);
    submitGimbal(c);
    recompute();
}

void CameraClient::setAwake(bool awake)
{
    if (!guard(false)) return;
    Command c = make(Command::SetAwake);
    c.flag = awake;
    m_desired.run = awake ? RunState::Awake : RunState::Asleep;
    m_holds[FieldRun].channel = Command::ChRun;
    hold(FieldRun, c.id, 3000);
    submit(c);
    recompute();
}

void CameraClient::toggleAwake()
{
    setAwake(m_display.run == RunState::Asleep);
}

void CameraClient::refresh()
{
    submit(make(Command::Refresh));
}

// ---- settings ---------------------------------------------------------------

const ControlCaps &CameraClient::controlCaps(Control c) const
{
    static const ControlCaps none;
    const int i = int(c);
    return i >= 0 && i < kControlCount ? m_device.caps[size_t(i)] : none;
}

std::optional<int> CameraClient::controlValue(Control c) const
{
    const int i = int(c);
    return i >= 0 && i < kControlCount ? m_display.controls[size_t(i)] : std::nullopt;
}

std::optional<int> CameraClient::deviceControlValue(Control c) const
{
    const int i = int(c);
    return i >= 0 && i < kControlCount ? m_device.controls[size_t(i)] : std::nullopt;
}

bool CameraClient::isPending(Control c) const
{
    const int i = int(c);
    return i >= 0 && i < kControlCount && m_controlHolds[size_t(i)].active;
}

bool CameraClient::controlTakesEffect(Control c) const
{
    return obsbot::controlTakesEffect(c, m_display.controls);
}

int CameraClient::controlWaitMs(Control c) const
{
    if (!isPending(c)) return 0;
    return int(std::max<qint64>(0, m_controlWriteAt[size_t(c)] - now()));
}

bool CameraClient::guardControl(Control c)
{
    const int i = int(c);
    if (i < 0 || i >= kControlCount) return false;
    const QString label = controlSpec(c).label;
    if (!m_device.connected || !m_responding) {
        const QString text = !m_device.connected
                                 ? QStringLiteral("No camera is connected. Plug the OBSBOT in by USB; it is found "
                                                  "automatically.")
                                 : QStringLiteral("The camera is not answering, so %1 was not changed.").arg(label.toLower());
        failControl(c, FailureKind::NotReady, text);
        return false;
    }
    if (!isWritable(c)) {
        failControl(c, FailureKind::Unsupported,
                    isSupported(c) ? QStringLiteral("%1 can only be read on this camera.").arg(label)
                                   : QStringLiteral("This camera does not have %1.").arg(label.toLower()));
        return false;
    }
    if (!controlTakesEffect(c)) {
        const Control gov = *governingControl(c);
        failControl(c, FailureKind::Inactive,
                    QStringLiteral("%1 has no effect while %2 is on. Turn that off first.")
                        .arg(label, gov == Control::ExposureMode ? QStringLiteral("automatic exposure")
                                                                 : controlSpec(gov).label.toLower()));
        return false;
    }
    return true;
}

void CameraClient::holdControl(Control c, quint64 id)
{
    Hold &h = m_controlHolds[size_t(c)];
    h = Hold{};
    h.active = true;
    h.id = id;
    h.until = now() + m_holdMs;
    h.channel = Command::Channel(Command::ChControlBase + int(c));
}

void CameraClient::setControl(Control c, int value)
{
    if (!guardControl(c)) return;
    const auto v = normaliseControlValue(c, value, controlCaps(c));
    if (!v) {
        failControl(c, FailureKind::Refused,
                    QStringLiteral("%1 cannot be set to %2.").arg(controlSpec(c).label).arg(value));
        return;
    }
    Command cmd = make(Command::SetControl);
    cmd.control = c;
    cmd.intValue = *v;
    m_desired.controls[size_t(c)] = *v;
    holdControl(c, cmd.id);
    submit(cmd);
    recompute();
}

// ---- gimbal speed -----------------------------------------------------------

void CameraClient::setGimbalSpeed(double yawSpeed, double pitchSpeed)
{
    yawSpeed = clampGimbalSpeed(yawSpeed);
    pitchSpeed = clampGimbalSpeed(pitchSpeed);
    if (yawSpeed == 0.0 && pitchSpeed == 0.0) {
        stopGimbal();
        return;
    }
    if (!guard(true)) return;
    m_speedYaw = yawSpeed;
    m_speedPitch = pitchSpeed;
    // A speed move takes over from a pending aim.
    m_holds[FieldAim].active = false;
    sendSpeed();
    m_speedTimer.start();
}

void CameraClient::sendSpeed()
{
    if (!m_device.connected) {
        m_speedTimer.stop();
        return;
    }
    Command c = make(Command::GimbalSpeed);
    c.value = m_speedYaw;
    c.value2 = m_speedPitch;
    if (isTracking(m_display.mode)) {
        c.stopTrackingFirst = true;
        m_desired.mode = TrackMode::Off;
        m_holds[FieldMode].channel = Command::ChGimbal;
        m_holds[FieldMode].sawSwitching = false;
        hold(FieldMode, c.id, 2500);
        emit message(QStringLiteral("Tracking is off while you move the camera by hand. Press T to turn it back on."),
                     false);
    }
    submitGimbal(c);
    recompute();
}

void CameraClient::stopGimbal()
{
    const bool was = m_speedTimer.isActive();
    m_speedTimer.stop();
    if (!was || !m_device.connected) return;
    submit(make(Command::GimbalStop));
}

// ---- camera presets -----------------------------------------------------------

QList<CameraPreset> CameraClient::cameraPresets() const
{
    return m_display.cameraPresets.value_or(QList<CameraPreset>{});
}

int CameraClient::freeCameraPresetSlot() const
{
    const QList<CameraPreset> l = cameraPresets();
    for (int slot = 0; slot < kCameraPresetSlots; ++slot) {
        bool used = false;
        for (const auto &p : l) used = used || p.id == slot;
        if (!used) return slot;
    }
    return -1;
}

void CameraClient::holdPresets(const QList<CameraPreset> &want, quint64 id, Command::Channel ch)
{
    m_desired.cameraPresets = want;
    m_holds[FieldPresets].channel = ch;
    hold(FieldPresets, id);
}

void CameraClient::saveCameraPreset(int slot, const QString &name)
{
    if (slot < 0 || slot >= kCameraPresetSlots) {
        failField(FieldPresets, FailureKind::Refused,
                  QStringLiteral("The camera keeps %1 positions; there is no slot %2.").arg(kCameraPresetSlots).arg(slot + 1));
        return;
    }
    if (!guard(false)) return;
    if (!m_device.gimbalKnown) {
        failField(FieldPresets, FailureKind::NotReady, QStringLiteral("The camera's position is not known yet."));
        return;
    }
    CameraPreset p;
    p.id = slot;
    p.name = name.trimmed();
    p.position = {m_device.yaw, m_device.pitch, m_device.zoomKnown ? m_device.zoom : 1.0};
    storePreset(p);
}

void CameraClient::restoreCameraPreset(const CameraPreset &p)
{
    if (p.id < 0 || p.id >= kCameraPresetSlots) {
        failField(FieldPresets, FailureKind::Refused,
                  QStringLiteral("The camera keeps %1 positions; there is no slot %2.").arg(kCameraPresetSlots).arg(p.id + 1));
        return;
    }
    if (!guard(false)) return;
    CameraPreset q = p;
    q.name = p.name.trimmed();
    q.position = {clampYaw(p.position.yaw), clampPitch(p.position.pitch), clampZoom(p.position.zoom)};
    storePreset(q);
}

void CameraClient::storePreset(const CameraPreset &p)
{
    Command c = make(Command::PresetStore);
    c.intValue = p.id;
    c.text = p.name;
    c.value = p.position.yaw;
    c.value2 = p.position.pitch;
    c.value3 = p.position.zoom;
    QList<CameraPreset> want = cameraPresets();
    want.removeIf([&p](const CameraPreset &e) { return e.id == p.id; });
    want.append(p);
    sortPresets(want);
    holdPresets(want, c.id, Command::ChPresets);
    submit(c);
    recompute();
}

void CameraClient::deleteCameraPreset(int slot)
{
    if (!guard(false)) return;
    Command c = make(Command::PresetDelete);
    c.intValue = slot;
    QList<CameraPreset> want = cameraPresets();
    want.removeIf([slot](const CameraPreset &e) { return e.id == slot; });
    holdPresets(want, c.id, Command::ChPresets);
    submit(c);
    recompute();
}

void CameraClient::renameCameraPreset(int slot, const QString &name)
{
    if (!guard(false)) return;
    Command c = make(Command::PresetRename);
    c.intValue = slot;
    c.text = name.trimmed();
    QList<CameraPreset> want = cameraPresets();
    bool found = false;
    for (auto &e : want) {
        if (e.id == slot) {
            e.name = c.text;
            found = true;
        }
    }
    if (!found) {
        failField(FieldPresets, FailureKind::Refused, QStringLiteral("There is no saved position %1 to rename.").arg(slot + 1));
        return;
    }
    holdPresets(want, c.id, Command::ChPresets);
    submit(c);
    recompute();
}

void CameraClient::gotoCameraPreset(int slot)
{
    if (!guard(true)) return;
    const QList<CameraPreset> l = cameraPresets();
    const auto it = std::find_if(l.begin(), l.end(), [slot](const CameraPreset &e) { return e.id == slot; });
    if (it == l.end()) {
        failField(FieldAim, FailureKind::Refused, QStringLiteral("There is no saved position %1 in the camera.").arg(slot + 1));
        return;
    }
    Command c = make(Command::PresetGoto);
    c.intValue = slot;
    if (isTracking(m_display.mode)) {
        c.stopTrackingFirst = true;
        m_desired.mode = TrackMode::Off;
        m_holds[FieldMode].channel = Command::ChGimbal;
        m_holds[FieldMode].sawSwitching = false;
        hold(FieldMode, c.id, 2500);
        emit message(QStringLiteral("Tracking is off so the camera can stay at the saved position. Press T to turn it back on."),
                     false);
    }
    m_speedTimer.stop();
    m_desired.yaw = it->position.yaw;
    m_desired.pitch = it->position.pitch;
    m_holds[FieldAim].channel = Command::ChGimbal;
    hold(FieldAim, c.id, 1500);
    submitGimbal(c);
    recompute();
}

// ---- boot position ----------------------------------------------------------

void CameraClient::setBootPositionHere()
{
    if (!guard(false)) return;
    if (!m_device.gimbalKnown) {
        failField(FieldBootPosition, FailureKind::NotReady, QStringLiteral("The camera's position is not known yet."));
        return;
    }
    sendBootPosition({m_device.yaw, m_device.pitch, m_device.zoomKnown ? m_device.zoom : 1.0});
}

void CameraClient::setBootPosition(const GimbalPosition &p)
{
    if (!guard(false)) return;
    sendBootPosition({clampYaw(p.yaw), clampPitch(p.pitch), clampZoom(p.zoom)});
}

void CameraClient::sendBootPosition(const GimbalPosition &p)
{
    Command c = make(Command::BootPosSet);
    c.value = p.yaw;
    c.value2 = p.pitch;
    c.value3 = p.zoom;
    m_desired.bootPosition = p;
    m_holds[FieldBootPosition].channel = Command::ChBoot;
    hold(FieldBootPosition, c.id);
    submit(c);
    recompute();
}

void CameraClient::resetBootPosition()
{
    if (!guard(false)) return;
    Command c = make(Command::BootPosReset);
    // The default is the camera's to choose; nothing to show meanwhile.
    submit(c);
}

void CameraClient::gotoBootPosition()
{
    if (!guard(true)) return;
    Command c = make(Command::BootPosGoto);
    if (isTracking(m_display.mode)) {
        c.stopTrackingFirst = true;
        m_desired.mode = TrackMode::Off;
        m_holds[FieldMode].channel = Command::ChGimbal;
        m_holds[FieldMode].sawSwitching = false;
        hold(FieldMode, c.id, 2500);
        emit message(QStringLiteral("Tracking is off so the camera can stay at its start position. Press T to turn it back on."),
                     false);
    }
    m_speedTimer.stop();
    if (m_display.bootPosition) {
        m_desired.yaw = m_display.bootPosition->yaw;
        m_desired.pitch = m_display.bootPosition->pitch;
        m_holds[FieldAim].channel = Command::ChGimbal;
        hold(FieldAim, c.id, 1500);
    }
    submitGimbal(c);
    recompute();
}

}  // namespace obsbot
