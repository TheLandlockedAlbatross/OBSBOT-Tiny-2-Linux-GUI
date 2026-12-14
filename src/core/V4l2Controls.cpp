#include "V4l2Controls.h"

#include "UsbIdentity.h"

#include <QDir>
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace obsbot {

// ---- SystemV4l2Device ----------------------------------------------------------

SystemV4l2Device::~SystemV4l2Device()
{
    close();
}

bool SystemV4l2Device::open(const QString &path)
{
    close();
    // O_NONBLOCK: a control ioctl must not wait for a frame; no buffers are
    // ever requested, so the stream stays free for other apps.
    m_fd = ::open(path.toLocal8Bit().constData(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
    m_errno = m_fd < 0 ? errno : 0;
    return m_fd >= 0;
}

void SystemV4l2Device::close()
{
    if (m_fd >= 0) ::close(m_fd);
    m_fd = -1;
}

V4l2Device::Query SystemV4l2Device::query(uint32_t cid)
{
    Query q;
    v4l2_queryctrl qc{};
    qc.id = cid;
    if (::ioctl(m_fd, VIDIOC_QUERYCTRL, &qc) < 0) {
        m_errno = errno;
        return q;
    }
    q.exists = true;
    q.disabled = qc.flags & V4L2_CTRL_FLAG_DISABLED;
    q.min = qc.minimum;
    q.max = qc.maximum;
    q.step = std::max(1, int(qc.step));
    q.def = qc.default_value;
    return q;
}

bool SystemV4l2Device::get(uint32_t cid, int &value)
{
    v4l2_control c{};
    c.id = cid;
    if (::ioctl(m_fd, VIDIOC_G_CTRL, &c) < 0) {
        m_errno = errno;
        return false;
    }
    value = c.value;
    return true;
}

bool SystemV4l2Device::set(uint32_t cid, int value)
{
    v4l2_control c{};
    c.id = cid;
    c.value = value;
    if (::ioctl(m_fd, VIDIOC_S_CTRL, &c) < 0) {
        m_errno = errno;
        return false;
    }
    return true;
}

// ---- V4l2Controls --------------------------------------------------------------

namespace {
// Backlight compensation 0..18 is exposure compensation -3..+3 EV in thirds
// (the SDK's DevAEEvBias table): 9 is 0 EV.
constexpr int kEvZero = 9;

int codeFor(int err)
{
    switch (err) {
    case ETIMEDOUT:
    case EIO: return -3;
    case EBUSY:
    case EAGAIN: return -4;
    case EACCES:
    case EPERM:
    case EINVAL:
    case ERANGE: return -5;
    default: break;
    }
    return -1;
}

// A struct that closes the device when it goes out of scope.
struct Session {
    V4l2Device &dev;
    bool ok;
    Session(V4l2Device &d, const QString &node) : dev(d), ok(!node.isEmpty() && d.open(node)) {}
    ~Session() { dev.close(); }
};
}  // namespace

V4l2Controls::V4l2Controls(std::unique_ptr<V4l2Device> device, std::function<QString()> findNode)
    : m_dev(std::move(device)), m_findNode(std::move(findNode))
{
}

uint32_t V4l2Controls::cid(Control c)
{
    switch (c) {
    case Control::Brightness: return V4L2_CID_BRIGHTNESS;
    case Control::Contrast: return V4L2_CID_CONTRAST;
    case Control::Saturation: return V4L2_CID_SATURATION;
    case Control::Hue: return V4L2_CID_HUE;
    case Control::Sharpness: return V4L2_CID_SHARPNESS;
    case Control::WhiteBalanceAuto: return V4L2_CID_AUTO_WHITE_BALANCE;
    case Control::WhiteBalanceTemperature: return V4L2_CID_WHITE_BALANCE_TEMPERATURE;
    case Control::ExposureMode: return V4L2_CID_EXPOSURE_AUTO;
    case Control::ExposureTime: return V4L2_CID_EXPOSURE_ABSOLUTE;
    case Control::Gain: return V4L2_CID_GAIN;
    case Control::ExposureCompensation: return V4L2_CID_BACKLIGHT_COMPENSATION;
    case Control::LowLightFrameRate: return V4L2_CID_EXPOSURE_AUTO_PRIORITY;
    case Control::AntiFlicker: return V4L2_CID_POWER_LINE_FREQUENCY;
    case Control::FocusAuto: return V4L2_CID_FOCUS_AUTO;
    case Control::FocusPosition: return V4L2_CID_FOCUS_ABSOLUTE;
    default: break;
    }
    return 0;
}

int V4l2Controls::toDevice(Control c, int value)
{
    return c == Control::ExposureCompensation ? value + kEvZero : value;
}

int V4l2Controls::fromDevice(Control c, int value)
{
    return c == Control::ExposureCompensation ? value - kEvZero : value;
}

QString V4l2Controls::findTiny2Node(const QString &devRoot, const QString &sysRoot)
{
    const QStringList names = QDir(devRoot).entryList({QStringLiteral("video*")}, QDir::System | QDir::Files);
    QStringList nodes;
    for (const QString &n : names) nodes << QDir(devRoot).filePath(n);
    const int i = pickVideoNode(nodes, [&sysRoot](const QString &p) { return usbIdForVideoNode(p, sysRoot); });
    return i < 0 ? QString() : nodes[i];
}

void V4l2Controls::readCapabilities(ControlCapsArray &caps)
{
    m_present.reset();
    m_node = m_findNode ? m_findNode() : QString();
    Session s(*m_dev, m_node);
    for (Control c : allControls()) {
        const uint32_t id = cid(c);
        if (!id) continue;
        ControlCaps k;  // unsupported unless the node has it
        if (s.ok) {
            const V4l2Device::Query q = m_dev->query(id);
            if (q.exists && !q.disabled) {
                k.supported = k.readable = k.writable = true;
                k.min = fromDevice(c, q.min);
                k.max = fromDevice(c, q.max);
                k.step = q.step;
                // The Tiny 2 reports anti-flicker default 3 ("auto") but only
                // accepts 0..2; keep the default inside the range.
                k.def = std::clamp(fromDevice(c, q.def), k.min, k.max);
                m_present.set(size_t(c));
            }
        }
        caps[size_t(c)] = k;
    }
}

Result V4l2Controls::read(const ControlSet &which, ControlValues &values)
{
    const ControlSet todo = which & m_present;
    if (todo.none()) return Result::success();
    Session s(*m_dev, m_node);
    if (!s.ok) return Result::failure(codeFor(m_dev->lastError()), QStringLiteral("open %1").arg(m_node));
    Result r = Result::success();
    for (Control c : allControls()) {
        if (!todo.test(size_t(c))) continue;
        int v = 0;
        if (m_dev->get(cid(c), v)) values[size_t(c)] = fromDevice(c, v);
        else r = Result::failure(codeFor(m_dev->lastError()), QStringLiteral("VIDIOC_G_CTRL"));
    }
    return r;
}

Result V4l2Controls::set(Control c, int value)
{
    if (!cid(c) || !m_present.test(size_t(c))) return Result::unsupported();
    Session s(*m_dev, m_node);
    if (!s.ok) return Result::failure(codeFor(m_dev->lastError()), QStringLiteral("open %1").arg(m_node));
    if (!m_dev->set(cid(c), toDevice(c, value)))
        return Result::failure(codeFor(m_dev->lastError()), QStringLiteral("VIDIOC_S_CTRL"));
    return Result::success();
}

}  // namespace obsbot
