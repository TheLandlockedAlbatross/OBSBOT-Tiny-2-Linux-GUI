#include "PresetStore.h"

#include "CameraTypes.h"

#include <QSettings>

namespace obsbot {

PresetStore::PresetStore(QSettings *settings) : m_settings(settings) {}

static QString key(int slot, const char *field)
{
    return QStringLiteral("presets/%1/%2").arg(slot).arg(QLatin1String(field));
}

Preset PresetStore::get(int slot) const
{
    Preset p;
    if (!valid(slot) || !m_settings) return p;
    p.set = m_settings->value(key(slot, "set"), false).toBool();
    if (!p.set) return Preset{};
    p.yaw = clampYaw(m_settings->value(key(slot, "yaw"), 0.0).toDouble());
    p.pitch = clampPitch(m_settings->value(key(slot, "pitch"), 0.0).toDouble());
    p.zoom = clampZoom(m_settings->value(key(slot, "zoom"), 1.0).toDouble());
    return p;
}

bool PresetStore::save(int slot, const Preset &p)
{
    if (!valid(slot) || !m_settings) return false;
    m_settings->setValue(key(slot, "set"), true);
    m_settings->setValue(key(slot, "yaw"), clampYaw(p.yaw));
    m_settings->setValue(key(slot, "pitch"), clampPitch(p.pitch));
    m_settings->setValue(key(slot, "zoom"), clampZoom(p.zoom));
    return true;
}

void PresetStore::clear(int slot)
{
    if (!valid(slot) || !m_settings) return;
    m_settings->remove(QStringLiteral("presets/%1").arg(slot));
}

Preset PresetStore::fromState(const CameraState &s)
{
    Preset p;
    p.set = s.gimbalKnown;
    p.yaw = s.yaw;
    p.pitch = s.pitch;
    p.zoom = s.zoomKnown ? s.zoom : 1.0;
    return p;
}

QString PresetStore::describe(const Preset &p)
{
    if (!p.set) return QStringLiteral("Empty");
    auto deg = [](double v) {
        const int n = qRound(v);
        return n < 0 ? QStringLiteral("−%1°").arg(-n) : QStringLiteral("%1°").arg(n);
    };
    return QStringLiteral("%1 %2 %3×").arg(deg(p.yaw), deg(p.pitch), QString::number(p.zoom, 'f', 1));
}

}  // namespace obsbot
