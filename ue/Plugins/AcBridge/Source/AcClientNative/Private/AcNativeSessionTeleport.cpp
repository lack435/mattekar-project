#include "AcNativeSessionWorker.h"

#include "AcNativeSession.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"

bool FAcNativeSession::CopyTeleport(uint64 WorldEntrySequence, FAcNativeTeleportState& Out) const
{
	return Worker && Worker->CopyTeleport(WorldEntrySequence, Out);
}

bool FAcNativeSession::RequestTeleportReady(uint64 WorldEntrySequence, uint32 Sequence, uint32 DestinationCell)
{
	return Worker && Worker->RequestTeleportReady(WorldEntrySequence, Sequence, DestinationCell);
}

bool FAcNativeSession::RequestLogoffCovered(uint64 WorldEntrySequence)
{
	return Worker && Worker->RequestLogoffCovered(WorldEntrySequence);
}

bool FAcNativeSessionWorker::CopyTeleport(uint64 WorldEntrySequence, FAcNativeTeleportState& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || Update.WorldEntrySequence != WorldEntrySequence)
	{
		return false;
	}
	Out = TeleportHold.GetState();
	Out.bLogoffVisualRequested = LogoffVisualStart > 0.0 && FPlatformTime::Seconds() >= LogoffVisualStart;
	return true;
}

bool FAcNativeSessionWorker::RequestLogoffCovered(uint64 WorldEntrySequence)
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || Update.WorldEntrySequence != WorldEntrySequence ||
		LogoffVisualStart <= 0.0 || FPlatformTime::Seconds() < LogoffVisualStart)
	{
		return false;
	}
	bLogoffCovered = true;
	return true;
}

bool FAcNativeSessionWorker::RequestTeleportReady(uint64 WorldEntrySequence, uint32 Sequence, uint32 DestinationCell)
{
	FScopeLock Lock(&UpdateMutex);
	return Update.Phase == EAcNativeSessionPhase::InWorld && Update.WorldEntrySequence == WorldEntrySequence &&
		TeleportHold.RequestReady(Sequence, DestinationCell);
}

bool FAcNativeSessionWorker::UpdateTeleportLocked(double Now)
{
	const std::optional<AcCore::FPlayerTeleportState> Teleport = PlayerMovement.GetPendingTeleport();
	if (!Teleport)
	{
		if (TeleportHold.GetState().bActive)
		{
			// The server showed the player again without an arrival: the wait is over, and so is its cover (#9637).
			TeleportHold.Reset();
			TeleportParticleMark.Reset();
		}
		return false;
	}
	if (TeleportHold.Observe(*Teleport, Now))
	{
		// #7282: retail shows its waiting status centre-screen as each portal trip or recall starts.
		FAcNativeGameplayText Notice;
		Notice.Text = AcNativePortalSpaceNotice;
		Notice.ChatType = 0x1A;
		Notice.bScreen = true;
		AppendUiEvent({MoveTemp(Notice)});
		OriginalViewSoundListener = {};
		PresentationAudit->Expect(EAcNativePresentationKind::Teleport, PlayerId, Teleport->DestinationCell,
			FPlatformTime::Seconds(), TeleportHold.GetState().Sequence);
	}
	return TeleportHold.CanComplete(Now) && PlayerMovement.CompleteTeleport(Teleport->Stamp, Now);
}
