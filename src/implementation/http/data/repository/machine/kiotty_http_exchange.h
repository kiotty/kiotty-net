#pragma once

#include "core/kiotty_span.h"
#include "http/data/repository/machine/kiotty_http_close.h"
#include "http/data/state/kiotty_http_session.h"
#include "http/domain/entity/kiotty_http_line_piece.h"
#include "http/domain/entity/kiotty_http_state.h"
#include "kiotty_net_http.h"
#include "kiotty_net_statemachine.h"

#include <cstdint>

namespace kiotty::net::implementation
{
    HttpSession&        sessionOf(KiottyNetConnectionContext context);
    bool                isPartialLine(const KiottyNetConnectionEvent& event);
    Span<const char>    lineOf(KiottyNetSpan data);
    LinePiece           linePieceOf(const KiottyNetConnectionEvent& event);
    KiottyNetTransition beginExchange(HttpSession& session,
                                      KiottyNetConnectionHandle connection,
                                      uint32_t wait_milliseconds);
    KiottyNetTransition readLine(HttpSession& session,
                                 HttpState state,
                                 uint32_t timeout_milliseconds);
    KiottyNetTransition readBody(HttpSession& session, HttpState state);
    KiottyNetTransition reject(HttpSession& session, KiottyNetHttpStatus status);
    KiottyNetTransition dispatch(HttpSession& session);
    KiottyNetTransition startWork(HttpSession& session, KiottyNetConnectionStream stream);
    KiottyNetTransition sendNext(HttpSession& session, KiottyNetConnectionHandle connection);
    KiottyNetTransition startSending(HttpSession& session);
    void                sealResponse(HttpSession& session);
    void                startHeaderClock(HttpSession& session);
    uint32_t            headerTimeLeft(const HttpSession& session);
}
