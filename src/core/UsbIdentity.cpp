#include "UsbIdentity.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <algorithm>

namespace obsbot {

static QString readTrimmed(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QString::fromLatin1(f.readAll()).trimmed().toLower();
}

QString usbIdForVideoNode(const QString &devicePath, const QString &sysRoot)
{
    const QString node = QFileInfo(devicePath).fileName();  // video2
    if (!node.startsWith(QLatin1String("video"))) return {};
    // .../video4linux/videoN/device is the USB interface; its parent is the
    // USB device with idVendor/idProduct.
    const QString iface = QFileInfo(sysRoot + QStringLiteral("/class/video4linux/") + node + QStringLiteral("/device"))
                              .canonicalFilePath();
    if (iface.isEmpty()) return {};
    const QString usbDev = QFileInfo(iface).path();
    const QString vid = readTrimmed(usbDev + QStringLiteral("/idVendor"));
    const QString pid = readTrimmed(usbDev + QStringLiteral("/idProduct"));
    if (vid.isEmpty() || pid.isEmpty()) return {};
    return vid + QLatin1Char(':') + pid;
}

static int nodeNumber(const QString &path)
{
    const QString name = QFileInfo(path).fileName();
    bool ok = false;
    const int n = name.mid(5).toInt(&ok);  // after "video"
    return ok ? n : 1 << 30;
}

int pickVideoNode(const QStringList &nodes, const std::function<QString(const QString &)> &usbIdOf,
                  const QString &usbId, int *matches)
{
    int best = -1, count = 0;
    for (int i = 0; i < nodes.size(); ++i) {
        if (usbIdOf(nodes[i]).compare(usbId, Qt::CaseInsensitive) != 0) continue;
        ++count;
        if (best < 0 || nodeNumber(nodes[i]) < nodeNumber(nodes[best])) best = i;
    }
    if (matches) *matches = count;
    return best;
}

}  // namespace obsbot
