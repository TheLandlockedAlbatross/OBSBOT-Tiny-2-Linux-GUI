#pragma once
// Forwards camera plug/unplug events from the backend's own thread to a
// receiver that can go away. The backend keeps a callback holding a shared
// pointer to the relay; the receiver clears the relay before it is destroyed,
// and clear() waits for any event being delivered, so no event ever reaches a
// dead receiver.

#include <QString>
#include <functional>
#include <mutex>

namespace obsbot {

class DeviceEventRelay {
public:
    using Fn = std::function<void(const QString &serial, bool added)>;

    void set(Fn fn)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_fn = std::move(fn);
    }
    void clear() { set({}); }
    void notify(const QString &serial, bool added)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_fn) m_fn(serial, added);
    }

private:
    std::mutex m_mutex;
    Fn m_fn;
};

}  // namespace obsbot
