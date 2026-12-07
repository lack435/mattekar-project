// ui_events_hook.h -- capture the client's typed combat/appraisal notifications and
// verbatim retail victim prose
// (ADR 0013 Phase 7 UI, protocol v28+) so UE gets { Source, Target, Magnitude,
// DamageType } tuples instead of parsing the rendered combat log.
//
// Read-only arg-capture hooks on ClientCombatSystem's notification leaves and
// CM_Examine::SendNotice_SetAppraiseInfo (RVAs live-verified by the ADR 0013 P0
// spike, #267 / re/offsets/ui-semantic-events.md): capture the args, push a typed
// AcUiEvent onto a local ring, then call the original. Victim callbacks stay tagged text
// because retail has already composed their flavored sentence. The QueryHealthResponse
// leaf feeds the selected-target health fraction the selection channel publishes, and the
// QueryItemManaResponse leaf (v186) the selected item's mana.
#pragma once
#include "ac_bridge_protocol.h"

// Install / remove the notification hooks. Like the play-script hook, these assume
// MinHook is already initialized (the present hook owns MH_Initialize/Uninitialize),
// so call them between AcBridge_InstallPresentHook and AcBridge_RemovePresentHook.
// Each leaf is installed independently and best-effort: a failed prologue on one
// leaf skips only that leaf (its events simply never publish).
bool AcBridge_InstallUiEventHooks();
bool AcBridge_RemoveUiEventHooks();

// Drain captured combat/appraisal/chat events into the shared UI-event ring, appending
// each and publishing it by bumping ring->seq. Called from the publish tick (render
// thread). Safe against the capture side (takes the capture lock).
void AcBridge_PublishUiEvents(AcUiEvents* ring);

// v129: append one record to the capture ring (spell_hit_target.cpp publishes the spell lines it held
// for their projectiles through this). Takes the capture lock.
void AcBridge_PushUiEvent(const AcUiEvent* event);

// ADR 0017 P9b1. The appraisal hook captures a full AcItemDetailRecord synchronously
// (the client's AppraisalProfile is stack-owned and gone the moment the hook returns)
// into a bounded queue; this drains that queue into the shared snapshot on the render
// thread, so the shared region keeps exactly one writer. Records replace in place by
// iid, fill a free slot, or evict the least recently published one -- the monotonic
// detail_generation is the LRU stamp. playerEpoch is stamped on every record so a
// consumer can reject one from a previous identity.
//
// This fires for EVERY client appraisal, including retail examines and client-UI
// mouse-overs UE never asked for. Consumers must correlate, not assume ownership.
// v157: use is the item-use tail, written to the same slots as examine; v161: inscription likewise; v164: lines.
void AcBridge_PublishItemDetails(AcItemDetailSnapshot* snap, AcItemExamineTail* examine, AcItemUseTail* use,
                                 AcItemInscriptionTail* inscription, AcItemLinesTail* lines, uint32_t playerEpoch);

// Clear the capture queue and the published snapshot on bridge reload. Goes through the
// seqlock rather than a bare memset: dllmain's blanket buffer clear only runs for a NEW
// writer process, while a DLL reload keeps the PID and a reader may be mid-copy. The
// generation keeps advancing so a stale record can never look fresh afterwards.
void AcBridge_ResetItemDetails(AcItemDetailSnapshot* snap, AcItemExamineTail* examine, AcItemUseTail* use,
                               AcItemInscriptionTail* inscription, AcItemLinesTail* lines);

// Latest selected-target health the client pushed (Handle_Combat__QueryHealthResponse,
// RVA 0x16B2A0): the (target iid, fraction) of the most recent response. Returns true
// and fills *target/*health when a response has been captured this session. The
// selection gather uses it only when *target matches the currently selected iid.
bool AcBridge_GetTargetHealth(uint32_t* target, float* health);

// v186 (#5403): the latest item-mana answer the client handled (ClientUISystem::
// Handle_Item_QueryItemManaResponse, RVA 0x164D80): its item iid, fraction and whether it succeeded.
// Returns true and fills the outputs when an answer has been captured this session. The selection
// gather uses it only for a successful answer about the currently selected iid.
bool AcBridge_GetItemMana(uint32_t* iid, float* fraction, bool* succeeded);

// v105: the AddTextToScroll (system text) hook, installed by AcBridge_InstallUiEventHooks. It runs on
// every line the client prints, so the unload removes it UNDER the render-thread park like the other
// render-thread leaves (present_hook.cpp): false when a callback is mid-detour or another thread was
// ever seen in it. The install re-arms it after a refused unload.
bool AcBridge_InstallSystemTextHook();
bool AcBridge_RemoveSystemTextHook(DWORD renderThreadId);

// Between Begin and End, the lines the client prints on the calling thread are not published: the
// bridge's replay of a retail UI step the player already saw in Mattekar (a use-on's compatibility
// check and target-mode entry print "Using the X on Y" and "Choose a target for the X" again at
// dispatch, F6b). Nests.
void AcBridge_BeginQuietSystemText();
void AcBridge_EndQuietSystemText();

// v105: how many centre-screen lines (chat type 0x1A, AC_UI_SYSTEM_TEXT_SCREEN) the AddTextToScroll
// hook has published so far. An inventory operation baselines it when it goes to the game and sets
// AC_INVENTORY_RESULT_GAME_SCREEN_TEXT on its result if it moved.
uint32_t AcBridge_ReadScreenTextSeq();
