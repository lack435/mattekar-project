// #2342: an open chest the server closes (ACE's chest reset, game event 0x0052) read as the player's
// close, because retail's CloseCurrentContainer runs on that path too, after the ground object is
// already gone.
#include "external_container_close_policy.h"

// The reason a session publishes when the close hook is the only evidence, as the bridge composes
// them: the hook's latch (first evidence wins), then the terminal default.
static uint32_t PublishedReason(uint32_t earlierEvidence, uint32_t uiGroundObjectAtClose)
{
    uint32_t latched = earlierEvidence;
    if (latched == AC_EXTERNAL_CLOSE_NONE) {
        latched = AcExternalContainerCloseCallReason(uiGroundObjectAtClose);
    }
    return AcExternalContainerTerminalReason(latched);
}

int main()
{
    const uint32_t chest = 0x800002A8u;

    // The close button: the window still holds the chest, and the close sends the Use.
    if (AcExternalContainerCloseCallReason(chest) != AC_EXTERNAL_CLOSE_USER) return 1;
    if (PublishedReason(AC_EXTERNAL_CLOSE_NONE, chest) != AC_EXTERNAL_CLOSE_USER) return 2;

    // CloseGroundContainer: ClientUISystem cleared the ground object, then the hide reached the
    // close with nothing to close. The call is no evidence; the session reads as the server's.
    if (AcExternalContainerCloseCallReason(0u) != AC_EXTERNAL_CLOSE_NONE) return 3;
    if (PublishedReason(AC_EXTERNAL_CLOSE_NONE, 0u) != AC_EXTERNAL_CLOSE_SERVER) return 4;

    // Earlier evidence still wins: Mattekar's own close records the player's close before the
    // server's notice arrives, and a range exit records range before its generic close.
    if (PublishedReason(AC_EXTERNAL_CLOSE_USER, 0u) != AC_EXTERNAL_CLOSE_USER) return 5;
    if (PublishedReason(AC_EXTERNAL_CLOSE_RANGE, chest) != AC_EXTERNAL_CLOSE_RANGE) return 6;

    // The terminal default passes every recorded reason through unchanged.
    if (AcExternalContainerTerminalReason(AC_EXTERNAL_CLOSE_PLAYER_EPOCH) !=
            AC_EXTERNAL_CLOSE_PLAYER_EPOCH) {
        return 7;
    }
    if (AcExternalContainerTerminalReason(AC_EXTERNAL_CLOSE_SERVER) != AC_EXTERNAL_CLOSE_SERVER) {
        return 8;
    }
    return 0;
}
