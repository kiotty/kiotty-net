#pragma once

#include "core/kiotty_result.h"
#include "core/kiotty_span.h"
#include "http/data/repository/response/kiotty_http_reply_framing_rules.h"
#include "http/data/repository/response/kiotty_http_status_line_parser.h"
#include "http/domain/entity/kiotty_http_line_piece.h"
#include "kiotty_net_http.h"

#include <cstddef>
#include <cstdint>

namespace kiotty::net::implementation
{
    using ReplyLineResult = Result<LineStep, KiottyNetCode>;

    class HttpReplyStore
    {
    public:
        HttpReplyStore(Span<char> header_buffer, Span<KiottyNetHttpHeader> headers);

        void                            begin();
        ReplyLineResult                 takeStatusLine(const LinePiece& piece);
        ReplyLineResult                 takeHeader(const LinePiece& piece);
        ReplyFramingResult              finish(KiottyNetHttpMethod method) const;
        StatusLine                      statusLine() const;
        Span<const KiottyNetHttpHeader> headers() const;

    private:
        bool             keepPiece(Span<const char> text);
        Span<const char> closeLine();

        Span<char>                _header_buffer;
        Span<KiottyNetHttpHeader> _headers;
        size_t                    _header_length;
        size_t                    _line_length;
        size_t                    _header_count;
        StatusLine                _status_line;
    };
}
