#include "core/kiotty_delimiter.h"

#include <cstring>

namespace kiotty::net::implementation
{
    bool isValidDelimiter(Span<const char> delimiter, size_t max)
    {
        if (delimiter.data == nullptr) { return false; }
        const bool is_sized = delimiter.length > 0 && delimiter.length <= MAX_DELIMITER_BYTES;
        return is_sized && max >= delimiter.length;
    }

    size_t findDelimiter(Span<const char> bytes, Span<const char> delimiter, size_t from)
    {
        size_t position = from;
        while (position + delimiter.length <= bytes.length)
        {
            const char* candidate = bytes.data + position;
            const int compared = std::memcmp(candidate, delimiter.data, delimiter.length);
            if (compared == 0) { return position; }
            position += 1;
        }
        return position;
    }
}
