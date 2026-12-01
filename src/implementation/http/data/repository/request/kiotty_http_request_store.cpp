#include "http/data/repository/request/kiotty_http_request_store.h"

#include "http/data/repository/header/kiotty_http_header_line_parser.h"
#include "http/data/repository/header/kiotty_http_token_rules.h"
#include "http/data/repository/request/kiotty_http_request_line_parser.h"
#include "http/domain/entity/kiotty_http_constants.h"

namespace kiotty::net::implementation
{
    namespace
    {
    }

    HttpRequestStore::HttpRequestStore(Span<char> header_buffer,
                                       Span<KiottyNetHttpHeader> headers,
                                       Span<char> body_buffer)
        : _request{}
        , _header_buffer(header_buffer)
        , _headers(headers)
        , _body_buffer(body_buffer)
        , _header_length(0)
        , _line_length(0)
        , _version(HttpVersion::V11)
    {
    }

    void HttpRequestStore::begin(KiottyNetConnectionHandle connection)
    {
        _request = KiottyNetHttpRequest{};
        _request.connection = connection;
        _request.headers = _headers.data;
        _request.body = KiottyNetSpan{ _body_buffer.data, 0 };
        _header_length = 0;
        _line_length = 0;
        _version = HttpVersion::V11;
    }

    LineStepResult HttpRequestStore::takeRequestLine(const LinePiece& piece)
    {
        if (!keepPiece(piece.text)) { return LineStepResult::failure(TOO_LARGE); }
        if (!piece.is_line_end) { return LineStepResult::success(LineStep::MORE); }
        const RequestLineResult parsed = parseRequestLine(closeLine());
        if (!parsed) { return LineStepResult::failure(parsed.code); }
        _request.method = parsed.value.method;
        _request.path = spanOf(parsed.value.path);
        _request.query = spanOf(parsed.value.query);
        _version = parsed.value.version;
        return LineStepResult::success(LineStep::TAKEN);
    }

    LineStepResult HttpRequestStore::takeHeader(const LinePiece& piece)
    {
        const bool is_first_piece = _line_length == 0;
        const bool is_blank = is_first_piece && piece.is_line_end && piece.text.empty();
        if (is_blank) { return LineStepResult::success(LineStep::BLANK); }
        const bool is_full = _request.header_count >= _headers.length;
        if (is_full) { return LineStepResult::failure(TOO_LARGE); }
        const size_t room = _header_buffer.length - _header_length;
        if (!keepPiece(piece.text)) { return LineStepResult::failure(TOO_LARGE); }
        if (!piece.is_line_end) { return LineStepResult::success(LineStep::MORE); }
        const HeaderResult parsed = parseHeaderLine(closeLine(), room);
        if (!parsed) { return LineStepResult::failure(parsed.code); }
        _headers[_request.header_count] = parsed.value;
        _request.header_count += 1;
        return LineStepResult::success(LineStep::TAKEN);
    }

    RequestFramingResult HttpRequestStore::finishHeaders()
    {
        const Span<const KiottyNetHttpHeader> found{ _headers.data, _request.header_count };
        const Persistence persistence = decidePersistence(_version, found);
        _request.keep_alive = persistence == Persistence::KEEP_ALIVE ? 1 : 0;
        const FramingResult body = selectBodyFraming(found);
        if (!body) { return RequestFramingResult::failure(body.code); }
        const bool is_continuing = expectsContinue(_version, found);
        const RequestFraming framing{ body.value, persistence, is_continuing };
        return RequestFramingResult::success(framing);
    }

    AppendedBodyResult HttpRequestStore::appendBody(Span<const char> data)
    {
        const size_t used = _request.body.length;
        const size_t room = _body_buffer.length - used;
        if (data.length > room) { return AppendedBodyResult::failure(CONTENT_TOO_LARGE); }
        const Span<char> target{ _body_buffer.data + used, data.length };
        (void)target.copyFrom(data);
        _request.body.length = used + data.length;
        return AppendedBodyResult::success(target);
    }

    const KiottyNetHttpRequest& HttpRequestStore::request() const
    {
        return _request;
    }

    Span<char> HttpRequestStore::bodyArea() const
    {
        return _body_buffer;
    }

    bool HttpRequestStore::keepPiece(Span<const char> text)
    {
        const Span<char> room = _header_buffer.skip(_header_length + _line_length);
        if (text.length > room.length) { return false; }
        (void)room.copyFrom(text);
        _line_length += text.length;
        return true;
    }

    Span<const char> HttpRequestStore::closeLine()
    {
        const Span<const char> line{ _header_buffer.data + _header_length, _line_length };
        _header_length += _line_length;
        _line_length = 0;
        return line;
    }

    namespace
    {
    }
}
