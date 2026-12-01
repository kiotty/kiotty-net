#include "http/data/repository/machine/kiotty_http_line.h"

#include "core/kiotty_text.h"

namespace kiotty::net::implementation
{
    bool isPartialLine(const KiottyNetConnectionEvent& event)
    {
        return event.code == KIOTTY_NET_CODE_DELIMITER_NOT_FOUND;
    }

    Span<const char> lineOf(KiottyNetSpan data)
    {
        const bool has_line_end = data.length >= LINE_END_BYTES;
        const size_t length = has_line_end ? data.length - LINE_END_BYTES : data.length;
        return Span<const char>{ data.data, length };
    }

    LinePiece linePieceOf(const KiottyNetConnectionEvent& event)
    {
        const Span<const char> whole{ event.data.data, event.data.length };
        if (isPartialLine(event)) { return LinePiece{ whole, false }; }
        return LinePiece{ lineOf(event.data), true };
    }
}
