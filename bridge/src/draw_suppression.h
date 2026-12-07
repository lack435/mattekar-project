#pragma once

#include <stdint.h>

// Client draw suppression, folded into AC_OBJ_NODRAW by the object walk.
//
// The client stops drawing an object that still lives in CObjectMaint through two
// independent mechanisms, and the mirror must follow both:
//
//   1. CPhysicsObj.state carries NODRAW_PS (0x20) or HIDDEN_PS (0x4000) -- set by
//      CPhysicsObj::set_nodraw / SetNoDraw (a collided projectile, a hidden object,
//      @cloak on = NODRAW_PS+CLOAKED_PS, portal/recall out = HIDDEN_PS).
//   2. Every live CPhysicsPart carries draw_state NODRAW_DS (1) -- set per part by
//      CPhysicsPart::SetNoDraw, which animation hooks drive. A TransparentPart hook
//      that fades a part to translucency 1.0 lands here: the Holtburg monument door
//      (setup 0x02000D55, anim 0x03000919) keeps state 0x1001C and a default gfx
//      while open, but its single part reads draw_state 1 (live-verified 2026-09-15,
//      issue #1416). The object-level state never changes, so (1) alone misses it.
//      acclient's first-person self-hide of the local player also lives ENTIRELY on
//      this channel: every part parks at NODRAW_DS while the object state stays clean
//      (no NODRAW_PS/HIDDEN_PS) -- live-verified 2026-09-22, issue #1523.
//
// A partially hidden multi-part object (some parts NODRAW_DS) is NOT suppressed here:
// the object as a whole is still drawn, and per-part visibility is not published yet.
//
// The LOCAL player's RIG is exempt from ONE of these mechanisms only -- the per-part
// channel -- because that is the sole mechanism acclient's first-person camera uses.
// Live-verified 2026-09-22 (issue #1523), the three ways the player rig gets hidden are
// cleanly distinguishable by WHICH channel they trip:
//   * First person: acclient parks every part at NODRAW_DS and leaves the object's
//     PhysicsState untouched (no NODRAW_PS/HIDDEN_PS). This is a property of acclient's
//     camera, not the object; the mirror is an independent third-person view and must keep
//     drawing the body + wielded items. So the rig is EXEMPT from the part channel.
//   * @cloak on: sets object NODRAW_PS (with CLOAKED_PS) -- a genuine gameplay hide.
//   * Portal / recall out: sets object HIDDEN_PS while in portal space -- also genuine.
// The last two are real hides the mirror MUST follow, and both live on the object-state
// channel -- so that channel is ALWAYS honored, even for the rig. Only the part channel is
// exempted, and only for the rig; every other object (incl. the used monument door, #1416,
// and a remote player caught mid-first-person) still follows both. See AcIsLocalPlayerRig.
static inline bool AcIsDrawSuppressed(uint32_t physicsState, uint32_t liveParts,
                                      uint32_t noDrawParts, bool isLocalPlayerRig)
{
    const uint32_t PS_NODRAW = 0x20u, PS_HIDDEN = 0x4000u;
    // Object-state hide: @cloak (NODRAW), portal/recall out (HIDDEN), a collided
    // projectile. A genuine hide -- always honored, so the mirror vanishes the rig
    // exactly as acclient does.
    if ((physicsState & (PS_NODRAW | PS_HIDDEN)) != 0u) return true;
    // Part-channel hide (every live part NODRAW_DS, object state otherwise clean): the
    // used monument door AND acclient's first-person self-hide look identical here, but
    // only the latter must be ignored -- and it is exactly the local rig.
    if (liveParts > 0u && noDrawParts == liveParts) return !isLocalPlayerRig;
    return false;
}

// Whether this object belongs to the local player's RIG: the player's own CPhysicsObj, or an
// item it wields (a direct child whose CPhysicsObj.parent points back at the player object).
// Identity is EXACT pointer identity against the client's own player object (CPlayerSystem,
// PLAYER_OBJECT_RVA) -- never the object walk's broad 0x5xxxxxxx "any player GUID" heuristic,
// which would let a remote player's NODRAW / HIDDEN state bypass suppression while the local
// player is unresolved. This gates BOTH mirror exemptions for the rig: the part-channel draw
// suppression (AcIsDrawSuppressed, the first-person self-hide) and the near-camera
// translucency fade the client ramps across the first<->third transition. A zero playerObject
// means "unknown", so nothing matches and every object keeps following suppression until the
// real player object resolves (issue #1523).
static inline bool AcIsLocalPlayerRig(uintptr_t node, uintptr_t parent, uintptr_t playerObject)
{
    return playerObject != 0u && (node == playerObject || parent == playerObject);
}

// Sanitize one CPhysicsPart.curTranslucency read (0 = opaque, 1 = invisible) before it
// enters the published AcTranslucencyFrame. The walk reads live client memory, so a
// transient or garbage part must degrade to "opaque" rather than publish a bogus fade:
// NaN fails every ordered comparison, so the negated `> 0` test catches it along with
// negatives. Values above 1 clamp instead of being dropped -- the client ramps toward
// 1.0 and a slight overshoot is still a full fade, not a fault.
static inline float AcSanitizeTranslucency(float translucency)
{
    if (!(translucency > 0.0f)) return 0.0f; // NaN, negative, or exactly opaque
    return translucency > 1.0f ? 1.0f : translucency;
}

// The part translucency the walk publishes for one object (issue #3462). Any object but the
// local player's rig publishes its parts as the client draws them. The rig is capped at its
// CPhysicsObj.translucencyOriginal, the weenie's own steady translucency (a Hollow Bow's 0.5),
// because TWO things ramp a WHOLE-object curTranslucency fade on the rig (both live-verified
// 2026-09-22, issue #1523) and dropping that ramp is correct for both:
//   1. acclient's first-person near-camera self-fade, ramped as the camera crosses the near band on
//      the first<->third transition. A property of acclient's camera (it rides ONLY curTranslucency,
//      with no play_script); the mirror's independent third-person view must not follow it.
//   2. the portal/recall reform fade-in (play_script 0x3300032F, a TransparentHook ramping 1->0; the
//      hide-out is 0x33000331 + HIDDEN_PS). A genuine fade, but the mirror gets it authoritatively
//      through the script-event dissolve channel (ScriptTransparentRamps -> ActorDissolveHold), so the
//      raw record would only double-drive it.
// What the cap keeps is a translucent weapon the player wields; the player's own body has no steady
// translucency, so it still publishes nothing. If a NON-script whole-object player fade is ever added,
// do NOT lower the cap: gate it on the published camera-to-player distance (f->header.camera.origin)
// so a real fade still mirrors while the near-camera artifact does not.
static inline float AcPublishedTranslucency(float partTranslucency, bool isLocalPlayerRig,
                                            float objectSteadyTranslucency)
{
    if (!isLocalPlayerRig) return partTranslucency;
    const float steady = AcSanitizeTranslucency(objectSteadyTranslucency);
    return partTranslucency < steady ? partTranslucency : steady;
}

// Whether a translucency record describes a WHOLE-object fade, the only form readers
// apply. A partial set (some parts still opaque) is published for diagnostics but must
// not dissolve the whole actor, since per-part opacity is not mirrored yet.
static inline bool AcIsWholeObjectFade(uint32_t liveParts, uint32_t translucentParts)
{
    return liveParts > 0u && translucentParts == liveParts;
}
