#pragma once

#include "ac_bridge_protocol.h"

#include <stdint.h>

// #2342: the close reason one call of retail's gmExternalContainerUI::CloseCurrentContainer
// (0x4CC8A0) is evidence for. The call is the player's close only while the window still holds its
// ground object: the close button hides the window, OnVisibilityChanged (0x4CCB40) calls the close,
// and the close sends the Use that asks the server to close the container. When ClientUISystem
// clears the ground object first (ClientUISystem::SetGroundObject 0x5652B0 raising the
// SetGroundObject(0) notice), the same hide reaches the close with nothing left to close: that is
// the server's CloseGroundContainer (game event 0x0052; ACE's chest reset timer sends it 120 s
// after an open), the container itself moving, or another container or a vendor replacing it.
// That call is evidence of nothing, so the session keeps whatever reason came first, or the
// terminal default below.
static inline uint32_t AcExternalContainerCloseCallReason(uint32_t uiGroundObject)
{
    return uiGroundObject ? AC_EXTERNAL_CLOSE_USER : AC_EXTERNAL_CLOSE_NONE;
}

// The reason a closed session publishes: the latched evidence, else the server's close. The UI
// closes only through the hooked paths, so a session that ends with no evidence was closed by a
// server notice.
static inline uint32_t AcExternalContainerTerminalReason(uint32_t latchedReason)
{
    return latchedReason == AC_EXTERNAL_CLOSE_NONE ? AC_EXTERNAL_CLOSE_SERVER : latchedReason;
}
