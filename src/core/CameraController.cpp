#include "CameraController.h"

#include "DeviceEventRelay.h"

#include <QTimer>
#include <chrono>
#include <cmath>

namespace obsbot {

CameraController::CameraController(std::unique_ptr<ICameraBackend> backend, QObject *parent)
    : QObject(parent), m_backend(std::move(backend)), m_relay(std::make_shared<DeviceEventRelay>())
{
}

CameraController::~CameraController()
{
    stop();
}

void CameraController::start()
{
    if (m_running) return;
    m_running = true;

    if (!m_timer) {
        m_timer = new QTimer(this);
        connect(m_timer, &QTimer::timeout, this, &CameraController::pollNow);
        m_quick = new QTimer(this);
        m_quick->setSingleShot(true);
        connect(m_quick, &QTimer::timeout, this, &CameraController::pollNow);
        m_deadman = new QTimer(this);
        m_deadman->setSingleShot(true);
        connect(m_deadman, &QTimer::timeout, this, [this]() { stopSpeed(true, false); });
        m_guard = new QTimer(this);
        connect(m_guard, &QTimer::timeout, this, &CameraController::speedGuard);
    }

    // The backend calls this from its own thread. The relay is cleared in
    // stop(), which always runs before this object is destroyed, so `this` is
    // alive whenever the lambda runs.
    m_relay->set([this](const QString &serial, bool added) {
        emit deviceEvent(serial, added);
        QMetaObject::invokeMethod(this, &CameraController::onDevicesChanged, Qt::QueuedConnection);
    });
    m_backend->start([relay = m_relay](const QString &serial, bool added) { relay->notify(serial, added); });

    m_timer->start(m_timing.searchPollMs);
    pollNow();
}

void CameraController::stop()
{
    if (!m_running) return;
    m_running = false;
    m_relay->clear();  // waits for an event being delivered right now
    if (m_timer) m_timer->stop();
    if (m_quick) m_quick->stop();
    if (m_speedActive && m_state.connected) stopSpeed(false, false);
    m_backend->stop();
}

void CameraController::onDevicesChanged()
{
    pollNow();
}

void CameraController::publish(const CameraState &s)
{
    if (s == m_state) return;
    m_state = s;
    emit stateChanged(m_state);
}

void CameraController::lose(bool unresponsive, const DeviceInfo &info)
{
    m_failures = 0;
    // A camera given up on while it turns would go on to its last target:
    // tell it to stop now (best effort; it may be gone).
    if (m_speedActive) m_backend->gimbalStop();
    m_speedActive = false;
    if (m_deadman) m_deadman->stop();
    if (m_guard) m_guard->stop();
    CameraState s;
    s.unresponsive = unresponsive;
    if (unresponsive) s.info = info;
    publish(s);
    if (m_timer && m_running) m_timer->start(m_timing.searchPollMs);
}

void CameraController::pollNow()
{
    if (!m_running) return;
    const auto info = m_backend->findDevice();
    if (!info) {
        if (m_state.connected || m_state.unresponsive) lose();
        m_failures = 0;
        emit pollCompleted(false);
        return;
    }
    // A different camera under the same connection is a new connection.
    if (m_state.connected && info->serial != m_state.info.serial) lose();

    if (!m_state.connected) {
        CameraState s;
        s.connected = true;
        s.info = *info;
        m_backend->readCapabilities(s.caps);
        // Only a camera that answers counts as connected; one that is found
        // but keeps failing reads is reported as such, without flapping.
        if (!readInto(s)) {
            if (++m_failures >= m_timing.failuresBeforeLost) {
                CameraState u;
                u.unresponsive = true;
                u.info = *info;
                publish(u);
            }
            emit pollCompleted(false);
            return;
        }
        m_failures = 0;
        // Everything else is read once now; only reads, never a write.
        m_backend->readControls(allControlSet(), s);
        readExtras(s, true, true);
        m_pollsSinceSettings = 0;
        m_timer->start(m_timing.connectedPollMs);
        publish(s);
        emit pollCompleted(true);
        return;
    }

    m_backend->requestFreshStatus();  // the SDK's status cache otherwise lags 2-3 s
    CameraState s = m_state;
    const bool ok = readInto(s);
    if (ok) {
        m_failures = 0;
        if (++m_pollsSinceSettings >= m_timing.settingsEveryPolls) {
            m_pollsSinceSettings = 0;
            // Status-block settings came with readStatus; slow ones are only
            // read on connect and after they change.
            m_backend->readControls(allControlSet() & ~controlsFrom(ControlSource::SdkStatus) & ~slowControls(), s);
        }
        publish(s);
    } else if (++m_failures >= m_timing.failuresBeforeLost) {
        lose(true, m_state.info);
    }
    emit pollCompleted(ok);
}

bool CameraController::readInto(CameraState &s)
{
    Result r = m_backend->readStatus(s);
    if (!r.ok) return false;
    double yaw = 0, pitch = 0;
    if (m_backend->readGimbal(yaw, pitch).ok) {
        s.gimbalKnown = true;
        s.yaw = yaw;
        s.pitch = pitch;
    }
    return true;
}

void CameraController::scheduleQuickPoll()
{
    if (m_quick && m_running && !m_quick->isActive()) m_quick->start(m_timing.afterCommandMs);
}

Result CameraController::run(const Command &cmd)
{
    switch (cmd.kind) {
    case Command::SetTrackMode: return m_backend->setTrackMode(cmd.mode);
    case Command::SetZoom: return m_backend->setZoom(clampZoom(cmd.value));
    case Command::SetAutoZoom: return m_backend->setAutoZoom(cmd.flag);
    case Command::SetFov: return m_backend->setFov(cmd.fov);
    case Command::Aim:
    case Command::Recentre:
    case Command::GimbalSpeed:
    case Command::PresetGoto:
    case Command::BootPosGoto: {
        if (cmd.stopTrackingFirst) {
            Result off = m_backend->setTrackMode(TrackMode::Off);
            if (!off.ok) return off;
        }
        if (m_speedActive && cmd.kind != Command::GimbalSpeed) stopSpeed(false, false);
        switch (cmd.kind) {
        case Command::Aim: return m_backend->aim(clampYaw(cmd.value), clampPitch(cmd.value2));
        case Command::Recentre: return m_backend->recentre();
        case Command::GimbalSpeed: return runSpeed(cmd);
        case Command::PresetGoto: return m_backend->gotoCameraPreset(cmd.intValue);
        default: return m_backend->gotoBootPosition();
        }
    }
    case Command::GimbalStop: {
        const bool was = m_speedActive;
        m_speedActive = false;
        m_deadman->stop();
        m_guard->stop();
        Result r = m_backend->gimbalStop();
        // Nothing was moving: stopping is not worth an error.
        return was ? r : Result::success();
    }
    case Command::SetAwake: return m_backend->setAwake(cmd.flag);
    case Command::SetControl: {
        const int i = int(cmd.control);
        if (i < 0 || i >= kControlCount) return Result::unsupported();
        const ControlCaps &caps = m_state.caps[size_t(i)];
        if (!caps.supported || !caps.writable) return Result::unsupported();
        const auto v = normaliseControlValue(cmd.control, cmd.intValue, caps);
        if (!v) return Result::failure(-5, QStringLiteral("value out of range"));
        return m_backend->setControl(cmd.control, *v);
    }
    case Command::PresetStore:
        return m_backend->storeCameraPreset(
            {cmd.intValue, cmd.text, {clampYaw(cmd.value), clampPitch(cmd.value2), clampZoom(cmd.value3)}});
    case Command::PresetDelete: return m_backend->deleteCameraPreset(cmd.intValue);
    case Command::PresetRename: return m_backend->renameCameraPreset(cmd.intValue, cmd.text);
    case Command::BootPosSet:
        return m_backend->setBootPosition({clampYaw(cmd.value), clampPitch(cmd.value2), clampZoom(cmd.value3)});
    case Command::BootPosReset: return m_backend->resetBootPosition();
    case Command::Refresh: break;  // handled in execute()
    }
    return Result::success();
}

Result CameraController::runSpeed(const Command &cmd)
{
    const double yaw = clampGimbalSpeed(cmd.value);
    double pitch = clampGimbalSpeed(cmd.value2);
    if (yaw == 0.0 && pitch == 0.0) {
        const bool was = m_speedActive;
        m_speedActive = false;
        m_deadman->stop();
        m_guard->stop();
        Result r = m_backend->gimbalStop();
        return was ? r : Result::success();
    }
    // The camera is sent a target just ahead of where it is, so it needs a
    // fresh reading; without one it does not move.
    double y = 0, p = 0;
    const Result read = m_backend->readGimbal(y, p);
    if (!read.ok) {
        // A move under way stops as when the guard cannot see; a new one fails.
        if (!m_speedActive) return read;
        stopSpeed(true, false);
        return Result::success();
    }
    // Never tilt down past the limit by hand (further down is the camera's
    // sleep gesture), with the same margin as the guard.
    bool atLimit = false;
    if (pitch > 0 && p + pitch * m_timing.speedGuardMs / 1000.0 >= kPitchMax) {
        atLimit = true;
        pitch = 0.0;
    }
    if (yaw == 0.0 && pitch == 0.0) {
        if (m_speedActive) stopSpeed(false, false);
        emit gimbalSpeedStopped(atLimit);
        return Result::success();
    }
    // An axis that stops moving stays where it is now.
    if (yaw == 0.0 && (!m_speedActive || m_speedYaw != 0.0)) m_holdYaw = y;
    if (pitch == 0.0 && (!m_speedActive || m_speedPitch != 0.0)) m_holdPitch = p;
    m_speedYaw = yaw;
    m_speedPitch = pitch;
    Result r = sendStep(y, p);
    if (!r.ok) {
        if (m_speedActive) stopSpeed(false, false);
        return r;
    }
    m_speedActive = true;
    m_deadman->start(m_timing.speedDeadmanMs);
    if (!m_guard->isActive()) m_guard->start(m_timing.speedGuardMs);
    return r;
}

// The camera goes to a target a short way ahead at the held speed and rests
// there unless the next one arrives: if this process dies or this thread
// stalls, the camera stops by itself within speedLookaheadMs.
Result CameraController::sendStep(double yaw, double pitch)
{
    const double ahead = m_timing.speedLookaheadMs / 1000.0;
    const double ty = m_speedYaw != 0.0 ? clampYaw(yaw + m_speedYaw * ahead) : m_holdYaw;
    const double tp = m_speedPitch != 0.0 ? clampPitch(pitch + m_speedPitch * ahead) : m_holdPitch;
    return m_backend->gimbalMoveTo(ty, tp, std::abs(m_speedYaw), std::abs(m_speedPitch));
}

void CameraController::stopSpeed(bool notify, bool atLimit)
{
    if (!m_speedActive) return;
    m_speedActive = false;
    if (m_deadman) m_deadman->stop();
    if (m_guard) m_guard->stop();
    m_backend->gimbalStop();
    if (notify) emit gimbalSpeedStopped(atLimit);
    scheduleQuickPoll();
}

void CameraController::speedGuard()
{
    if (!m_speedActive) {
        m_guard->stop();
        return;
    }
    double yaw = 0, pitch = 0;
    if (!m_backend->readGimbal(yaw, pitch).ok) {
        // Cannot see where the camera is: no target to give it, and no
        // tilting down blind.
        stopSpeed(true, false);
        return;
    }
    // Stop a little early: the gimbal moves on while the stop travels.
    const double margin = m_speedPitch * m_timing.speedGuardMs / 1000.0;
    if (m_speedPitch > 0 && pitch + margin >= kPitchMax) {
        stopSpeed(true, true);
        return;
    }
    if (!sendStep(yaw, pitch).ok) stopSpeed(true, false);
}

void CameraController::readExtras(CameraState &s, bool presets, bool boot)
{
    if (presets) {
        QList<CameraPreset> list;
        if (m_backend->readCameraPresets(list).ok) s.cameraPresets = list;
    }
    if (boot) {
        GimbalPosition p;
        if (m_backend->readBootPosition(p).ok) s.bootPosition = p;
    }
}

void CameraController::afterCommand(const Command &cmd, const Result &r, CameraState &s)
{
    if (r.ok) {
        // Fields the camera does not report: remember what we set.
        if (cmd.kind == Command::SetAutoZoom) s.autoZoom = cmd.flag;
        if (cmd.kind == Command::SetFov && !s.fovReported) s.fov = cmd.fov;
    }
    // Read back what the command touched, right away, so the UI can confirm
    // it (or see that the camera did not take it).
    switch (cmd.kind) {
    case Command::SetControl:
        if (int(cmd.control) >= 0 && int(cmd.control) < kControlCount) {
            ControlSet which;
            which.set(size_t(cmd.control));
            m_backend->readControls(which, s);
        }
        break;
    case Command::PresetStore:
    case Command::PresetDelete:
    case Command::PresetRename: readExtras(s, true, false); break;
    case Command::BootPosSet:
    case Command::BootPosReset: readExtras(s, false, true); break;
    default: break;
    }
}

void CameraController::execute(const Command &cmd)
{
    if (!m_running) {
        emit commandFinished(cmd, false, QStringLiteral("The app is shutting down."), -1);
        return;
    }
    if (cmd.kind == Command::Refresh) {
        pollNow();
        emit commandFinished(cmd, true, {}, 0);
        return;
    }
    if (!m_state.connected) {
        emit commandFinished(cmd, false, describeFailure(cmd, Result::failure(-1), m_state), -1);
        return;
    }

    if (cmd.kind == Command::SetControl && int(cmd.control) >= 0 && int(cmd.control) < kControlCount) {
        // Too soon after the last write of this setting: wait the rest of the
        // interval without blocking the worker (polls and other commands go on;
        // the client keeps the request pending, and coalesces newer ones).
        const qint64 gap = qint64(controlMinIntervalMs(cmd.control) * m_timing.settingIntervalScale);
        qint64 &last = m_lastWrite[size_t(cmd.control)];
        const qint64 t = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now().time_since_epoch())
                             .count();
        if (gap > 0 && last > 0 && t - last < gap) {
            QTimer::singleShot(int(gap - (t - last)), this, [this, cmd]() { execute(cmd); });
            return;
        }
        last = t;
    }

    Result r = run(cmd);
    if (!r.ok && r.code != kUnsupportedCode && !m_backend->findDevice()) {
        // Unplugged while the command ran: say that, not "try again".
        lose();
    } else {
        CameraState s = m_state;
        afterCommand(cmd, r, s);
        publish(s);
    }
    m_backend->requestFreshStatus();
    scheduleQuickPoll();
    emit commandFinished(cmd, r.ok, r.ok ? QString() : describeFailure(cmd, r, m_state), r.ok ? 0 : r.code);
}

QString CameraController::describeFailure(const Command &cmd, const Result &r, const CameraState &state)
{
    if (!state.connected)
        return QStringLiteral("No camera is connected. Plug the OBSBOT in by USB; it is found automatically.");
    if (state.run == RunState::Asleep && cmd.kind != Command::SetAwake && cmd.kind != Command::SetControl)
        return QStringLiteral("The camera is asleep. Wake it (press S) and try again.");

    QString what;
    switch (cmd.kind) {
    case Command::SetTrackMode:
        what = cmd.mode == TrackMode::Off ? QStringLiteral("The camera did not turn tracking off.")
                                          : QStringLiteral("The camera did not switch to %1 tracking.")
                                                .arg(trackModeLabel(cmd.mode).toLower());
        break;
    case Command::SetZoom: what = QStringLiteral("The camera did not change zoom."); break;
    case Command::SetAutoZoom: what = QStringLiteral("The camera did not change auto-zoom."); break;
    case Command::SetFov: what = QStringLiteral("The camera did not change its field of view."); break;
    case Command::Aim: what = QStringLiteral("The camera did not move."); break;
    case Command::Recentre: what = QStringLiteral("The camera did not recentre."); break;
    case Command::SetAwake:
        what = cmd.flag ? QStringLiteral("The camera did not wake up.") : QStringLiteral("The camera did not go to sleep.");
        break;
    case Command::Refresh: what = QStringLiteral("Could not read the camera."); break;
    case Command::SetControl:
        what = QStringLiteral("The camera did not change %1.").arg(controlSpec(cmd.control).label.toLower());
        break;
    case Command::GimbalSpeed: what = QStringLiteral("The camera did not move."); break;
    case Command::GimbalStop: what = QStringLiteral("The camera did not stop moving."); break;
    case Command::PresetStore: what = QStringLiteral("The camera did not save the position."); break;
    case Command::PresetDelete: what = QStringLiteral("The camera did not delete the position."); break;
    case Command::PresetRename: what = QStringLiteral("The camera did not rename the position."); break;
    case Command::PresetGoto: what = QStringLiteral("The camera did not go to the saved position."); break;
    case Command::BootPosSet: what = QStringLiteral("The camera did not save its start position."); break;
    case Command::BootPosGoto: what = QStringLiteral("The camera did not go to its start position."); break;
    case Command::BootPosReset: what = QStringLiteral("The camera did not reset its start position."); break;
    }
    if (r.code == kUnsupportedCode)
        return what + QStringLiteral(" This camera does not support that.");

    QString why;
    switch (r.code) {
    case -3: why = QStringLiteral(" It did not answer in time."); break;
    case -4: why = QStringLiteral(" It was busy."); break;
    default: break;
    }
    return what + why + QStringLiteral(" Try again; if it keeps failing, unplug the camera and plug it back in.");
}

}  // namespace obsbot
