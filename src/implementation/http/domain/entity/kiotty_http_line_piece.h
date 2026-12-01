#pragma once

#include "core/kiotty_span.h"

#include <cstdint>

namespace kiotty::net::implementation
{
    struct LinePiece
    {
        Span<const char> text;
        bool             is_line_end;
    };

    enum class LineStep : uint8_t
    {
        MORE,
        TAKEN,
        BLANK
    };
}
