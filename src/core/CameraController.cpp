#include "CameraController.h"

#include "DeviceEventRelay.h"

#include <QTimer>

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
    case Command::Recentre: {
        if (cmd.stopTrackingFirst) {
            Result off = m_backend->setTrackMode(TrackMode::Off);
            if (!off.ok) return off;
        }
        return cmd.kind == Command::Aim ? m_backend->aim(clampYaw(cmd.value), clampPitch(cmd.value2))
                                        : m_backend->recentre();
    }
    case Command::SetAwake: return m_backend->setAwake(cmd.flag);
    case Command::Refresh: break;  // handled in execute()
    }
    return Result::success();
}

void CameraController::execute(const Command &cmd)
{
    if (!m_running) {
        emit commandFinished(cmd, false, QStringLiteral("The app is shutting down."));
        return;
    }
    if (cmd.kind == Command::Refresh) {
        pollNow();
        emit commandFinished(cmd, true, {});
        return;
    }
    if (!m_state.connected) {
        emit commandFinished(cmd, false, describeFailure(cmd, Result::failure(-1), m_state));
        return;
    }

    Result r = run(cmd);
    if (!r.ok && !m_backend->findDevice()) {
        // Unplugged while the command ran: say that, not "try again".
        lose();
    } else if (r.ok) {
        // Fields the camera does not report: remember what we set.
        CameraState s = m_state;
        if (cmd.kind == Command::SetAutoZoom) s.autoZoom = cmd.flag;
        if (cmd.kind == Command::SetFov && !s.fovReported) s.fov = cmd.fov;
        publish(s);
    }
    m_backend->requestFreshStatus();
    scheduleQuickPoll();
    emit commandFinished(cmd, r.ok, r.ok ? QString() : describeFailure(cmd, r, m_state));
}

QString CameraController::describeFailure(const Command &cmd, const Result &r, const CameraState &state)
{
    if (!state.connected)
        return QStringLiteral("No camera is connected. Plug the OBSBOT in by USB; it is found automatically.");
    if (state.run == RunState::Asleep && cmd.kind != Command::SetAwake)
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
    }

    QString why;
    switch (r.code) {
    case -3: why = QStringLiteral(" It did not answer in time."); break;
    case -4: why = QStringLiteral(" It was busy."); break;
    default: break;
    }
    return what + why + QStringLiteral(" Try again; if it keeps failing, unplug the camera and plug it back in.");
}

}  // namespace obsbot
