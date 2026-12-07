#include "../src/draw_suppression.h"
#include <assert.h>
#include <limits>
#include <math.h>

static void TranslucencyPolicy()
{
    // The client's ramp passes straight through.
    assert(AcSanitizeTranslucency(0.5f) == 0.5f);
    assert(AcSanitizeTranslucency(0.949f) == 0.949f);
    assert(AcSanitizeTranslucency(1.0f) == 1.0f);

    // Opaque, and every unusable read, degrade to opaque -- never to a bogus fade.
    assert(AcSanitizeTranslucency(0.0f) == 0.0f);
    assert(AcSanitizeTranslucency(-0.25f) == 0.0f);
    assert(AcSanitizeTranslucency(std::numeric_limits<float>::quiet_NaN()) == 0.0f);
    assert(AcSanitizeTranslucency(-std::numeric_limits<float>::infinity()) == 0.0f);

    // Overshoot clamps rather than faulting: it is still a full fade.
    assert(AcSanitizeTranslucency(1.5f) == 1.0f);
    assert(AcSanitizeTranslucency(std::numeric_limits<float>::infinity()) == 1.0f);

    // Whole-object fades are the only form a reader dissolves.
    assert(AcIsWholeObjectFade(1u, 1u));    // the monument door: one part, fading
    assert(AcIsWholeObjectFade(34u, 34u));
    assert(!AcIsWholeObjectFade(34u, 33u)); // partial: diagnostic only
    assert(!AcIsWholeObjectFade(34u, 0u));
    assert(!AcIsWholeObjectFade(0u, 0u));   // no parts is not a fade

    // Published translucency (issue #3462). Any object but the local rig passes through: a
    // remote player's Hollow weapon at its 0.7, the monument door mid-fade.
    assert(AcPublishedTranslucency(0.7f, false, 0.0f) == 0.7f);
    assert(AcPublishedTranslucency(0.95f, false, 0.0f) == 0.95f);
    // The local rig is capped at its steady translucency: a wielded Hollow Bow keeps its 0.5,
    // and the near-camera self-fade ramping its parts toward 1 does not get past it.
    assert(AcPublishedTranslucency(0.5f, true, 0.5f) == 0.5f);
    assert(AcPublishedTranslucency(0.97f, true, 0.5f) == 0.5f);
    // The player's own body (no steady translucency) publishes nothing even mid-fade, as before.
    assert(AcPublishedTranslucency(0.97f, true, 0.0f) == 0.0f);
    // A garbage steady read degrades to opaque, never to a bogus see-through rig.
    assert(AcPublishedTranslucency(0.5f, true, std::numeric_limits<float>::quiet_NaN()) == 0.0f);
}

int main()
{
    TranslucencyPolicy();
    // Object-level PhysicsState draw bits suppress regardless of parts.
    assert(AcIsDrawSuppressed(0x20u, 0u, 0u, false));
    assert(AcIsDrawSuppressed(0x4000u, 34u, 0u, false));

    // The local player's own FIRST-PERSON hide: acclient parks every part at NODRAW_DS
    // and leaves the object PhysicsState clean (0x400408 = REPORT_COLL|GRAVITY|EDGE_SLIDE,
    // no NODRAW/HIDDEN -- live-verified 2026-09-22). That is a property of acclient's
    // camera, not the object; the mirror is third-person and keeps drawing the body and
    // the wielded items (issue #1523). Only the rig is exempt from this part channel.
    assert(!AcIsDrawSuppressed(0x400408u, 34u, 34u, true));
    // Any OTHER object with an all-parts-NODRAW state -- the used monument door, or a
    // remote player caught mid-first-person -- still follows the part channel.
    assert(AcIsDrawSuppressed(0x400408u, 34u, 34u, false));

    // A GENUINE object-state hide is honored even for the local rig -- the mirror must
    // vanish the player exactly as acclient does:
    //   @cloak on: NODRAW_PS + CLOAKED_PS (0x50042C, live-verified 2026-09-22).
    assert(AcIsDrawSuppressed(0x50042Cu, 34u, 34u, true));
    //   portal / recall out: HIDDEN_PS while in portal space (0x404410, live-verified).
    assert(AcIsDrawSuppressed(0x404410u, 34u, 34u, true));
    // (Both of course still suppress a non-rig object too.)
    assert(AcIsDrawSuppressed(0x50042Cu, 34u, 34u, false));
    assert(AcIsDrawSuppressed(0x404410u, 34u, 34u, false));

    // A drawn static fixture: no draw bits, no NODRAW_DS parts.
    assert(!AcIsDrawSuppressed(0x10018u, 1u, 0u, false));
    // No parts at all (weenie-less / unloaded part array) is not evidence of hiding.
    assert(!AcIsDrawSuppressed(0x10018u, 0u, 0u, false));
    // Even the rig is not "hidden" merely for lacking parts -- the exemption is scoped to
    // the all-parts-NODRAW part channel, not to a part-less object.
    assert(!AcIsDrawSuppressed(0x400408u, 0u, 0u, true));

    // The used monument door: ETHEREAL added, object state otherwise unchanged, and its
    // only part reads NODRAW_DS -- the retail client no longer draws it.
    assert(AcIsDrawSuppressed(0x1001Cu, 1u, 1u, false));

    // A multi-part object with only some parts hidden stays drawn (partial hide is a
    // per-part channel, not object suppression) -- including the local rig.
    assert(!AcIsDrawSuppressed(0x10018u, 34u, 17u, false));
    assert(!AcIsDrawSuppressed(0x10018u, 34u, 33u, false));
    assert(AcIsDrawSuppressed(0x10018u, 34u, 34u, false));
    assert(!AcIsDrawSuppressed(0x400408u, 34u, 17u, true)); // rig, partial hide: drawn

    // The local-player RIG is identified by EXACT pointer identity against the client's own
    // player object: the player's own CPhysicsObj, or an item it wields (parent == player).
    // Never the broad 0x5xxxxxxx heuristic, so a remote player / unrelated object keeps
    // following suppression, and an unresolved (0) player object matches nothing (issue #1523).
    const uintptr_t kPlayer = 0x0A00u, kSword = 0x0B00u, kOther = 0x0C00u;
    assert(AcIsLocalPlayerRig(kPlayer, 0u, kPlayer));       // the player's own object
    assert(AcIsLocalPlayerRig(kSword, kPlayer, kPlayer));   // a sword wielded by the player
    assert(!AcIsLocalPlayerRig(kOther, 0u, kPlayer));       // an unrelated world object
    assert(!AcIsLocalPlayerRig(kOther, kOther, kPlayer));   // a child of some OTHER object
    assert(!AcIsLocalPlayerRig(kPlayer, 0u, 0u));           // player object not yet resolved
    assert(!AcIsLocalPlayerRig(0u, 0u, 0u));
    return 0;
}
