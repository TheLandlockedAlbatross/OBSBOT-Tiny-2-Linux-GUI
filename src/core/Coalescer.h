#pragma once
// Latest-wins flow control for one command channel: at most one command is in
// flight; while it runs, newer commands replace each other and only the last
// one is sent when the in-flight one finishes. A slider drag therefore sends
// as fast as the camera answers and never builds a backlog. A replacement
// inherits the replaced command's stopTrackingFirst, so coalescing never drops
// the "turn tracking off first" step.

#include "Command.h"

#include <functional>
#include <optional>

namespace obsbot {

class Coalescer {
public:
    using Sender = std::function<void(const Command &)>;

    explicit Coalescer(Sender sender = {});
    void setSender(Sender sender) { m_send = std::move(sender); }

    // Sends now if idle (returns true), else keeps it as the pending command.
    bool submit(const Command &cmd);
    // The command with this id finished. Sends the pending one, if any.
    // Returns true if a pending command was sent.
    bool finished(quint64 id);
    // Forget everything (e.g. the camera went away).
    void reset();

    bool inFlight() const { return m_inFlight.has_value(); }
    quint64 inFlightId() const { return m_inFlight.value_or(0); }
    bool hasPending() const { return m_pending.has_value(); }
    const std::optional<Command> &pending() const { return m_pending; }
    int replacedCount() const { return m_replaced; }

private:
    void sendNow(const Command &cmd);

    Sender m_send;
    std::optional<quint64> m_inFlight;
    std::optional<Command> m_pending;
    int m_replaced = 0;
};

}  // namespace obsbot
