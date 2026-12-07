// examine_text_capture.h -- v156 (#3804): the words retail's player and creature examine panels set,
// captured while the client fills them and packed into the appraisal's examine_text.
//
// CM_Examine::SendNotice_SetAppraiseInfo (the bridge's appraisal hook) runs the examine panel's fill
// synchronously on the client thread: CharExamineUI::SetAppraiseInfo for a player (or an NPC with a
// profession), CreatureExamineUI::SetAppraiseInfo for a creature (re/offsets/ui-semantic-events.md).
// While a capture is open on this thread, hooks on those two fills and on
// BasicCreatureExamineUI::AddLineToMiscInfo pack each headline and misc-info row the panel sets.
// Item examines set none. All three run only during an examine, never per frame.
#pragma once
#include "ac_bridge_protocol.h"

// Install / remove the three leaves (best-effort, each prologue-checked; a mismatch hooks none of
// them, so no examine text publishes). MinHook must be initialized, as for the UI-event hooks.
void AcBridge_InstallExamineTextHooks(uintptr_t base);
bool AcBridge_RemoveExamineTextHooks();

// Open a capture into Out for the panel fill that runs inside the current appraisal notice, and
// close it after the notice returns. One at a time, on the client thread.
void AcBridge_BeginExamineText(AcUiAppraisal* Out);
void AcBridge_EndExamineText();
