#pragma once

#include "core/kiotty_span.h"
#include "http/domain/entity/kiotty_http_line_piece.h"
#include "kiotty_net_base.h"

namespace kiotty::net::implementation
{
    bool             isPartialLine(const KiottyNetConnectionEvent& event);
    Span<const char> lineOf(KiottyNetSpan data);
    LinePiece        linePieceOf(const KiottyNetConnectionEvent& event);
}
