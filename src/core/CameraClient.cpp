#include "CameraClient.h"

#include <QElapsedTimer>
#include <cmath>

namespace obsbot {

namespace {
constexpr double kAimTolerance = 1.5;   // degrees
constexpr double kZoomTolerance = 0.06; // 1x..4x units
}

CameraClient::CameraClient(std::unique_ptr<ICameraBackend> backend, QObject *parent)
    : QObject(parent), m_thread(new QThread)
{
    qRegisterMetaType<obsbot::CameraState>();
    qRegisterMetaType<obsbot::Command>();
    qRegisterMetaType<obsbot::TrackMode>();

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

    for (auto &ch : m_channels) ch.setSender([this](const Command &c) { dispatch(c); });

    m_holdTimer.setInterval(250);
    connect(&m_holdTimer, &QTimer::timeout, this, [this]() {
        checkResponding();
        releaseHolds();
        recompute();
    });
    m_searchTimer.setSingleShot(true);
    connect(&m_searchTimer, &QTimer::timeout, this, &CameraClient::stateChanged);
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
    emit trackingRefused(wanted);
    emit message(modeRefusedText(wanted), true);
}

void CameraClient::onCommandFinished(const Command &cmd, bool ok, const QString &error)
{
    heard();
    m_channels[cmd.channel()].finished(cmd.id);
    if (!ok) {
        for (auto &h : m_holds)
            if (h.active && h.id == cmd.id) h.active = false;
        // If the camera went away meanwhile, the disconnect message says it all.
        if (!error.isEmpty() && m_device.connected) emit message(error, true);
    } else {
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
    case FieldCount: break;
    }
    return true;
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
            if (f == FieldMode && m_device.connected && !busy) modeRefused(m_desired.mode);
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

}  // namespace obsbot
