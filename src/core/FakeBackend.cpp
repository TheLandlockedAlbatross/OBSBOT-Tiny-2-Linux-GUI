#include "FakeBackend.h"

#include <QMutexLocker>
#include <QThread>
#include <algorithm>
#include <cmath>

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
    s.info.name = QStringLiteral("OBSBOT_FAKE00000000001");
    for (Control c : allControls()) s.controls[size_t(c)] = controlSpec(c).def;
    s.controls[size_t(Control::BootMode)] = int(TrackMode::Off);
    s.bootPosition = GimbalPosition{};
    s.cameraPresets = QList<CameraPreset>{};
    return s;
}

FakeBackend::FakeBackend() : FakeBackend(Options{}) {}

FakeBackend::FakeBackend(Options opts) : m_opts(opts), m_truth(defaultTruth())
{
    m_clock.start();
    for (Control c : allControls()) m_caps[size_t(c)] = defaultCaps(c);
}

void FakeBackend::setCaps(Control c, const ControlCaps &caps)
{
    QMutexLocker l(&m_mutex);
    m_caps[size_t(c)] = caps;
}

void FakeBackend::ignoreControl(Control c, bool ignore)
{
    QMutexLocker l(&m_mutex);
    m_ignored.set(size_t(c), ignore);
}

void FakeBackend::ignoreCalls(const QString &name, bool ignore)
{
    QMutexLocker l(&m_mutex);
    m_ignoredCalls.removeAll(name);
    if (ignore) m_ignoredCalls << name;
}

void FakeBackend::setControlTruth(Control c, int value)
{
    QMutexLocker l(&m_mutex);
    m_truth.controls[size_t(c)] = value;
}

static double towards(double from, double to, double speed)
{
    return from == to ? 0.0 : (to > from ? speed : -speed);
}

double FakeBackend::yawSpeed() const
{
    QMutexLocker l(&m_mutex);
    integrateSpeedLocked();
    return m_moving ? towards(m_truth.yaw, m_targetYaw, m_moveYawSpeed) : m_yawSpeed;
}

double FakeBackend::pitchSpeed() const
{
    QMutexLocker l(&m_mutex);
    integrateSpeedLocked();
    return m_moving ? towards(m_truth.pitch, m_targetPitch, m_movePitchSpeed) : m_pitchSpeed;
}

void FakeBackend::integrateSpeedLocked() const
{
    const qint64 now = m_clock.elapsed();
    const double dt = (now - m_speedSince) / 1000.0;
    m_speedSince = now;
    if (m_moving) {
        auto step = [dt](double from, double to, double speed) {
            const double d = to - from, most = speed * dt;
            return std::abs(d) <= most ? to : from + (d > 0 ? most : -most);
        };
        m_truth.yaw = step(m_truth.yaw, m_targetYaw, m_moveYawSpeed);
        m_truth.pitch = step(m_truth.pitch, m_targetPitch, m_movePitchSpeed);
        if (m_truth.yaw == m_targetYaw && m_truth.pitch == m_targetPitch) m_moving = false;
        return;
    }
    if (m_yawSpeed == 0.0 && m_pitchSpeed == 0.0) return;
    // The real gimbal stops at its mechanical ends, not at the app's limits.
    m_truth.yaw = std::clamp(m_truth.yaw + m_yawSpeed * dt, kYawMin, kYawMax);
    m_truth.pitch = std::clamp(m_truth.pitch + m_pitchSpeed * dt, -90.0, 90.0);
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
    return !m_severed && m_opts.plugged && m_clock.elapsed() - m_pluggedAt >= m_opts.detectDelayMs;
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
    integrateSpeedLocked();
    m_truth = s;
}

void FakeBackend::sever()
{
    QMutexLocker l(&m_mutex);
    m_severed = true;
}

CameraState FakeBackend::truth() const
{
    QMutexLocker l(&m_mutex);
    integrateSpeedLocked();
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
    // Like the SDK: these settings come with the status block.
    const ControlSet fromStatus = controlsFrom(ControlSource::SdkStatus);
    for (int i = 0; i < kControlCount; ++i)
        if (fromStatus.test(size_t(i)) && m_caps[size_t(i)].readable) state.controls[size_t(i)] = reportedLocked(i);
    return Result::success();
}

Result FakeBackend::readGimbal(double &yaw, double &pitch)
{
    delay();
    QMutexLocker l(&m_mutex);
    if (!visibleLocked()) return Result::failure(-1, QStringLiteral("unplugged"));
    if (m_failReads) return Result::failure(-3, QStringLiteral("read timeout"));
    integrateSpeedLocked();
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
    if (r.ok && !m_ignoredCalls.contains(QLatin1String("setZoom"))) {
        m_truth.zoom = clampZoom(zoom);
        if (m_opts.fovIsCrop) m_truth.fov = fovForZoom(m_truth.zoom);
    }
    return r;
}

Result FakeBackend::setAutoZoom(bool on)
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("setAutoZoom:%1").arg(on), true);
    if (r.ok && !m_ignoredCalls.contains(QLatin1String("setAutoZoom"))) m_truth.autoZoom = on;
    return r;
}

Result FakeBackend::setFov(Fov fov)
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("setFov:%1").arg(fovLabel(fov)), true);
    if (r.ok && !m_ignoredCalls.contains(QLatin1String("setFov"))) {
        m_truth.fov = fov;
        if (m_opts.fovIsCrop) m_truth.zoom = zoomForFov(fov);
    }
    return r;
}

Result FakeBackend::aim(double yaw, double pitch)
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("aim:%1,%2").arg(yaw, 0, 'f', 1).arg(pitch, 0, 'f', 1), true);
    if (r.ok && !m_ignoredCalls.contains(QLatin1String("aim"))) {
        m_moving = false;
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
        m_moving = false;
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
    if (r.ok && !m_ignoredCalls.contains(QLatin1String("setAwake"))) m_truth.run = awake ? RunState::Awake : RunState::Asleep;
    return r;
}

void FakeBackend::readCapabilities(ControlCapsArray &caps)
{
    QMutexLocker l(&m_mutex);
    caps = m_caps;
}

Result FakeBackend::readControls(const ControlSet &which, CameraState &state)
{
    delay();
    QMutexLocker l(&m_mutex);
    if (!visibleLocked()) return Result::failure(-1, QStringLiteral("unplugged"));
    if (m_failReads) return Result::failure(-3, QStringLiteral("read timeout"));
    for (int i = 0; i < kControlCount; ++i)
        if (which.test(size_t(i)) && m_caps[size_t(i)].supported && m_caps[size_t(i)].readable)
            state.controls[size_t(i)] = reportedLocked(i);
    return Result::success();
}

std::optional<int> FakeBackend::reportedLocked(int i) const
{
    if (m_lagUntil[size_t(i)] > m_clock.elapsed()) return m_lagValue[size_t(i)];
    return m_truth.controls[size_t(i)];
}

Result FakeBackend::setControl(Control c, int value)
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("setControl:%1=%2").arg(controlSpec(c).key).arg(value), false);
    if (!r.ok) return r;
    const ControlCaps &k = m_caps[size_t(c)];
    if (!k.supported || !k.writable) return Result::unsupported();
    if (m_opts.controlReadbackLagMs > 0) {
        m_lagValue[size_t(c)] = reportedLocked(int(c));
        m_lagUntil[size_t(c)] = m_clock.elapsed() + m_opts.controlReadbackLagMs;
    }
    if (!m_ignored.test(size_t(c))) m_truth.controls[size_t(c)] = value;
    return r;
}

Result FakeBackend::gimbalSpeed(double yawSpeed, double pitchSpeed)
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("gimbalSpeed:%1,%2").arg(yawSpeed, 0, 'f', 1).arg(pitchSpeed, 0, 'f', 1), true);
    if (!r.ok) return r;
    integrateSpeedLocked();
    m_moving = false;
    m_yawSpeed = yawSpeed;
    m_pitchSpeed = pitchSpeed;
    return r;
}

Result FakeBackend::gimbalMoveTo(double yaw, double pitch, double yawSpeed, double pitchSpeed)
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("gimbalMoveTo:%1,%2@%3,%4")
                                  .arg(yaw, 0, 'f', 1)
                                  .arg(pitch, 0, 'f', 1)
                                  .arg(yawSpeed, 0, 'f', 1)
                                  .arg(pitchSpeed, 0, 'f', 1),
                              true);
    if (!r.ok) return r;
    integrateSpeedLocked();
    m_yawSpeed = m_pitchSpeed = 0;
    // The real gimbal stops at its mechanical ends, not at the app's limits.
    m_targetYaw = std::clamp(yaw, kYawMin, kYawMax);
    m_targetPitch = std::clamp(pitch, -90.0, 90.0);
    m_moveYawSpeed = std::abs(yawSpeed);
    m_movePitchSpeed = std::abs(pitchSpeed);
    m_moving = true;
    return r;
}

Result FakeBackend::gimbalStop()
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("gimbalStop"), false);
    if (!r.ok) return r;
    integrateSpeedLocked();
    m_yawSpeed = 0;
    m_pitchSpeed = 0;
    m_moving = false;
    return r;
}

Result FakeBackend::readCameraPresets(QList<CameraPreset> &out)
{
    delay();
    QMutexLocker l(&m_mutex);
    if (!visibleLocked()) return Result::failure(-1, QStringLiteral("unplugged"));
    out = m_presets;
    return Result::success();
}

Result FakeBackend::storeCameraPreset(const CameraPreset &p)
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("storePreset:%1:%2").arg(p.id).arg(p.name), false);
    if (!r.ok) return r;
    if (p.id < 0 || p.id >= kCameraPresetSlots) return Result::failure(-2, QStringLiteral("bad slot"));
    if (m_ignoredCalls.contains(QLatin1String("storePreset"))) return r;
    for (auto &e : m_presets) {
        if (e.id == p.id) {
            e = p;
            return r;
        }
    }
    m_presets.append(p);
    std::sort(m_presets.begin(), m_presets.end(), [](const CameraPreset &a, const CameraPreset &b) { return a.id < b.id; });
    return r;
}

Result FakeBackend::deleteCameraPreset(int id)
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("deletePreset:%1").arg(id), false);
    if (!r.ok) return r;
    m_presets.removeIf([id](const CameraPreset &p) { return p.id == id; });
    return r;
}

Result FakeBackend::renameCameraPreset(int id, const QString &name)
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("renamePreset:%1:%2").arg(id).arg(name), false);
    if (!r.ok) return r;
    for (auto &e : m_presets)
        if (e.id == id) e.name = name;
    return r;
}

Result FakeBackend::gotoCameraPreset(int id)
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("gotoPreset:%1").arg(id), true);
    if (!r.ok) return r;
    for (const auto &e : m_presets) {
        if (e.id == id) {
            m_moving = false;
            m_truth.yaw = e.position.yaw;
            m_truth.pitch = e.position.pitch;
            m_truth.zoom = e.position.zoom;
            return r;
        }
    }
    return Result::failure(-2, QStringLiteral("no such preset"));
}

Result FakeBackend::readBootPosition(GimbalPosition &out)
{
    delay();
    QMutexLocker l(&m_mutex);
    if (!visibleLocked()) return Result::failure(-1, QStringLiteral("unplugged"));
    out = m_truth.bootPosition.value_or(GimbalPosition{});
    return Result::success();
}

Result FakeBackend::setBootPosition(const GimbalPosition &p)
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("setBootPosition:%1,%2,%3").arg(p.yaw, 0, 'f', 1).arg(p.pitch, 0, 'f', 1).arg(p.zoom, 0, 'f', 2), false);
    if (r.ok && !m_ignoredCalls.contains(QLatin1String("setBootPosition"))) m_truth.bootPosition = p;
    return r;
}

Result FakeBackend::gotoBootPosition()
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("gotoBootPosition"), true);
    if (!r.ok) return r;
    const GimbalPosition p = m_truth.bootPosition.value_or(GimbalPosition{});
    m_moving = false;
    m_truth.yaw = p.yaw;
    m_truth.pitch = p.pitch;
    m_truth.zoom = p.zoom;
    return r;
}

Result FakeBackend::resetBootPosition()
{
    delay();
    QMutexLocker l(&m_mutex);
    Result r = setterPrologue(QStringLiteral("resetBootPosition"), false);
    if (r.ok) m_truth.bootPosition = GimbalPosition{};
    return r;
}

}  // namespace obsbot
