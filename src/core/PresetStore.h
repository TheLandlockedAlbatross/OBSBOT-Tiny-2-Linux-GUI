#pragma once
// Position presets kept by this app (pan, tilt, zoom), not in the camera, so
// saving one never changes anything stored on the device.

#include <QString>

class QSettings;

namespace obsbot {

struct CameraState;

struct Preset {
    bool set = false;
    double yaw = 0.0;
    double pitch = 0.0;
    double zoom = 1.0;
    bool operator==(const Preset &) const = default;
};

class PresetStore {
public:
    static constexpr int kSlots = 4;

    explicit PresetStore(QSettings *settings);  // not owned

    Preset get(int slot) const;  // slot 1..kSlots
    bool save(int slot, const Preset &p);
    void clear(int slot);

    static Preset fromState(const CameraState &s);
    static QString describe(const Preset &p);

private:
    static bool valid(int slot) { return slot >= 1 && slot <= kSlots; }
    QSettings *m_settings;
};

}  // namespace obsbot
