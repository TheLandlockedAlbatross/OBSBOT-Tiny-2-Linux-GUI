#pragma once
// Finding the camera's own video device by USB identity (vendor:product), not
// by /dev index or by name, through sysfs.

#include <QString>
#include <QStringList>
#include <functional>

namespace obsbot {

// USB vendor:product of the OBSBOT Tiny 2.
inline constexpr char kTiny2UsbId[] = "3564:fef8";

// "vvvv:pppp" of the USB device behind a V4L2 node such as /dev/video2, or an
// empty string if it is not a USB device or sysfs cannot tell.
QString usbIdForVideoNode(const QString &devicePath, const QString &sysRoot = QStringLiteral("/sys"));

// Index into `nodes` of the camera's video node: the first, in /dev number
// order, whose USB id is `usbId`. -1 if none. `matches` (optional) receives how
// many nodes matched, so callers can warn when two such cameras are present.
int pickVideoNode(const QStringList &nodes, const std::function<QString(const QString &)> &usbIdOf,
                  const QString &usbId = QString::fromLatin1(kTiny2UsbId), int *matches = nullptr);

}  // namespace obsbot
