// AcBridgeInputWriterAction.cpp -- the UE side of the ADR 0043 in-world action mailbox
// (AcActionExtension, introduced in protocol v90; the live version is
// AC_BRIDGE_PROTOCOL_VERSION). The MCP server is the mailbox's usual writer; this is
// the same publish/result seqlock so an in-editor tool (the ac.LightingMenu client clock)
// can drive the client's real time of day and weather without the MCP tools. Only
// SET_LIGHTING_PHASE and SET_WEATHER_DAY_GROUP are exposed: the other operations already have
// UE-owned AcInput channels.

#include "AcBridgeInputWriter.h"

#include "HAL/PlatformTime.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace
{
	// Opaque correlation id, reflected in the result (lo/hi). Process-unique is enough.
	uint64 NextActionRequestId()
	{
		static uint64 Counter = 0;
		return (static_cast<uint64>(FPlatformTime::Cycles64() & 0xFFFFFFFFull) << 32) | (++Counter);
	}
}

bool FAcBridgeInputWriter::SubmitLightingPhase(float Phase, bool bRestore, uint32& OutPublishSeq)
{
	OutPublishSeq = 0u;
	if (!bRestore && (!FMath::IsFinite(Phase) || Phase < 0.0f || Phase >= 1.0f))
	{
		return false;
	}
	// The mailbox carries the float phase as its IEEE-754 bit pattern in the uint32
	// lighting_phase field (the bridge memcpy's it back to a float).
	uint32 PhaseBits = 0u;
	if (!bRestore)
	{
		FMemory::Memcpy(&PhaseBits, &Phase, sizeof(PhaseBits));
	}
	return SubmitAction(AC_ACTION_OP_SET_LIGHTING_PHASE,
		bRestore ? AC_ACTION_FLAG_LIGHTING_RESTORE : AC_ACTION_FLAG_NONE, PhaseBits, 0u, OutPublishSeq);
}

bool FAcBridgeInputWriter::SubmitWeatherDayGroup(uint32 DayGroup, bool bRestore, uint32& OutPublishSeq)
{
	OutPublishSeq = 0u;
	return SubmitAction(AC_ACTION_OP_SET_WEATHER_DAY_GROUP,
		bRestore ? AC_ACTION_FLAG_WEATHER_RESTORE : AC_ACTION_FLAG_NONE, 0u, bRestore ? 0u : DayGroup,
		OutPublishSeq);
}

bool FAcBridgeInputWriter::SubmitAction(uint32 Operation, uint32 Flags, uint32 LightingPhaseBits,
	uint32 WeatherDayGroup, uint32& OutPublishSeq)
{
	OutPublishSeq = 0u;
	if (Shared == nullptr)
	{
		return false;
	}
	if (!TryLockInput())
	{
		return false;
	}
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		UnlockInput();
		return false;
	}
	AcActionExtension& Ext = Shared->action_extension;
	AcActionOperationMailbox& Mailbox = Ext.mailbox;
	const uint32 Cur = Mailbox.publish_seq;
	// An even, non-zero publish_seq the writer has not acknowledged is an earlier request.
	// Reclaim it only if the bridge has already published that request's terminal result
	// (nothing is racing the client); otherwise refuse rather than overwrite an action that
	// may still be in flight. Mirrors mcp/ac_mcp_server.py _publish_action. An ODD value is
	// a writer that died mid-publish; we hold the mutex, so it is safe to overwrite.
	if (Cur != 0u && (Cur & 1u) == 0u && Cur != Mailbox.terminal_ack_seq)
	{
		const uint32 RcSeq = Ext.result_control.seq;
		FPlatformMisc::MemoryBarrier();
		const uint32 ResultPublish = Ext.result_control.result_publish_seq;
		FPlatformMisc::MemoryBarrier();
		const bool bCompleted = RcSeq != 0u && (RcSeq & 1u) == 0u &&
			Ext.result_control.seq == RcSeq && ResultPublish == Cur;
		if (!bCompleted)
		{
			UnlockInput();
			return false;
		}
		Mailbox.terminal_ack_seq = Cur;
	}
	const uint32 Writing = (Cur & ~1u) + 1u; // odd: write in progress
	const uint32 Published = Writing + 1u;    // next even: published
	const uint64 RequestId = NextActionRequestId();
	Mailbox.publish_seq = Writing;
	FPlatformMisc::MemoryBarrier();
	Mailbox.schema = AC_ACTION_MAILBOX_SCHEMA;
	Mailbox.request_id_lo = static_cast<uint32>(RequestId);
	Mailbox.request_id_hi = static_cast<uint32>(RequestId >> 32);
	Mailbox.operation = Operation;
	Mailbox.flags = Flags;
	Mailbox.object_iid = 0u;
	Mailbox.verb = 0u;
	Mailbox.spell_id = 0u;
	Mailbox.combat_mode = 0u;
	Mailbox.lighting_phase = LightingPhaseBits;
	Mailbox.render_policy = 0u;
	Mailbox.requester_pid = 0u;
	Mailbox.weather_day_group = WeatherDayGroup;
	FMemory::Memzero(Mailbox.chat_command, sizeof(Mailbox.chat_command));
	FMemory::Memzero(Mailbox.capture_path, sizeof(Mailbox.capture_path));
	// Publish (even) last, so the bridge only observes a complete payload.
	FPlatformMisc::MemoryBarrier();
	Mailbox.publish_seq = Published;
	UnlockInput();
	OutPublishSeq = Published;
	return true;
}

bool FAcBridgeInputWriter::ReadActionResult(uint32 PublishSeq, uint32& OutTerminalState, uint32& OutErrorCode)
{
	OutTerminalState = AC_ACTION_TERMINAL_NONE;
	OutErrorCode = AC_ACTION_ERROR_NONE;
	if (Shared == nullptr || PublishSeq == 0u)
	{
		return false;
	}
	const AcActionExtension& Ext = Shared->action_extension;
	// Supersession: the mailbox is shared with the MCP writer, which may reclaim a
	// completed-but-unacknowledged slot (or a dead writer's odd seq) and publish its own
	// action before we read ours. Once publish_seq has moved past PublishSeq our result is
	// gone for good, so report it as such (TERMINAL_NONE) rather than waiting forever.
	if (Ext.mailbox.publish_seq != PublishSeq)
	{
		return true;
	}
	const uint32 RcSeq = Ext.result_control.seq;
	if (RcSeq == 0u || (RcSeq & 1u) != 0u)
	{
		return false; // the bridge is mid-write (or has never answered)
	}
	FPlatformMisc::MemoryBarrier();
	if (Ext.result_control.result_publish_seq != PublishSeq)
	{
		return false;
	}
	const AcActionOperationResult Result = Ext.result;
	FPlatformMisc::MemoryBarrier();
	if (Ext.result_control.seq != RcSeq || Result.published_seq != PublishSeq)
	{
		return false; // torn: try again next tick
	}
	OutTerminalState = Result.terminal_state;
	OutErrorCode = Result.error_code;
	// Free the slot for the next action (advisory; the bridge keys off publish_seq).
	if (TryLockInput())
	{
		if (Shared->action_extension.mailbox.publish_seq == PublishSeq)
		{
			Shared->action_extension.mailbox.terminal_ack_seq = PublishSeq;
		}
		UnlockInput();
	}
	return true;
}
