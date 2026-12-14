// The settings table (Controls.h) and the V4L2 control backend against a
// stand-in device.
#include "CameraTypes.h"
#include "Controls.h"
#include "V4l2Controls.h"

#include <QDir>
#include <QFile>
#include <QSet>
#include <QTemporaryDir>
#include <QtTest>
#include <cerrno>
#include <linux/videodev2.h>
#include <map>

using namespace obsbot;

namespace {

// A camera's control set, as the ioctls would see it.
class FakeV4l2 : public V4l2Device {
public:
    struct Ctrl {
        Query q;
        int value = 0;
    };
    std::map<uint32_t, Ctrl> ctrls;
    bool openOk = true;
    int openErr = ENOENT;
    int setErr = 0;      // errno for every set, 0 = success
    bool isOpen = false;
    int opens = 0, closes = 0;
    QString lastPath;
    QStringList log;

    void add(uint32_t cid, int min, int max, int step, int def, int value)
    {
        Ctrl c;
        c.q.exists = true;
        c.q.min = min;
        c.q.max = max;
        c.q.step = step;
        c.q.def = def;
        c.value = value;
        ctrls[cid] = c;
    }
    bool open(const QString &path) override
    {
        lastPath = path;
        if (!openOk) {
            m_err = openErr;
            return false;
        }
        ++opens;
        isOpen = true;
        return true;
    }
    void close() override
    {
        if (isOpen) ++closes;
        isOpen = false;
    }
    Query query(uint32_t cid) override
    {
        auto it = ctrls.find(cid);
        if (it == ctrls.end()) {
            m_err = EINVAL;
            return {};
        }
        return it->second.q;
    }
    bool get(uint32_t cid, int &v) override
    {
        if (!isOpen) return false;
        auto it = ctrls.find(cid);
        if (it == ctrls.end()) {
            m_err = EINVAL;
            return false;
        }
        v = it->second.value;
        return true;
    }
    bool set(uint32_t cid, int v) override
    {
        if (!isOpen) return false;
        log << QStringLiteral("%1=%2").arg(cid, 0, 16).arg(v);
        if (setErr) {
            m_err = setErr;
            return false;
        }
        auto it = ctrls.find(cid);
        if (it == ctrls.end()) {
            m_err = EINVAL;
            return false;
        }
        it->second.value = v;
        return true;
    }
    int lastError() const override { return m_err; }

private:
    int m_err = 0;
};

// What a Tiny 2 (firmware 6.0.10.1) reports on its video node.
FakeV4l2 *tiny2(std::unique_ptr<V4l2Device> &owner)
{
    auto *d = new FakeV4l2;
    d->add(V4L2_CID_BRIGHTNESS, 0, 100, 1, 50, 50);
    d->add(V4L2_CID_CONTRAST, 0, 100, 1, 50, 50);
    d->add(V4L2_CID_SATURATION, 0, 100, 1, 50, 50);
    d->add(V4L2_CID_HUE, 0, 100, 1, 50, 50);
    d->add(V4L2_CID_SHARPNESS, 0, 100, 1, 50, 50);
    d->add(V4L2_CID_AUTO_WHITE_BALANCE, 0, 1, 1, 1, 1);
    d->add(V4L2_CID_WHITE_BALANCE_TEMPERATURE, 2000, 10000, 100, 5000, 4800);
    d->add(V4L2_CID_EXPOSURE_AUTO, 0, 3, 1, 0, 0);
    d->add(V4L2_CID_EXPOSURE_ABSOLUTE, 1, 2500, 1, 330, 167);
    d->add(V4L2_CID_GAIN, 1, 64, 1, 1, 64);
    d->add(V4L2_CID_BACKLIGHT_COMPENSATION, 0, 18, 1, 9, 9);
    d->add(V4L2_CID_EXPOSURE_AUTO_PRIORITY, 0, 1, 1, 0, 0);
    d->add(V4L2_CID_POWER_LINE_FREQUENCY, 0, 2, 1, 3, 2);  // default 3 is outside 0..2, as on the camera
    d->add(V4L2_CID_FOCUS_AUTO, 0, 1, 1, 1, 1);
    d->add(V4L2_CID_FOCUS_ABSOLUTE, 0, 100, 1, 0, 22);
    owner.reset(d);
    return d;
}

void addNode(const QString &root, int n, const QString &vid, const QString &pid)
{
    const QString usb = QStringLiteral("%1/sys/devices/usb1/1-%2").arg(root).arg(n);
    const QString iface = usb + QStringLiteral("/1-%1:1.0").arg(n);
    QVERIFY(QDir().mkpath(iface));
    QFile v(usb + "/idVendor"), p(usb + "/idProduct");
    QVERIFY(v.open(QIODevice::WriteOnly));
    v.write(vid.toLatin1() + "\n");
    QVERIFY(p.open(QIODevice::WriteOnly));
    p.write(pid.toLatin1() + "\n");
    const QString cls = QStringLiteral("%1/sys/class/video4linux/video%2").arg(root).arg(n);
    QVERIFY(QDir().mkpath(cls));
    QVERIFY(QFile::link(iface, cls + "/device"));
    QVERIFY(QDir().mkpath(root + "/dev"));
    QFile node(QStringLiteral("%1/dev/video%2").arg(root).arg(n));
    QVERIFY(node.open(QIODevice::WriteOnly));
}

}  // namespace

class TestSettings : public QObject {
    Q_OBJECT

private slots:
    void init() { QTest::failOnWarning(); }

    // ---- the table ----
    void tableIsComplete()
    {
        QSet<QString> keys;
        for (Control c : allControls()) {
            const ControlSpec &s = controlSpec(c);
            QCOMPARE(int(s.id), int(c));
            QVERIFY2(!s.key.isEmpty() && !s.label.isEmpty(), qPrintable(s.key));
            QVERIFY2(!keys.contains(s.key), qPrintable(s.key));
            keys.insert(s.key);
            QCOMPARE(controlFromKey(s.key), std::optional<Control>(c));
            QVERIFY(s.min <= s.max);
            QVERIFY(s.def >= s.min && s.def <= s.max);
            if (s.kind == ControlKind::Choice) QVERIFY(!s.choices.isEmpty());
            QVERIFY(!s.persists.isEmpty());
        }
        QCOMPARE(controlFromKey(QStringLiteral("no-such-setting")), std::nullopt);
        QCOMPARE(controlSpec(Control::Count).id, Control::Count);
        QCOMPARE(controlSpec(Control(-1)).id, Control::Count);
        // Every control is in exactly one group, and every group has some.
        int total = 0;
        for (ControlGroup g : {ControlGroup::Image, ControlGroup::Ai, ControlGroup::Gimbal, ControlGroup::Device}) {
            QVERIFY(!controlsInGroup(g).isEmpty());
            QVERIFY(!controlGroupLabel(g).isEmpty());
            total += int(controlsInGroup(g).size());
        }
        QCOMPARE(total, kControlCount);
        QCOMPARE(int(allControlSet().count()), kControlCount);
        QCOMPARE(slowControls(), controlsFrom(ControlSource::SdkQuery));
        QVERIFY(slowControls().test(size_t(Control::ZoneYawMin)));
        QVERIFY(controlsFrom(ControlSource::V4l2).test(size_t(Control::Brightness)));
        QVERIFY(!controlsFrom(ControlSource::V4l2).test(size_t(Control::Hdr)));
    }

    void readOnlyControlsAreNotWritable()
    {
        for (Control c : {Control::NoiseCancellation, Control::LedLevel, Control::HandSide, Control::Orientation,
                          Control::FrameRate, Control::GestureZoomFactor}) {
            QVERIFY(!controlSpec(c).writable);
            const ControlCaps k = defaultCaps(c);
            QVERIFY(k.supported && k.readable && !k.writable);
        }
        QVERIFY(defaultCaps(Control::Brightness).writable);
        QVERIFY(!defaultCaps(Control::Count).supported);
        QCOMPARE(controlSpec(Control::BootMode).persists, QStringLiteral("yes"));
    }

    void valueLabels()
    {
        QCOMPARE(controlValueLabel(Control::Hdr, 1), QStringLiteral("On"));
        QCOMPARE(controlValueLabel(Control::Hdr, 0), QStringLiteral("Off"));
        QCOMPARE(controlValueLabel(Control::AntiFlicker, 1), QStringLiteral("50 Hz"));
        QCOMPARE(controlValueLabel(Control::AntiFlicker, 7), QStringLiteral("Unknown (7)"));
        QCOMPARE(controlValueLabel(Control::WhiteBalanceTemperature, 4800), QStringLiteral("4800 K"));
        QCOMPARE(controlValueLabel(Control::Brightness, 50), QStringLiteral("50"));
        QCOMPARE(controlValueLabel(Control::BootMode, int(TrackMode::Group)), QStringLiteral("Group"));
    }

    void normalising()
    {
        const ControlCaps wb = defaultCaps(Control::WhiteBalanceTemperature);
        QCOMPARE(normaliseControlValue(Control::WhiteBalanceTemperature, 4870, wb), std::optional<int>(4900));
        QCOMPARE(normaliseControlValue(Control::WhiteBalanceTemperature, 4840, wb), std::optional<int>(4800));
        QCOMPARE(normaliseControlValue(Control::WhiteBalanceTemperature, 1, wb), std::optional<int>(2000));
        QCOMPARE(normaliseControlValue(Control::WhiteBalanceTemperature, 99999, wb), std::optional<int>(10000));
        // A range that the step does not divide never ends above the maximum.
        ControlCaps odd = wb;
        odd.min = 0;
        odd.max = 10;
        odd.step = 4;
        QCOMPARE(normaliseControlValue(Control::Brightness, 10, odd), std::optional<int>(8));
        QCOMPARE(normaliseControlValue(Control::Hdr, 5, defaultCaps(Control::Hdr)), std::optional<int>(1));
        QCOMPARE(normaliseControlValue(Control::ExposureMode, 2, defaultCaps(Control::ExposureMode)), std::nullopt);
        QCOMPARE(normaliseControlValue(Control::ExposureMode, 3, defaultCaps(Control::ExposureMode)),
                 std::optional<int>(3));
        QCOMPARE(normaliseControlValue(Control::Count, 3, {}), std::nullopt);
        // Without capability flags the table's range applies.
        QCOMPARE(normaliseControlValue(Control::ZoneYawMin, -500, ControlCaps{}), std::optional<int>(-120));
        ControlCaps broken;
        broken.supported = true;
        broken.min = 5;
        broken.max = 1;
        QCOMPARE(normaliseControlValue(Control::Brightness, 3, broken), std::nullopt);
    }

    void automaticModesGovern()
    {
        ControlValues v{};
        QCOMPARE(governingControl(Control::WhiteBalanceTemperature), std::optional<Control>(Control::WhiteBalanceAuto));
        QCOMPARE(governingControl(Control::Gain), std::optional<Control>(Control::ExposureMode));
        QCOMPARE(governingControl(Control::Brightness), std::nullopt);
        QVERIFY(controlTakesEffect(Control::FocusPosition, v));  // unknown: let the camera decide
        v[size_t(Control::FocusAuto)] = 1;
        QVERIFY(!controlTakesEffect(Control::FocusPosition, v));
        v[size_t(Control::FocusAuto)] = 0;
        QVERIFY(controlTakesEffect(Control::FocusPosition, v));
        v[size_t(Control::ExposureMode)] = exposure::AperturePriority;
        QVERIFY(!controlTakesEffect(Control::ExposureTime, v));
        v[size_t(Control::ExposureMode)] = exposure::Manual;
        QVERIFY(controlTakesEffect(Control::ExposureTime, v));
        QVERIFY(controlTakesEffect(Control::Brightness, v));
    }

    void fovIsReportedAsZoom()
    {
        QCOMPARE(zoomForFov(Fov::Wide86), 1.0);
        QVERIFY(std::abs(zoomForFov(Fov::Medium78) - 1.15) < 1e-9);
        QVERIFY(std::abs(zoomForFov(Fov::Narrow65) - 1.45) < 1e-9);
        QCOMPARE(zoomForFov(Fov::Unknown), 1.0);
        for (Fov f : {Fov::Wide86, Fov::Medium78, Fov::Narrow65}) QCOMPARE(fovForZoom(zoomForFov(f)), f);
        QCOMPARE(fovForZoom(2.0), Fov::Unknown);
        QCOMPARE(clampGimbalSpeed(500), kGimbalSpeedMax);
        QCOMPARE(clampGimbalSpeed(-500), -kGimbalSpeedMax);
        QCOMPARE(clampGimbalSpeed(std::nan("")), 0.0);
        QCOMPARE(failureKindLabel(FailureKind::Inactive), QStringLiteral("inactive"));
    }

    // ---- V4L2 ----
    void capabilitiesFromTheNode()
    {
        std::unique_ptr<V4l2Device> owner;
        FakeV4l2 *d = tiny2(owner);
        d->ctrls.erase(V4L2_CID_HUE);  // pretend this one is missing
        V4l2Controls v(std::move(owner), [] { return QStringLiteral("/dev/video2"); });
        ControlCapsArray caps{};
        caps[size_t(Control::Hdr)] = defaultCaps(Control::Hdr);  // not V4L2: left alone
        v.readCapabilities(caps);
        QCOMPARE(d->lastPath, QStringLiteral("/dev/video2"));
        QCOMPARE(v.node(), QStringLiteral("/dev/video2"));
        QVERIFY(caps[size_t(Control::Hdr)].supported);
        const ControlCaps wb = caps[size_t(Control::WhiteBalanceTemperature)];
        QVERIFY(wb.supported && wb.readable && wb.writable);
        QCOMPARE(wb.min, 2000);
        QCOMPARE(wb.max, 10000);
        QCOMPARE(wb.step, 100);
        QVERIFY(!caps[size_t(Control::Hue)].supported);
        // Exposure compensation is reported in thirds of a stop around 0.
        const ControlCaps ev = caps[size_t(Control::ExposureCompensation)];
        QCOMPARE(ev.min, -9);
        QCOMPARE(ev.max, 9);
        QCOMPARE(ev.def, 0);
        // The camera's out-of-range default is kept inside the range.
        QCOMPARE(caps[size_t(Control::AntiFlicker)].def, 2);
        QCOMPARE(d->opens, d->closes);
        QVERIFY(!d->isOpen);
    }

    void noNodeMeansUnsupported()
    {
        std::unique_ptr<V4l2Device> owner;
        FakeV4l2 *d = tiny2(owner);
        V4l2Controls v(std::move(owner), [] { return QString(); });
        ControlCapsArray caps;
        for (Control c : allControls()) caps[size_t(c)] = defaultCaps(c);
        v.readCapabilities(caps);
        for (Control c : allControls())
            QCOMPARE(caps[size_t(c)].supported, controlSpec(c).source != ControlSource::V4l2);
        QCOMPARE(d->opens, 0);
        ControlValues vals{};
        QVERIFY(v.read(allControlSet(), vals).ok);  // nothing to read
        QVERIFY(!vals[size_t(Control::Brightness)]);
        QCOMPARE(v.set(Control::Brightness, 10).code, kUnsupportedCode);
    }

    void openFailureMeansUnsupported()
    {
        std::unique_ptr<V4l2Device> owner;
        FakeV4l2 *d = tiny2(owner);
        d->openOk = false;
        V4l2Controls v(std::move(owner), [] { return QStringLiteral("/dev/video2"); });
        ControlCapsArray caps{};
        v.readCapabilities(caps);
        QVERIFY(!caps[size_t(Control::Brightness)].supported);
    }

    void readsAndConvertsAndCloses()
    {
        std::unique_ptr<V4l2Device> owner;
        FakeV4l2 *d = tiny2(owner);
        d->ctrls[V4L2_CID_BACKLIGHT_COMPENSATION].value = 12;
        V4l2Controls v(std::move(owner), [] { return QStringLiteral("/dev/video2"); });
        ControlCapsArray caps{};
        v.readCapabilities(caps);
        ControlValues vals{};
        ControlSet which;
        which.set(size_t(Control::Brightness));
        which.set(size_t(Control::ExposureCompensation));
        which.set(size_t(Control::Hdr));  // not V4L2: ignored
        QVERIFY(v.read(which, vals).ok);
        QCOMPARE(vals[size_t(Control::Brightness)], std::optional<int>(50));
        QCOMPARE(vals[size_t(Control::ExposureCompensation)], std::optional<int>(3));  // +1 EV
        QVERIFY(!vals[size_t(Control::Hdr)]);
        QVERIFY(!vals[size_t(Control::Gain)]);  // not asked for
        QVERIFY(!d->isOpen);
        QCOMPARE(d->opens, d->closes);
    }

    void readFailureIsReported()
    {
        std::unique_ptr<V4l2Device> owner;
        FakeV4l2 *d = tiny2(owner);
        V4l2Controls v(std::move(owner), [] { return QStringLiteral("/dev/video2"); });
        ControlCapsArray caps{};
        v.readCapabilities(caps);
        d->openOk = false;
        d->openErr = EBUSY;
        ControlValues vals{};
        const Result r = v.read(allControlSet(), vals);
        QVERIFY(!r.ok);
        QCOMPARE(r.code, -4);
        QVERIFY(!vals[size_t(Control::Brightness)]);
        // A control that went away since: the others still read, the result says so.
        d->openOk = true;
        d->ctrls.erase(V4L2_CID_GAIN);
        const Result r2 = v.read(allControlSet(), vals);
        QVERIFY(!r2.ok);
        QCOMPARE(r2.code, -5);
        QCOMPARE(vals[size_t(Control::Brightness)], std::optional<int>(50));
    }

    void writesConvertAndMapErrors()
    {
        std::unique_ptr<V4l2Device> owner;
        FakeV4l2 *d = tiny2(owner);
        V4l2Controls v(std::move(owner), [] { return QStringLiteral("/dev/video2"); });
        ControlCapsArray caps{};
        v.readCapabilities(caps);
        QVERIFY(v.set(Control::ExposureCompensation, -3).ok);
        QCOMPARE(d->ctrls[V4L2_CID_BACKLIGHT_COMPENSATION].value, 6);
        QVERIFY(v.set(Control::Brightness, 61).ok);
        QCOMPARE(d->ctrls[V4L2_CID_BRIGHTNESS].value, 61);
        QVERIFY(!d->isOpen);
        QCOMPARE(v.set(Control::Hdr, 1).code, kUnsupportedCode);  // not a V4L2 control
        const struct {
            int err, code;
        } cases[] = {{EBUSY, -4}, {EIO, -3}, {ETIMEDOUT, -3}, {EACCES, -5}, {ERANGE, -5}, {ENODEV, -1}};
        for (auto c : cases) {
            d->setErr = c.err;
            QCOMPARE(v.set(Control::Contrast, 10).code, c.code);
        }
        d->setErr = 0;
        d->openOk = false;
        d->openErr = EAGAIN;
        QCOMPARE(v.set(Control::Contrast, 10).code, -4);
    }

    void conversions()
    {
        QCOMPARE(V4l2Controls::cid(Control::Hdr), 0u);
        QCOMPARE(V4l2Controls::cid(Control::LowLightFrameRate), uint32_t(V4L2_CID_EXPOSURE_AUTO_PRIORITY));
        for (Control c : allControls()) {
            QCOMPARE(V4l2Controls::cid(c) != 0, controlSpec(c).source == ControlSource::V4l2);
            QCOMPARE(V4l2Controls::fromDevice(c, V4l2Controls::toDevice(c, 4)), 4);
        }
        QCOMPARE(V4l2Controls::toDevice(Control::ExposureCompensation, 0), 9);
        QCOMPARE(V4l2Controls::toDevice(Control::Gain, 7), 7);
    }

    void findsTheTiny2NodeByUsbId()
    {
        QTemporaryDir dir;
        addNode(dir.path(), 0, "345f", "2131");  // another webcam
        addNode(dir.path(), 3, "3564", "fef8");
        addNode(dir.path(), 2, "3564", "fef8");  // the lowest Tiny 2 node is the one with controls
        QCOMPARE(V4l2Controls::findTiny2Node(dir.path() + "/dev", dir.path() + "/sys"), dir.path() + "/dev/video2");
        QTemporaryDir none;
        addNode(none.path(), 0, "345f", "2131");
        QCOMPARE(V4l2Controls::findTiny2Node(none.path() + "/dev", none.path() + "/sys"), QString());
    }

    void systemDeviceFailsCleanly()
    {
        SystemV4l2Device d;
        QVERIFY(!d.open(QStringLiteral("/nonexistent/video9")));
        QCOMPARE(d.lastError(), ENOENT);
        int v = 0;
        QVERIFY(!d.get(V4L2_CID_BRIGHTNESS, v));  // not open: EBADF, never a crash
        QVERIFY(!d.set(V4L2_CID_BRIGHTNESS, 1));
        QVERIFY(!d.query(V4L2_CID_BRIGHTNESS).exists);
        // A file that is not a video device: open works, ioctls fail.
        QTemporaryDir dir;
        QFile f(dir.filePath("notvideo"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.close();
        QVERIFY(d.open(dir.filePath("notvideo")));
        QVERIFY(!d.query(V4L2_CID_BRIGHTNESS).exists);
        QVERIFY(!d.get(V4L2_CID_BRIGHTNESS, v));
        QCOMPARE(d.lastError(), ENOTTY);
        d.close();
        d.close();  // twice is fine
    }
};

QTEST_GUILESS_MAIN(TestSettings)
#include "test_settings.moc"
