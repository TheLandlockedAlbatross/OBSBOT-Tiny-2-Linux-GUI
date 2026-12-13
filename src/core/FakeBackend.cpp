#include "FakeBackend.h"

#include <QMutexLocker>
#include <QThread>

namespace obsbot {

static CameraState defaultTruth()
{
    CameraState s;
    s.connected = true;
    s.info = {QStringLiteral("OBSBOT Tiny 2 (simulated)"), QStringLiteral("6.0.10.1"), QStringLiteral("FAKE00000000001")};
    s.run = RunState::Awake;
    s.mode = TrackMode::UpperBody;
    s.zoomKnown = true;
    s.zoom = 1.4;
    s.fov = Fov::Wide86;
    s.gimbalKnown = true;
    s.yaw = 12.0;
    s.pitch = -6.0;
    s.autoSleepSeconds = 0;
    return s;
}

FakeBackend::FakeBackend() : FakeBackend(Options{}) {}

FakeBackend::FakeBackend(Options opts) : m_opts(opts), m_truth(defaultTruth())
{
    m_clock.start();
}

void FakeBackend::delay() const
{
    int ms;
    {
        QMutexLocker l(&m_mutex);
        ms = m_opts.latencyMs;
    }
    if (ms > 0) QThread::msleep(ms);
}

bool FakeBackend::visibleLocked() const
{
    return m_opts.plugged && m_clock.elapsed() - m_pluggedAt >= m_opts.detectDelayMs;
}

void FakeBackend::plug()
{
    QString serial;
    {
        QMutexLocker l(&m_mutex);
        m_opts.plugged = true;
        m_pluggedAt = m_clock.elapsed();
        serial = m_truth.info.serial;
    }
    notify(serial, true);
}

void FakeBackend::unplug()
{
    QString serial;
    {
        QMutexLocker l(&m_mutex);
        m_opts.plugged = false;
        serial = m_truth.info.serial;
    }
    notify(serial, false);
}

void FakeBackend::notify(const QString &serial, bool added)
{
    // Like the SDK: the callback runs on the caller's thread, and stop() does
    // not return while it runs.
    QMutexLocker l(&m_cbMutex);
    if (m_onChanged) m_onChanged(serial, added);
}

void FakeBackend::setLatency(int ms)
{
    QMutexLocker l(&m_mutex);
    m_opts.latencyMs = ms;
}

void FakeBackend::failNextCalls(int n, int code)
{
    QMutexLocker l(&m_mutex);
    m_failSetters = n;
    m_failCode = code;
}

void FakeBackend::failReads(bool fail)
{
    QMutexLocker l(&m_mutex);
    m_failReads = fail;
}

void FakeBackend::setPersonInView(bool on)
{
    QMutexLocker l(&m_mutex);
    m_opts.personInView = on;
}

void FakeBackend::setTruth(const CameraState &s)
{
    QMutexLocker l(&m_mutex);
    m_truth = s;
}

CameraState FakeBackend::truth() const
{
    QMutexLocker l(&m_mutex);
    return m_truth;
}

QStringList FakeBackend::calls() const
{
    QMutexLocker l(&m_mutex);
    return m_calls;
}

int FakeBackend::setterCallCount() const
{
    QMutexLocker l(&m_mutex);
    return int(m_calls.size());
}

void FakeBackend::clearCalls()
{
    QMutexLocker l(&m_mutex);
    m_calls.clear();
}

void FakeBackend::start(DevicesChanged onDevicesChanged)
{
    QMutexLocker l(&m_cbMutex);
    m_onChanged = std::move(onDevicesChanged);
}

void FakeBackend::stop()
{
    QMutexLocker l(&m_cbMutex);
    m_onChanged = nullptr;
}

std::optional<DeviceInfo> FakeBackend::findDevice()
{
    QMutexLocker l(&m_mutex);
    if (!visibleLocked()) return std::nullopt;
    return m_truth.info;
}

Result FakeBackend::readStatus(CameraState &state)
{
    delay();
    QMutexLocker l(&m_mutex);
    if (!visibleLocked()) return Result::failure(-1, QStringLiteral("unplugged"));
    if (m_failReads) return Result::failure(-3, QStringLiteral("read timeout"));
    if (m_switchUntil >= 0 && m_clock.elapsed() >= m_switchUntil) {
        m_truth.mode = m_switchTarget;
        m_switchUntil = -1;
    }
    state.run = m_truth.run;
    state.mode = m_switchUntil >= 0 ? TrackMode::Switching : m_truth.mode;
    state.zoomKnown = true;
    state.zoom = m_truth.zoom;
    state.fovReported = m_opts.reportsFov;
    if (m_opts.reportsFov) state.fov = m_truth.fov;
    state.autoSleepSeconds = m_truth.autoSleepSeconds;
    return Result::success();
}

Result FakeBackend::readGimbal(double &yaw, double &pitch)
{
    delay();
    QMutexLocker l(&m_mutex);
    if (!visibleLocked()) return Result::failure(-1, QStringLiteral("unplugged"));
    if (m_failReads) return Result::failure(-3, QStringLiteral("read timeout"));
    yaw = m_truth.yaw;
    pitch = m_truth.pitch;
    return Result::success();
}

void FakeBackend::requestFreshStatus() {}

Result FakeBackend::setterPrologue(const QString &call, bool needsAwake)
{
    // Caller holds the lock.
    m_calls << call;
    if (!visibleLocked()) return Result::failure(-1, QStringLiteral("unplugged"));
    if (m_failSetters > 0) {
        --m_failSetters;
        return Result::failure(m_failCode, QStringLiteral("injected failure"));
    }
    if (needsAwake && m_truth.run == RunState::Asleep)
        return Result::failure(-2, QStringLiteral("camera asleep"));
    return Result::success();
}

Result FakeBackend::setTrackMode(TrackMode mode)
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("setTrackMode:%1").arg(trackModeLabel(mode)), true);
    if (!r.ok) return r;
    const SdkMode sm = toSdkMode(mode);
    if (sm.mode == sdkmode::Human && !m_opts.personInView) mode = TrackMode::Off;  // nobody to lock on to
    if (m_opts.modeSwitchMs > 0) {
        m_switchTarget = mode;
        m_switchUntil = m_clock.elapsed() + m_opts.modeSwitchMs;
    } else {
        m_truth.mode = mode;
    }
    return r;
}

Result FakeBackend::setZoom(double zoom)
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("setZoom:%1").arg(zoom, 0, 'f', 2), true);
    if (r.ok) m_truth.zoom = clampZoom(zoom);
    return r;
}

Result FakeBackend::setAutoZoom(bool on)
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("setAutoZoom:%1").arg(on), true);
    if (r.ok) m_truth.autoZoom = on;
    return r;
}

Result FakeBackend::setFov(Fov fov)
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("setFov:%1").arg(fovLabel(fov)), true);
    if (r.ok) m_truth.fov = fov;
    return r;
}

Result FakeBackend::aim(double yaw, double pitch)
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("aim:%1,%2").arg(yaw, 0, 'f', 1).arg(pitch, 0, 'f', 1), true);
    if (r.ok) {
        m_truth.yaw = clampYaw(yaw);
        m_truth.pitch = clampPitch(pitch);
    }
    return r;
}

Result FakeBackend::recentre()
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("recentre"), true);
    if (r.ok) {
        m_truth.yaw = 0;
        m_truth.pitch = 0;
    }
    return r;
}

Result FakeBackend::setAwake(bool awake)
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("setAwake:%1").arg(awake), false);
    if (r.ok) m_truth.run = awake ? RunState::Awake : RunState::Asleep;
    return r;
}

}  // namespace obsbot
