#pragma once

#include "ac_bridge_protocol.h"

// Consume one v98 background-appraisal request (ADR 0046 P3-14b) and answer it: call the client's
// CM_Item::Event_Appraise for the requested iid -- no selection, no examine panel, no busy count
// -- and publish the outcome in shared->appraisal_ack. Call once per tick from the client's main
// thread (the DoFrameSleep tick, alongside AcBridge_ApplyInput).
void AcBridge_ApplyBackgroundAppraisal(AcBridgeShared* shared);

// The ADR 0043 action mailbox dispatched an appraise (EXAMINE) or an admin command: hold
// background appraisals for AC_APPRAISAL_MCP_HOLD_MS so they cannot replace the server's
// last-appraised target between an MCP appraise and the command that acts on it. Main thread.
void AcBridge_NoteMcpAppraisalTargetUse();
