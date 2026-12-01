#include "base/data/repository/stream/kiotty_connection_stream.h"

#include "core/kiotty_codes.h"
#include "core/kiotty_delimiter.h"
#include "core/kiotty_text.h"

#include <algorithm>
#include <limits>

namespace kiotty::net::implementation
{
    namespace
    {
        constexpr size_t           WHOLE_STAGE = std::numeric_limits<size_t>::max();
        constexpr Span<const char> LINE_FEED_SPAN{ &LINE_FEED, 1 };

        StagedPiece      peekUntil(ConnectionStream& stream,
                                   Span<const char> delimiter,
                                   size_t max,
                                   uint32_t timeout_milliseconds);
        StagedPiece      unfoundPiece(Span<const char> view, size_t delimiter_length);
        StagedPiece      failedPiece(KiottyNetCode code);
        Span<const char> stagedOf(StageBase& stage);
        Span<const char> lineIn(Span<const char> piece);
        Span<const char> beforeReturn(Span<const char> piece);
    }

    StagedResult ConnectionStream::peek(size_t wanted, uint32_t timeout_milliseconds)
    {
        const Span<const char> staged = stagedOf(_receive);
        if (staged.length >= wanted) { return StagedResult::success(staged); }
        const Deadline deadline(timeout_milliseconds);
        const KiottyNetCode flushed = flush(deadline);
        if (flushed != KIOTTY_NET_CODE_SUCCESS) { return StagedResult::failure(flushed); }
        for (;;)
        {
            const KiottyNetCode filled = fillStage(deadline);
            if (filled != KIOTTY_NET_CODE_SUCCESS) { return StagedResult::failure(filled); }
            const Span<const char> received = stagedOf(_receive);
            if (received.length >= wanted) { return StagedResult::success(received); }
        }
    }

    void ConnectionStream::consume(size_t length)
    {
        _receive.consumer().commit(length);
    }

    KiottyNetCode ConnectionStream::fillStage(const Deadline& deadline)
    {
        _receive.compact();
        StageBase::Provider provider = _receive.provider();
        const size_t writable = provider.writable();
        const size_t room = writable < RESULT_MAXIMUM_BYTES ? writable : RESULT_MAXIMUM_BYTES;
        if (room == 0) { return KIOTTY_NET_CODE_BUFFER_FULL; }
        const Span<char> space{ provider.prepare(room), room };
        for (;;)
        {
            const KiottyNetResult received = readOnce(space, deadline);
            if (received.code != KIOTTY_NET_CODE_SUCCESS) { return received.code; }
            if (received.bytes > 0)
            {
                provider.commit(static_cast<size_t>(received.bytes));
                return KIOTTY_NET_CODE_SUCCESS;
            }
        }
    }

    KiottyNetResult readUntil(ConnectionStream stream,
                              Span<char> buffer,
                              Span<const char> delimiter,
                              uint32_t timeout_milliseconds)
    {
        const bool is_missing = buffer.data == nullptr;
        const bool is_valid = isValidDelimiter(delimiter, buffer.length);
        if (is_missing || !is_valid) { return resultOf(0, KIOTTY_NET_CODE_INVALID_ARGUMENT); }
        const uint32_t timeout = timeout_milliseconds;
        const StagedPiece piece = peekUntil(stream, delimiter, buffer.length, timeout);
        (void)buffer.copyFrom(piece.data);
        stream.consume(piece.data.length);
        return resultOf(piece.data.length, piece.code);
    }

    StagedPiece readLine(ConnectionStream stream, uint32_t timeout_milliseconds)
    {
        const uint32_t timeout = timeout_milliseconds;
        const StagedPiece piece = peekUntil(stream, LINE_FEED_SPAN, WHOLE_STAGE, timeout);
        if (piece.code == KIOTTY_NET_CODE_SUCCESS)
        {
            stream.consume(piece.data.length);
            return StagedPiece{ lineIn(piece.data), piece.code };
        }
        const Span<const char> part = beforeReturn(piece.data);
        const bool is_part = piece.code == KIOTTY_NET_CODE_DELIMITER_NOT_FOUND;
        if (is_part && part.empty()) { return failedPiece(KIOTTY_NET_CODE_BUFFER_FULL); }
        stream.consume(part.length);
        return StagedPiece{ part, piece.code };
    }

    namespace
    {
        StagedPiece peekUntil(ConnectionStream& stream,
                              Span<const char> delimiter,
                              size_t max,
                              uint32_t timeout_milliseconds)
        {
            const Deadline deadline(timeout_milliseconds);
            size_t wanted = delimiter.length;
            size_t position = 0;
            for (;;)
            {
                if (deadline.expired()) { return failedPiece(KIOTTY_NET_CODE_TIMEOUT); }
                const StagedResult received = stream.peek(wanted, deadline.bound(0));
                const bool is_stage_full = received.code == KIOTTY_NET_CODE_BUFFER_FULL;
                if (!received && !is_stage_full) { return failedPiece(received.code); }
                const StagedResult staged = stream.peek(0, 0);
                const char* data = staged.value.data;
                const Span<const char> view{ data, std::min(staged.value.length, max) };
                position = findDelimiter(view, delimiter, position);
                const size_t end = position + delimiter.length;
                const bool is_found = end <= view.length;
                if (is_found) { return StagedPiece{ { data, end }, KIOTTY_NET_CODE_SUCCESS }; }
                const bool is_full = is_stage_full || view.length == max;
                if (is_full) { return unfoundPiece(view, delimiter.length); }
                wanted = view.length + 1;
            }
        }

        StagedPiece unfoundPiece(Span<const char> view, size_t delimiter_length)
        {
            const bool is_too_small = view.length < delimiter_length;
            if (is_too_small) { return failedPiece(KIOTTY_NET_CODE_INVALID_ARGUMENT); }
            const size_t length = view.length - delimiter_length + 1;
            return StagedPiece{ { view.data, length }, KIOTTY_NET_CODE_DELIMITER_NOT_FOUND };
        }

        StagedPiece failedPiece(KiottyNetCode code)
        {
            return StagedPiece{ { nullptr, 0 }, code };
        }

        Span<const char> stagedOf(StageBase& stage)
        {
            StageBase::Consumer consumer = stage.consumer();
            return Span<const char>{ consumer.peek(), consumer.readable() };
        }

        Span<const char> beforeReturn(Span<const char> piece)
        {
            const bool has_return = piece.length > 0 && piece[piece.length - 1] == CARRIAGE_RETURN;
            const size_t length = has_return ? piece.length - 1 : piece.length;
            return Span<const char>{ piece.data, length };
        }

        Span<const char> lineIn(Span<const char> piece)
        {
            const size_t line_feed = piece.length - 1;
            return beforeReturn(Span<const char>{ piece.data, line_feed });
        }
    }
}
