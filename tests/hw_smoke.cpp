// Hardware smoke test: drives a REAL camera through CameraClient + SdkBackend.
// Not part of the default test run (configure with -DOBSBOT_HW_TESTS=ON).
//
//   hw_smoke [motion] [settings] [features]     (default: all three)
//   hw_smoke killsafe                           (only when named; last)
//
// motion:   tracking mode, aim, coalescing, zoom, sleep/wake, refusal.
// settings: every writable setting the camera reports (image, AI, voice,
//           device; boot mode and auto-sleep included) is changed to another
//           valid value, read back, and put back; at the end every setting
//           is compared with the value it had at the start.
// features: gimbal speed and stop, FOV read as zoom, the camera's own
//           presets (only in a free slot) and the boot position.
// killsafe: aims at 0,0, holds a move right at 20 deg/s for 1.5 s, then
//           exits on the spot: no stop, no cleanup, as if killed. Read the
//           camera afterwards (`obsbot status`, twice, a second apart): it
//           should be at rest near yaw 30-35, not still turning. The other
//           sections' restore promise does not apply to this one.
// Everything it changes is restored: tracking mode, gimbal position, zoom,
// sleep state, every setting, presets and the boot position. FOV and
// auto-zoom are left as found (zoom restored resets the FOV to "none", as it
// was if the camera reported none). It never tilts further down than 30°.
#include "CameraClient.h"
#include "SdkBackend.h"
#include "V4l2Controls.h"

#include <linux/videodev2.h>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QSignalSpy>
#include <QTest>
#include <cmath>
#include <cstdio>
#include <functional>
#include <unistd.h>

using namespace obsbot;

static int failures = 0;

static bool waitFor(const char *what, const std::function<bool()> &cond, int timeoutMs, CameraClient &c)
{
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < timeoutMs) {
        if (cond()) {
            const CameraState &d = c.deviceState();
            std::printf("  ok   %-44s %5lld ms  (mode=%s run=%s zoom=%.2f yaw=%.1f pitch=%.1f)\n", what,
                        (long long)t.elapsed(), qPrintable(trackModeLabel(d.mode)), qPrintable(runStateLabel(d.run)),
                        d.zoom, d.yaw, d.pitch);
            return true;
        }
        QTest::qWait(20);
    }
    const CameraState &d = c.deviceState();
    std::printf("  FAIL %-44s after %d ms (mode=%s run=%s zoom=%.2f yaw=%.1f pitch=%.1f)\n", what, timeoutMs,
                qPrintable(trackModeLabel(d.mode)), qPrintable(runStateLabel(d.run)), d.zoom, d.yaw, d.pitch);
    ++failures;
    return false;
}

static bool near(double a, double b, double tol) { return std::abs(a - b) <= tol; }

// Another valid value for a setting, for a change-and-restore round trip.
static int otherValue(Control k, int v, const ControlCaps &caps)
{
    const ControlSpec &s = controlSpec(k);
    if (s.kind == ControlKind::Toggle) return v ? 0 : 1;
    if (s.kind == ControlKind::Choice) {
        for (const auto &c : s.choices)
            if (c.value != v && c.value >= caps.min && c.value <= caps.max) return c.value;
        return v;
    }
    const int step = std::max(1, caps.step);
    const int delta = std::max(step, ((caps.max - caps.min) / 10) / step * step);
    return v + delta <= caps.max ? v + delta : v - delta;
}

static void settingsSection(CameraClient &c)
{
    std::printf("settings\n");
    QSignalSpy failed(&c, &CameraClient::controlFailed);
    ControlValues start = c.deviceState().controls;
    int tried = 0, skipped = 0;
    for (Control k : allControls()) {
        const ControlSpec &s = controlSpec(k);
        const auto v0 = c.deviceControlValue(k);
        if (!c.isWritable(k) || !v0) {
            if (c.isSupported(k))
                std::printf("  note %-30s read only: %s\n", qPrintable(s.key),
                            v0 ? qPrintable(controlValueLabel(k, *v0)) : "unread");
            continue;
        }
        if (!c.controlTakesEffect(k)) {
            std::printf("  skip %-30s inactive under its automatic mode\n", qPrintable(s.key));
            ++skipped;
            continue;
        }
        const int v1 = otherValue(k, *v0, c.controlCaps(k));
        if (v1 == *v0) continue;
        ++tried;
        failed.clear();
        c.setControl(k, v1);
        const QByteArray what = (s.key + QStringLiteral(" %1 -> %2").arg(*v0).arg(v1)).toUtf8();
        waitFor(what.constData(), [&] { return c.deviceControlValue(k) == v1 || !failed.isEmpty(); }, 8000, c);
        if (!failed.isEmpty()) {
            // A refusal is the camera's answer (reported to the user as such);
            // an error is not.
            const bool refused = failed.first().at(1).value<FailureKind>() == FailureKind::Refused;
            std::printf("  %s %s: %s\n", refused ? "note" : "FAIL", qPrintable(s.key),
                        qPrintable(failed.first().at(2).toString()));
            if (!refused) ++failures;
        }
        c.setControl(k, *v0);
        const QByteArray back = (s.key + QStringLiteral(" restored to %1").arg(*v0)).toUtf8();
        waitFor(back.constData(), [&] { return c.deviceControlValue(k) == v0; }, 8000, c);
    }
    // Every setting as found (a slow read covers the limited zone too).
    c.refresh();
    QTest::qWait(1500);
    int changed = 0;
    for (Control k : allControls()) {
        if (!c.isWritable(k) || !start[size_t(k)]) continue;
        if (c.deviceControlValue(k) != start[size_t(k)]) {
            std::printf("  FAIL %s is %d, was %d at the start\n", qPrintable(controlSpec(k).key),
                        c.deviceControlValue(k).value_or(-999), *start[size_t(k)]);
            ++changed;
        }
    }
    failures += changed;
    std::printf("  %s %d settings changed and restored, %d skipped, %d left different\n", changed ? "FAIL" : "ok  ",
                tried, skipped, changed);
}

// The camera's own digital zoom on its video node. With a FOV preset in
// effect the status block reports zoom 1.00 whatever this is (measured: FOV
// 86 with zoom_absolute 13 reads as 1.00x), so the app's zoom cannot put it
// back; this does, straight through V4L2.
static std::optional<int> v4l2Zoom(std::optional<int> write = std::nullopt)
{
    SystemV4l2Device d;
    const QString node = V4l2Controls::findTiny2Node();
    if (node.isEmpty() || !d.open(node)) return std::nullopt;
    if (write) d.set(V4L2_CID_ZOOM_ABSOLUTE, *write);
    int v = 0;
    const bool ok = d.get(V4L2_CID_ZOOM_ABSOLUTE, v);
    d.close();
    return ok ? std::optional<int>(v) : std::nullopt;
}

static void featuresSection(CameraClient &c)
{
    std::printf("features\n");
    const CameraState first = c.deviceState();
    const auto zoomNode0 = v4l2Zoom();
    c.setTrackMode(TrackMode::Off);
    waitFor("tracking off", [&] { return c.deviceState().mode == TrackMode::Off; }, 8000, c);
    c.aim(0, 0);
    waitFor("aim 0,0", [&] { return near(c.deviceState().yaw, 0, 2) && near(c.deviceState().pitch, 0, 2); }, 6000, c);

    // Speed: moves while renewed, stops when told.
    const double y0 = c.deviceState().yaw;
    c.setGimbalSpeed(20, 0);
    QTest::qWait(700);
    c.stopGimbal();
    waitFor("speed 20 deg/s moved the gimbal", [&] { return std::abs(c.deviceState().yaw - y0) > 5; }, 2000, c);
    QTest::qWait(400);
    const double yStop = c.deviceState().yaw;
    QTest::qWait(600);
    if (!near(c.deviceState().yaw, yStop, 1.0)) {
        std::printf("  FAIL gimbal still moving after stop (%.1f -> %.1f)\n", yStop, c.deviceState().yaw);
        ++failures;
    } else {
        std::printf("  ok   gimbal stopped at yaw %.1f\n", yStop);
    }
    // The dead-man stop: no renewals, the worker stops the camera.
    c.setSpeedRenewMs(100000);
    c.setGimbalSpeed(-20, 0);
    QSignalSpy stopped(&c, &CameraClient::gimbalSpeedStopped);
    waitFor("dead-man stop without renewals", [&] { return !stopped.isEmpty(); }, 3000, c);
    c.setSpeedRenewMs(250);
    c.stopGimbal();

    // FOV is a crop reported as zoom.
    const double zoom0 = c.deviceState().zoom;
    c.setFov(Fov::Narrow65);
    waitFor("FOV 65 reads as zoom 1.45", [&] { return near(c.deviceState().zoom, 1.45, 0.04); }, 8000, c);
    c.setZoom(zoom0);
    waitFor("zoom restored after FOV", [&] { return near(c.deviceState().zoom, zoom0, 0.04); }, 8000, c);

    // Presets, only in a slot that is free (the user's are never touched).
    const int slot = c.freeCameraPresetSlot();
    if (!c.cameraPresetsKnown() || slot < 0) {
        std::printf("  skip presets: %s\n", c.cameraPresetsKnown() ? "no free slot" : "list not read");
    } else {
        c.aim(15, -5);
        waitFor("aim 15,-5", [&] { return near(c.deviceState().yaw, 15, 2); }, 6000, c);
        c.saveCameraPreset(slot, QStringLiteral("hw_smoke"));
        auto has = [&](const QString &name) {
            for (const auto &p : c.deviceState().cameraPresets.value_or(QList<CameraPreset>{}))
                if (p.id == slot && p.name == name) return true;
            return false;
        };
        waitFor("preset saved and listed", [&] { return has(QStringLiteral("hw_smoke")); }, 6000, c);
        c.renameCameraPreset(slot, QStringLiteral("hw_smoke 2"));
        waitFor("preset renamed", [&] { return has(QStringLiteral("hw_smoke 2")); }, 6000, c);
        c.aim(-15, 0);
        waitFor("aim -15,0", [&] { return near(c.deviceState().yaw, -15, 2); }, 6000, c);
        c.gotoCameraPreset(slot);
        waitFor("went to the preset", [&] { return near(c.deviceState().yaw, 15, 2.5); }, 8000, c);
        c.deleteCameraPreset(slot);
        waitFor("preset deleted", [&] { return !has(QStringLiteral("hw_smoke 2")); }, 6000, c);
    }

    // Boot position: set, read back, put back exactly.
    const auto boot0 = c.deviceState().bootPosition;
    if (!boot0) {
        std::printf("  skip boot position: not read\n");
    } else {
        c.aim(10, 0);
        waitFor("aim 10,0", [&] { return near(c.deviceState().yaw, 10, 2); }, 6000, c);
        c.setBootPositionHere();
        waitFor("boot position set (read back)",
                [&] { return c.deviceState().bootPosition && near(c.deviceState().bootPosition->yaw, 10, 2); }, 6000, c);
        c.setBootPosition(*boot0);
        waitFor("boot position restored exactly", [&] {
            const auto b = c.deviceState().bootPosition;
            return b && near(b->yaw, boot0->yaw, 0.05) && near(b->pitch, boot0->pitch, 0.05) &&
                   near(b->zoom, boot0->zoom, 0.005);
        }, 6000, c);
    }

    // Back to where it was.
    c.aim(first.yaw, std::min(first.pitch, 30.0));
    waitFor("aim restored", [&] { return near(c.deviceState().yaw, first.yaw, 2); }, 8000, c);
    c.setZoom(first.zoom);
    waitFor("zoom restored", [&] { return near(c.deviceState().zoom, first.zoom, 0.04); }, 8000, c);
    if (zoomNode0 && v4l2Zoom() != zoomNode0) {
        // Digital zoom first, then the FOV preset it was under (see v4l2Zoom).
        v4l2Zoom(*zoomNode0);
        QTest::qWait(1000);  // let the camera settle before the FOV request
        if (first.fovReported) {
            c.setFov(first.fov);
            waitFor("FOV and status zoom as found", [&] {
                return c.deviceState().fov == first.fov && near(c.deviceState().zoom, first.zoom, 0.04);
            }, 4000, c);
        }
        const auto now = v4l2Zoom();
        std::printf("  %s video node zoom restored to %d (now %d, status zoom %.2f)\n", now == zoomNode0 ? "ok  " : "FAIL",
                    *zoomNode0, now.value_or(-1), c.deviceState().zoom);
        if (now != zoomNode0) ++failures;
    }
    if (isSelectable(first.mode) && first.mode != TrackMode::Off) {
        c.setTrackMode(first.mode);
        QTest::qWait(1500);
        std::printf("  note tracking mode restored to %s (camera reports %s)\n", qPrintable(trackModeLabel(first.mode)),
                    qPrintable(trackModeLabel(c.deviceState().mode)));
    }
}

[[noreturn]] static void killsafeSection(CameraClient &c)
{
    constexpr double kSpeed = 20.0;
    constexpr int kHoldMs = 1500;
    std::printf("killsafe\n");
    c.setTrackMode(TrackMode::Off);
    waitFor("tracking off", [&] { return c.deviceState().mode == TrackMode::Off; }, 8000, c);
    c.aim(0, 0);
    waitFor("aim 0,0", [&] { return near(c.deviceState().yaw, 0, 2) && near(c.deviceState().pitch, 0, 2); }, 6000, c);
    QTest::qWait(500);
    const double y0 = c.deviceState().yaw;
    c.setGimbalSpeed(kSpeed, 0);
    QTest::qWait(kHoldMs);
    const double yLast = c.deviceState().yaw;
    std::printf("  held %.0f deg/s for %.1f s from yaw %.1f (last read %.1f); exiting now without a stop\n", kSpeed,
                kHoldMs / 1000.0, y0, yLast);
    std::printf("  expect: at rest near yaw %.0f-%.0f within a second; still turning = FAIL\n",
                y0 + kSpeed * kHoldMs / 1000.0, y0 + kSpeed * kHoldMs / 1000.0 + kSpeed * 0.25 + 2);
    std::printf("  check:  sleep 1; obsbot status; sleep 2; obsbot status\n");
    std::fflush(stdout);
    _exit(0);  // like SIGKILL: no shutdown, no stop, the SDK connection just goes
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QStringList sections = app.arguments().mid(1);
    if (sections.isEmpty()) sections = {QStringLiteral("motion"), QStringLiteral("settings"), QStringLiteral("features")};
    CameraClient c(std::make_unique<SdkBackend>());
    QObject::connect(&c, &CameraClient::message, [](const QString &m, bool err) {
        std::printf("  %s %s\n", err ? "ERR " : "note", qPrintable(m));
    });
    QElapsedTimer total;
    total.start();
    c.start();
    std::printf("hw_smoke: real camera\n");
    if (!waitFor("camera found", [&] { return c.isConnected(); }, 15000, c)) {
        c.shutdown(1500);
        _exit(1);
    }
    const CameraState first = c.deviceState();
    std::printf("  %s, firmware %s, starting mode %s, %s\n", qPrintable(first.info.model), qPrintable(first.info.firmware),
                qPrintable(trackModeLabel(first.mode)), qPrintable(runStateLabel(first.run)));

    if (!sections.contains(QStringLiteral("motion"))) goto rest;
    {
    // Connecting must not change the mode: watch it for 3 s.
    const TrackMode before = first.mode;
    QTest::qWait(3000);
    if (c.deviceState().mode != before) {
        std::printf("  FAIL mode changed on its own after connect: %s -> %s\n", qPrintable(trackModeLabel(before)),
                    qPrintable(trackModeLabel(c.deviceState().mode)));
        ++failures;
    } else {
        std::printf("  ok   mode unchanged 3 s after connect (%s)\n", qPrintable(trackModeLabel(before)));
    }

    if (c.deviceState().run == RunState::Asleep) {
        c.setAwake(true);
        waitFor("woke up", [&] { return c.deviceState().run == RunState::Awake; }, 8000, c);
    }

    c.setTrackMode(TrackMode::Off);
    waitFor("tracking off (read back)", [&] { return c.deviceState().mode == TrackMode::Off; }, 8000, c);

    c.aim(25, -10);
    waitFor("aim yaw 25 pitch -10", [&] {
        return std::abs(c.deviceState().yaw - 25) < 2 && std::abs(c.deviceState().pitch + 10) < 2;
    }, 6000, c);

    // A burst of 50 small requests (like a drag) must coalesce.
    QElapsedTimer burst;
    burst.start();
    for (int i = 0; i <= 50; ++i) {
        c.aim(25 - i, -10 + i * 0.2);
        QTest::qWait(10);
    }
    std::printf("  note 51 aim requests issued in %lld ms, %d were coalesced away\n", (long long)burst.elapsed(),
                c.replacedCommandCount());
    waitFor("drag ended at yaw -25 pitch 0", [&] {
        return std::abs(c.deviceState().yaw + 25) < 2 && std::abs(c.deviceState().pitch) < 2;
    }, 6000, c);

    c.recentre();
    waitFor("recentred", [&] {
        return std::abs(c.deviceState().yaw) < 2 && std::abs(c.deviceState().pitch) < 2;
    }, 6000, c);

    const double zoom0 = c.deviceState().zoom;
    c.setZoom(2.5);
    waitFor("zoom 2.5x (read back)", [&] { return std::abs(c.deviceState().zoom - 2.5) < 0.06; }, 8000, c);
    c.setZoom(zoom0);
    waitFor("zoom restored", [&] { return std::abs(c.deviceState().zoom - zoom0) < 0.06; }, 8000, c);

    c.setAwake(false);
    waitFor("asleep (read back)", [&] { return c.deviceState().run == RunState::Asleep; }, 8000, c);
    c.setAwake(true);
    waitFor("awake (read back)", [&] { return c.deviceState().run == RunState::Awake; }, 8000, c);

    // Group framing engages without anyone in view.
    c.setTrackMode(TrackMode::Group);
    waitFor("group tracking (read back)", [&] { return c.deviceState().mode == TrackMode::Group; }, 8000, c);
    c.setTrackMode(TrackMode::Off);
    waitFor("tracking off again", [&] { return c.deviceState().mode == TrackMode::Off; }, 8000, c);

    // Single-person tracking: engages if someone is in view, otherwise the
    // camera drops it and the app must say so quickly (no "Switching" needed).
    QSignalSpy refused(&c, &CameraClient::trackingRefused);
    c.setTrackMode(TrackMode::FullBody);
    QElapsedTimer h;
    h.start();
    while (h.elapsed() < 6000 && refused.isEmpty() && c.deviceState().mode != TrackMode::FullBody) QTest::qWait(20);
    if (c.deviceState().mode == TrackMode::FullBody)
        std::printf("  ok   human tracking (normal) engaged after %lld ms\n", (long long)h.elapsed());
    else if (!refused.isEmpty())
        std::printf("  ok   human tracking refused (nobody in view) and reported in %lld ms; camera left %s\n",
                    (long long)h.elapsed(), qPrintable(trackModeLabel(c.deviceState().mode)));
    else {
        std::printf("  FAIL human tracking neither engaged nor reported\n");
        ++failures;
    }
    if (h.elapsed() > 2000 && c.deviceState().mode != TrackMode::FullBody) {
        std::printf("  FAIL refusal took %lld ms (want under 2 s)\n", (long long)h.elapsed());
        ++failures;
    }

    // Put everything back the way it was.
    c.setTrackMode(TrackMode::Off);
    waitFor("tracking off before restoring", [&] { return c.deviceState().mode == TrackMode::Off; }, 8000, c);
    c.aim(first.yaw, first.pitch);
    waitFor("aim restored", [&] {
        return std::abs(c.deviceState().yaw - first.yaw) < 2 && std::abs(c.deviceState().pitch - first.pitch) < 2;
    }, 8000, c);
    c.setZoom(first.zoom);
    waitFor("zoom restored", [&] { return std::abs(c.deviceState().zoom - first.zoom) < 0.06; }, 8000, c);
    if (isSelectable(first.mode)) {
        c.setTrackMode(first.mode);
        // A person mode with nobody in view is dropped by the camera; that is
        // the state it was in, so only report it.
        QTest::qWait(1500);
        std::printf("  note tracking mode restored to %s (camera reports %s)\n", qPrintable(trackModeLabel(first.mode)),
                    qPrintable(trackModeLabel(c.deviceState().mode)));
    }
    if (first.run == RunState::Asleep) {
        c.setAwake(false);
        waitFor("asleep again, as found", [&] { return c.deviceState().run == RunState::Asleep; }, 8000, c);
    }

    }
rest:
    if (sections.contains(QStringLiteral("settings"))) settingsSection(c);
    if (sections.contains(QStringLiteral("features"))) featuresSection(c);
    if (sections.contains(QStringLiteral("killsafe"))) killsafeSection(c);

    std::printf("hw_smoke: %s (%d failure%s) in %.1f s\n", failures ? "FAILED" : "passed", failures,
                failures == 1 ? "" : "s", total.elapsed() / 1000.0);
    QElapsedTimer stop;
    stop.start();
    const bool clean = c.shutdown(2000);
    std::printf("  worker stopped %s in %lld ms\n", clean ? "cleanly" : "NOT cleanly", (long long)stop.elapsed());
    std::fflush(stdout);
    _exit(failures ? 1 : 0);
}
