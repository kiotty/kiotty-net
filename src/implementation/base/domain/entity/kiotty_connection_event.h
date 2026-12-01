#pragma once

#include "kiotty_net_base.h"

#include <cstddef>

namespace kiotty::net::implementation
{
    KiottyNetConnectionEvent connectedEvent();
    KiottyNetConnectionEvent readEvent(KiottyNetSpan data, KiottyNetCode code);
    KiottyNetConnectionEvent writtenEvent(size_t length);
    KiottyNetConnectionEvent workStartedEvent(KiottyNetConnectionStream stream);
    KiottyNetConnectionEvent timeoutEvent();
    KiottyNetConnectionEvent closedEvent(KiottyNetCode reason);
}
