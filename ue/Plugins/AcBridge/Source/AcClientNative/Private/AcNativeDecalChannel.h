#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "AcCore/AcDecalReplayLog.h"
#include "AcCore/AcInventoryEvents.h"
#include "AcNativeActionPipe.h"
#include "ac_decal_action_channel.h"
#include "ac_decal_overlay.h"

namespace AcDecal { struct FNativeMessageSection; }
namespace AcCore { struct FConfirmationEvent; struct FObjectPosition; }

// Decal's BusyState for the item action awaiting the server (re/wire/decal-busy-state.md): 0 for an action
// Decal documents no value for.
AcDecal::EBusyState AcNativeDecalBusyState(AcCore::EInventoryActionType Type, bool bItemOwned);

/** The native session's local sidecar transport. Called only by the transport thread. */
class FAcNativeDecalChannel final
{
public:
	~FAcNativeDecalChannel();

	bool Open();
	void Close();
	const FString& GetEndpoint() const { return Endpoint; }

	uint32 Record(uint8 Direction, uint16 Queue, const uint8* Bytes, uint32 Size);
	void RecordVendorClose(uint32 VendorId);
	void RecordChatCommand(uint32 Sequence, const FString& Line);
	void RecordChatClick(uint32 Id, const FString& Text);
	bool RecordServerChat(uint32 Sequence, const uint8* Bytes, uint32 Size);
	bool RecordServerChatLine(uint32 Sequence, uint32 ChatType, const FString& Line);
	void PublishSelection(uint32 ObjectId);
	void PublishGameClock(double Seconds);
	void PublishBusyState(AcDecal::EBusyState State, uint32 ItemId);
	void PublishPlayerPose(uint32 ObjectId, const AcCore::FObjectPosition& Position);
	void ResetCharacter();
	// Answers a late-attaching sidecar's request for the replay log (#5578), between messages so the log
	// and the ring cursor describe the same point. True when it answered one: the log's size and whether it fit.
	bool ServiceReplayLog(uint64& OutBytes, uint32& OutRecords, bool& bOutComplete);
	// The session holds its update lock for confirmation mutations and UI reads.
	TOptional<uint32> ObserveConfirmation(const AcCore::FConfirmationEvent& Event, uint32 RecordSequence, double Now);
	uint32 GetConfirmationRecord(uint32 Type, uint32 Context) const;
	void ConsumeConfirmation(uint32 Type);
	bool IsPromptDeferred(uint32 Type, uint32 Context) const;
	bool PresentConfirmation(uint32 Type, uint32 Context);
	void PresentExpiredConfirmations(double Now, TFunctionRef<void(uint32, uint32)> OnVisible);
	AcDecal::EResult SetAutorun(bool bEnabled);
	bool IsAutorunActive();
	// A plugin's held motions (AcDecal::EAction::SetMotion), released when the sidecar process that set them ends.
	AcDecal::EResult SetPluginMotion(uint32 Buttons);
	uint32 GetPluginMotion();

	bool Receive(AcDecal::FRequest& OutRequest, uint64& OutTicket) { return Actions.Receive(OutRequest, OutTicket); }
	// The line a ChatText or RunCommand request, or the name a FellowshipCreate request, carried; else empty.
	const FString& GetRequestText() const { return Actions.GetRequestText(); }
	void Reply(uint64 Ticket, AcDecal::EResult Result, uint32 Detail = 0) { Actions.Reply(Ticket, Result, Detail); }

private:
	void ReleaseAutorun();
	void ReleasePluginMotion();

	struct FConfirmation
	{
		uint32 Context = 0;
		uint32 RecordSequence = 0;
		double PresentAfter = 0.0;
	};

	FString Endpoint;
	FAcNativeActionPipe Actions;
	void* AutorunProcess = nullptr;
	uint32 AutorunProcessId = 0;
	void* MotionProcess = nullptr;
	uint32 PluginMotion = 0;
	AcDecal::FNativeMessageSection* Ring = nullptr;
	AcCore::FDecalReplayLog ReplayLog;
	uint32 AnsweredReplayRequest = 0;
	void* RingMapping = nullptr;
	// The overlay section (ac_decal_overlay.h) lives as long as the endpoint. UE's composite
	// maps its own view by name; the sidecar maps one to publish.
	void* OverlayMapping = nullptr;
	void* MarkersMapping = nullptr;
	TMap<uint32, FConfirmation> Confirmations;
};
