#pragma once
// Image settings that the Tiny 2 exposes as standard UVC controls on its video
// node (brightness, white balance, exposure, gain, focus, anti-flicker, ...).
// Each read or write opens the node, does its ioctls and closes it again:
// control ioctls never take the video stream, and nothing stays open between
// calls. Worker thread only (ioctls can block for a USB round trip).

#include "Controls.h"
#include "ICameraBackend.h"

#include <QString>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

namespace obsbot {

// The few ioctls used, behind an interface so tests can stand in for a camera.
class V4l2Device {
public:
    struct Query {
        bool exists = false;
        bool disabled = false;
        int min = 0, max = 0, step = 1, def = 0;
    };
    virtual ~V4l2Device() = default;
    virtual bool open(const QString &path) = 0;
    virtual void close() = 0;
    virtual Query query(uint32_t cid) = 0;
    virtual bool get(uint32_t cid, int &value) = 0;
    virtual bool set(uint32_t cid, int value) = 0;
    virtual int lastError() const = 0;  // errno of the last failed call
};

// The real thing: open(2) with O_RDWR|O_NONBLOCK and VIDIOC_QUERYCTRL/G_CTRL/S_CTRL.
class SystemV4l2Device : public V4l2Device {
public:
    ~SystemV4l2Device() override;
    bool open(const QString &path) override;
    void close() override;
    Query query(uint32_t cid) override;
    bool get(uint32_t cid, int &value) override;
    bool set(uint32_t cid, int value) override;
    int lastError() const override { return m_errno; }

private:
    int m_fd = -1;
    int m_errno = 0;
};

class V4l2Controls {
public:
    // `findNode` returns the camera's video node (e.g. "/dev/video2") or an
    // empty string; it is asked again whenever capabilities are read.
    V4l2Controls(std::unique_ptr<V4l2Device> device, std::function<QString()> findNode);

    // The V4L2 control id for a setting, or 0 if it is not a V4L2 setting.
    static uint32_t cid(Control c);
    // Value conversions between the app's units and the device's.
    static int toDevice(Control c, int value);
    static int fromDevice(Control c, int value);
    // The node of the Tiny 2, by USB identity, among /dev/video*.
    static QString findTiny2Node(const QString &devRoot = QStringLiteral("/dev"),
                                 const QString &sysRoot = QStringLiteral("/sys"));

    // Fill caps for the V4L2 controls; others are left alone.
    void readCapabilities(ControlCapsArray &caps);
    // Read the V4L2 controls in `which` into values.
    Result read(const ControlSet &which, ControlValues &values);
    Result set(Control c, int value);
    QString node() const { return m_node; }

private:
    std::unique_ptr<V4l2Device> m_dev;
    std::function<QString()> m_findNode;
    QString m_node;
    ControlSet m_present;  // controls the node has, from the last readCapabilities
};

}  // namespace obsbot
