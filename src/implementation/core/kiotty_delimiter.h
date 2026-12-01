#pragma once

#include "core/kiotty_span.h"

#include <cstddef>

namespace kiotty::net::implementation
{
    inline constexpr size_t MAX_DELIMITER_BYTES = 4;

    bool   isValidDelimiter(Span<const char> delimiter, size_t max);
    size_t findDelimiter(Span<const char> bytes, Span<const char> delimiter, size_t from);
}
