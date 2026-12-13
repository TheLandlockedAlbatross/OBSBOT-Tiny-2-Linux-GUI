// Hardware smoke test: drives a REAL camera through CameraClient + SdkBackend.
// Not part of the default test run (configure with -DOBSBOT_HW_TESTS=ON).
// Only runtime state is touched: tracking mode, gimbal, zoom, sleep/wake.
// Never touches boot mode, auto-sleep, FOV or auto-zoom (they may persist).
// Puts back what it changes: tracking mode, gimbal position, zoom and
// sleep state are restored to what they were when it started.
#include "CameraClient.h"
#include "SdkBackend.h"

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

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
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

    std::printf("hw_smoke: %s (%d failure%s) in %.1f s\n", failures ? "FAILED" : "passed", failures,
                failures == 1 ? "" : "s", total.elapsed() / 1000.0);
    QElapsedTimer stop;
    stop.start();
    const bool clean = c.shutdown(2000);
    std::printf("  worker stopped %s in %lld ms\n", clean ? "cleanly" : "NOT cleanly", (long long)stop.elapsed());
    std::fflush(stdout);
    _exit(failures ? 1 : 0);
}
