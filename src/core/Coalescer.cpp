#include "Coalescer.h"

namespace obsbot {

Coalescer::Coalescer(Sender sender) : m_send(std::move(sender)) {}

void Coalescer::sendNow(const Command &cmd)
{
    m_inFlight = cmd.id;
    if (m_send) m_send(cmd);
}

bool Coalescer::submit(const Command &cmd)
{
    if (!m_inFlight) {
        sendNow(cmd);
        return true;
    }
    Command next = cmd;
    if (m_pending) {
        ++m_replaced;
        // A replaced gimbal move may have been the one that turns tracking
        // off first; the move that replaces it must still do that.
        if (m_pending->stopTrackingFirst) next.stopTrackingFirst = true;
    }
    m_pending = next;
    return false;
}

bool Coalescer::finished(quint64 id)
{
    if (!m_inFlight || *m_inFlight != id) return false;
    m_inFlight.reset();
    if (!m_pending) return false;
    Command next = *m_pending;
    m_pending.reset();
    sendNow(next);
    return true;
}

void Coalescer::reset()
{
    m_inFlight.reset();
    m_pending.reset();
}

}  // namespace obsbot
