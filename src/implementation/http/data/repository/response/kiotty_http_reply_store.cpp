#include "http/data/repository/response/kiotty_http_reply_store.h"

#include "http/data/repository/header/kiotty_http_header_line_parser.h"

namespace kiotty::net::implementation
{
    namespace
    {
        constexpr StatusLine NO_STATUS_LINE{ 0, HttpVersion::V11 };
    }

    HttpReplyStore::HttpReplyStore(Span<char> header_buffer, Span<KiottyNetHttpHeader> headers)
        : _header_buffer(header_buffer)
        , _headers(headers)
        , _header_length(0)
        , _line_length(0)
        , _header_count(0)
        , _status_line(NO_STATUS_LINE)
    {
    }

    void HttpReplyStore::begin()
    {
        _header_length = 0;
        _line_length = 0;
        _header_count = 0;
        _status_line = NO_STATUS_LINE;
    }

    ReplyLineResult HttpReplyStore::takeStatusLine(const LinePiece& piece)
    {
        const bool is_kept = keepPiece(piece.text);
        if (!is_kept) { return ReplyLineResult::failure(KIOTTY_NET_CODE_BUFFER_FULL); }
        if (!piece.is_line_end) { return ReplyLineResult::success(LineStep::MORE); }
        const StatusLineResult parsed = parseStatusLine(closeLine());
        if (!parsed) { return ReplyLineResult::failure(parsed.code); }
        _status_line = parsed.value;
        return ReplyLineResult::success(LineStep::TAKEN);
    }

    ReplyLineResult HttpReplyStore::takeHeader(const LinePiece& piece)
    {
        const bool is_first_piece = _line_length == 0;
        const bool is_blank = is_first_piece && piece.is_line_end && piece.text.empty();
        if (is_blank) { return ReplyLineResult::success(LineStep::BLANK); }
        const bool is_full = _header_count >= _headers.length;
        const bool is_kept = !is_full && keepPiece(piece.text);
        if (!is_kept) { return ReplyLineResult::failure(KIOTTY_NET_CODE_BUFFER_FULL); }
        if (!piece.is_line_end) { return ReplyLineResult::success(LineStep::MORE); }
        const Span<const char> line = closeLine();
        const HeaderResult parsed = parseHeaderLine(line, line.length);
        if (!parsed) { return ReplyLineResult::failure(KIOTTY_NET_CODE_PROTOCOL_ERROR); }
        _headers[_header_count] = parsed.value;
        _header_count += 1;
        return ReplyLineResult::success(LineStep::TAKEN);
    }

    ReplyFramingResult HttpReplyStore::finish(KiottyNetHttpMethod method) const
    {
        return selectReplyFraming(method, _status_line, headers());
    }

    StatusLine HttpReplyStore::statusLine() const
    {
        return _status_line;
    }

    Span<const KiottyNetHttpHeader> HttpReplyStore::headers() const
    {
        return Span<const KiottyNetHttpHeader>{ _headers.data, _header_count };
    }

    bool HttpReplyStore::keepPiece(Span<const char> text)
    {
        const Span<char> room = _header_buffer.skip(_header_length + _line_length);
        if (text.length > room.length) { return false; }
        (void)room.copyFrom(text);
        _line_length += text.length;
        return true;
    }

    Span<const char> HttpReplyStore::closeLine()
    {
        const Span<const char> line{ _header_buffer.data + _header_length, _line_length };
        _header_length += _line_length;
        _line_length = 0;
        return line;
    }
}
