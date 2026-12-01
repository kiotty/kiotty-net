#include "base/data/repository/connection/kiotty_adopt_action.h"

#include "base/data/repository/connection/kiotty_sender.h"
#include "core/kiotty_delimiter.h"

namespace kiotty::net::implementation
{
    namespace
    {
        AdoptResult adoptRead(const KiottyNetConnectionAction& returned);
        AdoptResult adoptReadUntil(const KiottyNetConnectionAction& returned);
        AdoptResult adoptWrite(const KiottyNetConnectionAction& returned, StageBase& send);
        AdoptResult adoptClose(const KiottyNetConnectionAction& returned, StageBase& send);
        bool        isValidWrite(KiottyNetSpan data);
    }

    AdoptResult adoptAction(const KiottyNetConnectionAction& returned, StageBase& send)
    {
        switch (returned.type)
        {
        case KIOTTY_NET_ACTION_TYPE_HOLD:
        case KIOTTY_NET_ACTION_TYPE_START_WORK:
            return AdoptResult::success(IoAction::from(returned));
        case KIOTTY_NET_ACTION_TYPE_CLOSE:
            return adoptClose(returned, send);
        case KIOTTY_NET_ACTION_TYPE_READ:
            return adoptRead(returned);
        case KIOTTY_NET_ACTION_TYPE_READ_UNTIL:
            return adoptReadUntil(returned);
        case KIOTTY_NET_ACTION_TYPE_WRITE:
            return adoptWrite(returned, send);
        }
        return AdoptResult::failure(KIOTTY_NET_CODE_INVALID_ARGUMENT);
    }

    namespace
    {
        AdoptResult adoptRead(const KiottyNetConnectionAction& returned)
        {
            const bool is_empty = returned.exact == 0;
            if (is_empty) { return AdoptResult::failure(KIOTTY_NET_CODE_INVALID_ARGUMENT); }
            return AdoptResult::success(IoAction::from(returned));
        }

        AdoptResult adoptReadUntil(const KiottyNetConnectionAction& returned)
        {
            const KiottyNetSpan given = returned.delimiter;
            const Span<const char> delimiter{ given.data, given.length };
            const bool valid = isValidDelimiter(delimiter, returned.max);
            if (!valid) { return AdoptResult::failure(KIOTTY_NET_CODE_INVALID_ARGUMENT); }
            return AdoptResult::success(IoAction::from(returned));
        }

        AdoptResult adoptWrite(const KiottyNetConnectionAction& returned, StageBase& send)
        {
            const bool valid = isValidWrite(returned.data);
            if (!valid) { return AdoptResult::failure(KIOTTY_NET_CODE_INVALID_ARGUMENT); }
            const KiottyNetCode staged = Sender::stage(send, returned.data);
            if (staged != KIOTTY_NET_CODE_SUCCESS) { return AdoptResult::failure(staged); }
            return AdoptResult::success(IoAction::hold(returned.timeout_milliseconds));
        }

        AdoptResult adoptClose(const KiottyNetConnectionAction& returned, StageBase& send)
        {
            const bool has_data = returned.data.length > 0;
            if (!has_data) { return AdoptResult::success(IoAction::from(returned)); }
            const bool valid = isValidWrite(returned.data);
            if (!valid) { return AdoptResult::failure(KIOTTY_NET_CODE_INVALID_ARGUMENT); }
            const KiottyNetCode staged = Sender::stage(send, returned.data);
            if (staged != KIOTTY_NET_CODE_SUCCESS) { return AdoptResult::failure(staged); }
            return AdoptResult::success(IoAction::closeAfterSend(returned.reason));
        }

        bool isValidWrite(KiottyNetSpan data)
        {
            return data.data != nullptr && data.length > 0;
        }
    }
}
