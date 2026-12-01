#pragma once

#include "core/kiotty_result.h"
#include "core/kiotty_span.h"
#include "http/data/repository/body/kiotty_http_message_framing_parser.h"
#include "http/domain/entity/kiotty_http_line_piece.h"
#include "http/domain/entity/kiotty_http_request_framing.h"
#include "http/domain/entity/kiotty_http_request_line.h"
#include "kiotty_net_http.h"

#include <cstddef>

namespace kiotty::net::implementation
{
    inline constexpr KiottyNetHttpStatus NO_ERROR_STATUS = static_cast<KiottyNetHttpStatus>(0);

    using LineStepResult = Result<LineStep, KiottyNetHttpStatus>;
    using AppendedBodyResult = Result<Span<char>, KiottyNetHttpStatus>;
    using RequestFramingResult = Result<RequestFraming, KiottyNetHttpStatus>;

    class HttpRequestStore
    {
    public:
        HttpRequestStore(Span<char> header_buffer,
                         Span<KiottyNetHttpHeader> headers,
                         Span<char> body_buffer);

        void                        begin(KiottyNetConnectionHandle connection);
        LineStepResult              takeRequestLine(const LinePiece& piece);
        LineStepResult              takeHeader(const LinePiece& piece);
        RequestFramingResult        finishHeaders();
        AppendedBodyResult          appendBody(Span<const char> data);
        const KiottyNetHttpRequest& request() const;
        Span<char>                  bodyArea() const;

    private:
        bool             keepPiece(Span<const char> text);
        Span<const char> closeLine();

        KiottyNetHttpRequest      _request;
        Span<char>                _header_buffer;
        Span<KiottyNetHttpHeader> _headers;
        Span<char>                _body_buffer;
        size_t                    _header_length;
        size_t                    _line_length;
        HttpVersion               _version;
    };
}
