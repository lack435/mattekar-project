#include "AcUiAppraisals.h"

#include "AcBridgeInput.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterModel.h"
#include "AcFrameContext.h"
#include "AcInventoryDomain.h"
#include "AcLobbyDomain.h"
#include "AcMagicModel.h"
#include "AcUiInventoryModel.h"
#include "AcUiModel.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

static bool AcIsValidAppraisalId(int64 Iid)
{
	return Iid > 0 && Iid <= 0xFFFFFFFFll;
}

void UAcUiAppraisals::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Bind(Owner.GetUiModel(), Owner.GetInventoryModel(), Owner.GetMagicModel(), Owner.GetCharacterModel());
	if (UAcBridgeInput* Input = Owner.GetInputSource())
	{
		Input->OnExamineRequested().AddUObject(this, &UAcUiAppraisals::HandleExamineRequested);
	}
}

void UAcUiAppraisals::Deinitialize()
{
	if (UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		Input->OnExamineRequested().RemoveAll(this);
	}
	Unbind();
	Queue.Reset();
	InFlight = FInFlightRequest();
	OrphanModSuppressions.Reset();
	PendingReceivedAppraisals.Reset();
	CachedResults.Reset();
	OnAppraisalFinished.Clear();
	TestTransport.Reset();
	bInWorld = false;
	bInPortal = false;
	bHasStepNow = false;
	LastStepNow = 0.0;
	PendingPlayerExamineIid = 0;
	PlayerExamineDeadline = 0.0;
	NextAllowedSendSeconds = 0.0;
	Subsystem = nullptr;
}

void UAcUiAppraisals::Bind(UAcUiModel* InUiModel, UAcUiInventoryModel* InInventory, UAcMagicModel* InMagic,
	UAcCharacterModel* InCharacter)
{
	Unbind();
	UiModel = InUiModel;
	Inventory = InInventory;
	Magic = InMagic;
	Character = InCharacter;
	if (UiModel)
	{
		UiModel->SetAppraisalsInterceptor(this);
		UiModel->OnAppraisal.AddUniqueDynamic(this, &UAcUiAppraisals::HandleAppraisal);
	}
}

void UAcUiAppraisals::Unbind()
{
	if (UiModel)
	{
		UiModel->SetAppraisalsInterceptor(nullptr);
		UiModel->OnAppraisal.RemoveDynamic(this, &UAcUiAppraisals::HandleAppraisal);
	}
	UiModel = nullptr;
	Inventory = nullptr;
	Magic = nullptr;
	Character = nullptr;
}

void UAcUiAppraisals::OnBridgeLost()
{
	bInWorld = false;
	bInPortal = false;
	LastBridgeEpoch = 0;
	LastPlayerIid = 0;
	LastTeleportSeq.Reset();
	LastNativeTeleportSeq = 0;
	PendingPlayerExamineIid = 0;
	PlayerExamineDeadline = 0.0;
	OrphanModSuppressions.Reset();
	PendingReceivedAppraisals.Reset();
	FinishPendingAsGone(/*bClearCache=*/true);
}

bool UAcUiAppraisals::IsInFlightConfirmedDispatched() const
{
	if (InFlight.Stage == EInFlightStage::AwaitingAnswer)
	{
		return true;
	}
	if (InFlight.Stage == EInFlightStage::AwaitingAck)
	{
		FAcBridgeInputWriter* Writer = Subsystem ? Subsystem->GetInputWriter() : nullptr;
		FAcAppraisalAckState Ack;
		return Writer && InFlight.RetailAckSeq != 0u && Writer->ReadAppraisalAck(Ack) &&
			Ack.RequestSeq == InFlight.RetailAckSeq && Ack.Result == AC_APPRAISAL_ACK_SENT;
	}
	if (InFlight.Stage == EInFlightStage::AwaitingSend && AcIsValidAppraisalId(InFlight.Entry.Iid))
	{
		double SentAt = 0.0;
		const uint32 ObjectId = static_cast<uint32>(InFlight.Entry.Iid);
		if (TestTransport && TestTransport->GetDispatch)
		{
			return TestTransport->GetDispatch(ObjectId, InFlight.QueuedPlatformSeconds, SentAt) ==
				EAcNativeAppraisalDispatch::Sent;
		}
		if (const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr)
		{
			if (Lobby->IsNativeBackend())
			{
				return Lobby->GetNativeAppraisalDispatch(ObjectId, InFlight.QueuedPlatformSeconds, SentAt) ==
					EAcNativeAppraisalDispatch::Sent;
			}
		}
	}
	return false;
}

bool UAcUiAppraisals::TryConsumeModOnlyAppraisal(const FAcUiAppraisal& Appraisal)
{
	if (Appraisal.Iid <= 0)
	{
		return false;
	}
	if (PendingPlayerExamineIid == Appraisal.Iid)
	{
		return false;
	}
	if (const UAcInventoryDomain* InventoryDomain = Subsystem ? Subsystem->GetInventoryDomain() : nullptr)
	{
		if (InventoryDomain->GetBackgroundAppraisalInFlightIid() == Appraisal.Iid)
		{
			return false;
		}
	}
	const double Now = bHasStepNow ? LastStepNow : FPlatformTime::Seconds();
	for (int32 Index = OrphanModSuppressions.Num() - 1; Index >= 0; --Index)
	{
		if (Now >= OrphanModSuppressions[Index].Deadline)
		{
			OrphanModSuppressions.RemoveAt(Index, 1, EAllowShrinking::No);
		}
	}
	for (int32 Index = 0; Index < OrphanModSuppressions.Num(); ++Index)
	{
		if (OrphanModSuppressions[Index].Iid == Appraisal.Iid)
		{
			OrphanModSuppressions.RemoveAt(Index, 1, EAllowShrinking::No);
			PendingReceivedAppraisals.Add(Appraisal);
			return true;
		}
	}
	if (InFlight.Stage == EInFlightStage::None || InFlight.bModReplyConsumed ||
		InFlight.Entry.Iid != Appraisal.Iid || !IsInFlightConfirmedDispatched())
	{
		return false;
	}
	InFlight.bModReplyConsumed = true;
	PendingReceivedAppraisals.Add(Appraisal);
	return true;
}

void UAcUiAppraisals::HandleAppraisal(const FAcUiAppraisal& Appraisal)
{
	if (Appraisal.Iid <= 0)
	{
		return;
	}
	// Buffer until TickDomain runs after UAcInventoryDomain::IngestItemDetails in the same frame so the v60 detail
	// half (spells, requirements, material, tinkers, set, ratings, extras) is already present.
	PendingReceivedAppraisals.Add(Appraisal);
}

void UAcUiAppraisals::HandleExamineRequested(uint32 ObjectId)
{
	HandleExamineRequestedAt(ObjectId, bHasStepNow ? LastStepNow : FPlatformTime::Seconds());
}

void UAcUiAppraisals::HandleExamineRequestedAt(uint32 ObjectId, double Now)
{
	if (ObjectId == 0u)
	{
		return;
	}
	PendingPlayerExamineIid = static_cast<int64>(ObjectId);
	PlayerExamineDeadline = Now + PlayerExamineYieldSeconds;
}

bool UAcUiAppraisals::AddOwnerToEntry(FQueueEntry& Entry, const UObject* Owner)
{
	if (Owner == nullptr)
	{
		Entry.bHasUnownedRequester = true;
		return true;
	}
	for (const TWeakObjectPtr<const UObject>& Existing : Entry.Owners)
	{
		if (Existing.Get() == Owner)
		{
			return true;
		}
	}
	Entry.Owners.Add(Owner);
	return true;
}

void UAcUiAppraisals::RemoveOwnerFromEntry(FQueueEntry& Entry, const UObject* Owner)
{
	if (Owner == nullptr)
	{
		return;
	}
	Entry.Owners.RemoveAll([Owner](const TWeakObjectPtr<const UObject>& Candidate)
	{
		return !Candidate.IsValid() || Candidate.Get() == Owner;
	});
}

bool UAcUiAppraisals::Request(int64 Iid, UObject* Owner)
{
	if (!bInWorld || bInPortal || !AcIsValidAppraisalId(Iid))
	{
		return false;
	}
	PruneDeadOwners();
	if (InFlight.Stage != EInFlightStage::None && InFlight.Entry.Iid == Iid)
	{
		AddOwnerToEntry(InFlight.Entry, Owner);
		InFlight.bCancelled = false;
		return true;
	}
	for (FQueueEntry& Entry : Queue)
	{
		if (Entry.Iid == Iid)
		{
			AddOwnerToEntry(Entry, Owner);
			return true;
		}
	}
	const int32 ActiveCount = Queue.Num() + (InFlight.Stage != EInFlightStage::None ? 1 : 0);
	if (ActiveCount >= MaxQueueSize)
	{
		return false;
	}
	FQueueEntry& Added = Queue.AddDefaulted_GetRef();
	Added.Iid = Iid;
	AddOwnerToEntry(Added, Owner);
	return true;
}

void UAcUiAppraisals::Cancel(int64 Iid, UObject* Owner)
{
	if (!AcIsValidAppraisalId(Iid) || Owner == nullptr)
	{
		return;
	}
	if (InFlight.Stage != EInFlightStage::None && InFlight.Entry.Iid == Iid)
	{
		RemoveOwnerFromEntry(InFlight.Entry, Owner);
		if (!InFlight.Entry.HasAnyRequester())
		{
			InFlight.bCancelled = true;
		}
		return;
	}
	for (int32 Index = Queue.Num() - 1; Index >= 0; --Index)
	{
		if (Queue[Index].Iid == Iid)
		{
			RemoveOwnerFromEntry(Queue[Index], Owner);
			if (!Queue[Index].HasAnyRequester())
			{
				Queue.RemoveAt(Index, 1, EAllowShrinking::No);
			}
			break;
		}
	}
}

void UAcUiAppraisals::CancelAll(UObject* Owner)
{
	if (Owner == nullptr)
	{
		return;
	}
	if (InFlight.Stage != EInFlightStage::None)
	{
		RemoveOwnerFromEntry(InFlight.Entry, Owner);
		if (!InFlight.Entry.HasAnyRequester())
		{
			InFlight.bCancelled = true;
		}
	}
	for (int32 Index = Queue.Num() - 1; Index >= 0; --Index)
	{
		RemoveOwnerFromEntry(Queue[Index], Owner);
		if (!Queue[Index].HasAnyRequester())
		{
			Queue.RemoveAt(Index, 1, EAllowShrinking::No);
		}
	}
}

void UAcUiAppraisals::UnbindObject(const UObject* Object)
{
	if (Object == nullptr)
	{
		return;
	}
	OnAppraisalFinished.RemoveAll(Object);
	CancelAll(const_cast<UObject*>(Object));
}

bool UAcUiAppraisals::IsRetailAppraisalAckPending() const
{
	return InFlight.Stage == EInFlightStage::AwaitingAck && InFlight.RetailAckSeq != 0u;
}

bool UAcUiAppraisals::GetCached(int64 Iid, FAcUiAppraisalResult& OutResult) const
{
	OutResult = FAcUiAppraisalResult();
	if (!bInWorld || !AcIsValidAppraisalId(Iid))
	{
		return false;
	}
	if (const FCachedEntry* Found = CachedResults.Find(Iid))
	{
		OutResult = Found->Result;
		return true;
	}
	return false;
}

bool UAcUiAppraisals::IsPending(int64 Iid) const
{
	if (!AcIsValidAppraisalId(Iid))
	{
		return false;
	}
	if (InFlight.Stage != EInFlightStage::None && !InFlight.bCancelled && InFlight.Entry.Iid == Iid)
	{
		return true;
	}
	for (const FQueueEntry& Entry : Queue)
	{
		if (Entry.Iid == Iid && Entry.HasAnyRequester())
		{
			return true;
		}
	}
	return false;
}

int32 UAcUiAppraisals::GetQueueCount() const
{
	int32 Count = 0;
	if (InFlight.Stage != EInFlightStage::None && !InFlight.bCancelled && InFlight.Entry.HasAnyRequester())
	{
		++Count;
	}
	for (const FQueueEntry& Entry : Queue)
	{
		if (Entry.HasAnyRequester())
		{
			++Count;
		}
	}
	return Count;
}

bool UAcUiAppraisals::FindIntProperty(const FAcUiAppraisalResult& Result, int32 PropertyId, int32& OutValue)
{
	OutValue = 0;
	if (!Result.bRawPropertiesKnown)
	{
		return false;
	}
	if (const int32* Found = Result.RawIntProperties.Find(PropertyId))
	{
		OutValue = *Found;
		return true;
	}
	return false;
}

bool UAcUiAppraisals::FindInt64Property(const FAcUiAppraisalResult& Result, int32 PropertyId, int64& OutValue)
{
	OutValue = 0;
	if (!Result.bRawPropertiesKnown)
	{
		return false;
	}
	if (const int64* Found = Result.RawInt64Properties.Find(PropertyId))
	{
		OutValue = *Found;
		return true;
	}
	return false;
}

bool UAcUiAppraisals::FindFloatProperty(const FAcUiAppraisalResult& Result, int32 PropertyId, float& OutValue)
{
	OutValue = 0.0f;
	if (!Result.bRawPropertiesKnown)
	{
		return false;
	}
	if (const float* Found = Result.RawFloatProperties.Find(PropertyId))
	{
		OutValue = *Found;
		return true;
	}
	return false;
}

bool UAcUiAppraisals::FindStringProperty(const FAcUiAppraisalResult& Result, int32 PropertyId, FString& OutValue)
{
	OutValue.Reset();
	if (!Result.bRawPropertiesKnown)
	{
		return false;
	}
	if (const FString* Found = Result.RawStringProperties.Find(PropertyId))
	{
		OutValue = *Found;
		return true;
	}
	return false;
}

bool UAcUiAppraisals::FindBoolProperty(const FAcUiAppraisalResult& Result, int32 PropertyId, bool& OutValue)
{
	OutValue = false;
	if (!Result.bRawPropertiesKnown)
	{
		return false;
	}
	if (const bool* Found = Result.RawBoolProperties.Find(PropertyId))
	{
		OutValue = *Found;
		return true;
	}
	return false;
}

void UAcUiAppraisals::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Dt;
	const double Now = FPlatformTime::Seconds();
	const int64 PlayerIid = UiModel && UiModel->GetVitals().bValid
		? UiModel->GetVitals().PlayerIid : static_cast<int64>(Ctx.PlayerGuid);
	FAcTeleportState Teleport{};
	const bool bHaveTeleport = Ctx.Reader && Ctx.Reader->ReadTeleport(Teleport);
	const uint32 NativeTeleportSeq = Ctx.Reader ? Ctx.Reader->GetNativeTeleportSequence() : 0u;
	Step(Now, Ctx.bInWorld, Ctx.BridgeEpoch, PlayerIid, bHaveTeleport,
		bHaveTeleport && Teleport.bActive, Teleport.TeleportSeq, NativeTeleportSeq);
}

void UAcUiAppraisals::Step(double Now, bool bInWorldNow, uint32 BridgeEpoch, int64 PlayerIid, bool bHaveTeleport,
	bool bTeleportActive, uint32 TeleportSeq, uint32 NativeTeleportSeq)
{
	LastStepNow = Now;
	bHasStepNow = true;
	if (!bInWorldNow)
	{
		const bool bWasInWorld = bInWorld;
		bInWorld = false;
		bInPortal = false;
		LastBridgeEpoch = 0;
		LastPlayerIid = 0;
		LastTeleportSeq.Reset();
		LastNativeTeleportSeq = 0;
		PendingPlayerExamineIid = 0;
		PlayerExamineDeadline = 0.0;
		PendingReceivedAppraisals.Reset();
		if (bWasInWorld || !Queue.IsEmpty() || InFlight.Stage != EInFlightStage::None || !CachedResults.IsEmpty())
		{
			FinishPendingAsGone(/*bClearCache=*/true);
		}
		return;
	}

	const bool bWorldIdentityChanged = bInWorld &&
		((BridgeEpoch != 0u && LastBridgeEpoch != 0u && BridgeEpoch != LastBridgeEpoch) ||
		 (PlayerIid != 0 && LastPlayerIid != 0 && PlayerIid != LastPlayerIid));
	if (bWorldIdentityChanged)
	{
		PendingPlayerExamineIid = 0;
		PlayerExamineDeadline = 0.0;
		PendingReceivedAppraisals.Reset();
		FinishPendingAsGone(/*bClearCache=*/true);
	}
	bInWorld = true;
	if (BridgeEpoch != 0u)
	{
		LastBridgeEpoch = BridgeEpoch;
	}
	if (PlayerIid != 0)
	{
		LastPlayerIid = PlayerIid;
	}

	bool bPortalTransition = false;
	if (bTeleportActive)
	{
		bPortalTransition = !bInPortal;
		bInPortal = true;
	}
	else if (bInPortal)
	{
		bInPortal = false;
	}
	if (bHaveTeleport)
	{
		if (LastTeleportSeq.IsSet() && *LastTeleportSeq != TeleportSeq)
		{
			bPortalTransition = true;
		}
		LastTeleportSeq = TeleportSeq;
	}
	if (NativeTeleportSeq != 0u)
	{
		if (LastNativeTeleportSeq != 0u && LastNativeTeleportSeq != NativeTeleportSeq)
		{
			bPortalTransition = true;
		}
		LastNativeTeleportSeq = NativeTeleportSeq;
	}

	if (bPortalTransition)
	{
		PendingPlayerExamineIid = 0;
		PlayerExamineDeadline = 0.0;
		PendingReceivedAppraisals.Reset();
		FinishPendingAsGone(/*bClearCache=*/false);
	}

	for (int32 Index = OrphanModSuppressions.Num() - 1; Index >= 0; --Index)
	{
		if (Now >= OrphanModSuppressions[Index].Deadline)
		{
			OrphanModSuppressions.RemoveAt(Index, 1, EAllowShrinking::No);
		}
	}

	PruneDeadOwners();
	ProcessReceivedAppraisals(Now);

	if (PendingPlayerExamineIid != 0 && Now >= PlayerExamineDeadline)
	{
		PendingPlayerExamineIid = 0;
		PlayerExamineDeadline = 0.0;
	}

	if (!bInPortal)
	{
		AdvanceInFlight(Now);
		TryDispatchNext(Now);
	}
}

void UAcUiAppraisals::PruneDeadOwners()
{
	if (InFlight.Stage != EInFlightStage::None)
	{
		InFlight.Entry.Owners.RemoveAll([](const TWeakObjectPtr<const UObject>& Owner)
		{
			return !Owner.IsValid();
		});
		if (!InFlight.Entry.HasAnyRequester())
		{
			InFlight.bCancelled = true;
		}
	}
	for (int32 Index = Queue.Num() - 1; Index >= 0; --Index)
	{
		Queue[Index].Owners.RemoveAll([](const TWeakObjectPtr<const UObject>& Owner)
		{
			return !Owner.IsValid();
		});
		if (!Queue[Index].HasAnyRequester())
		{
			Queue.RemoveAt(Index, 1, EAllowShrinking::No);
		}
	}
}

void UAcUiAppraisals::ProcessReceivedAppraisals(double Now)
{
	if (PendingReceivedAppraisals.IsEmpty())
	{
		return;
	}
	TArray<FAcUiAppraisal> Batch = MoveTemp(PendingReceivedAppraisals);
	PendingReceivedAppraisals.Reset();

	for (const FAcUiAppraisal& Appraisal : Batch)
	{
		if (Appraisal.Iid <= 0)
		{
			continue;
		}
		if (Appraisal.Iid == PendingPlayerExamineIid)
		{
			PendingPlayerExamineIid = 0;
			PlayerExamineDeadline = 0.0;
		}

		const FAcUiAppraisalResult Result = BuildResult(Appraisal);
		StoreCached(Result);

		bool bShouldBroadcast = false;
		if (InFlight.Stage != EInFlightStage::None && InFlight.Entry.Iid == Appraisal.Iid)
		{
			bShouldBroadcast = !InFlight.bCancelled && InFlight.Entry.HasAnyRequester();
			if (InFlight.bModReplyConsumed)
			{
				InFlight = FInFlightRequest();
			}
			else if (IsInFlightConfirmedDispatched())
			{
				// An overlapping non-mod reply (such as a player examine) satisfied the mod, while the mod's own
				// already-dispatched wire reply is still outstanding: suppress that one trailing reply.
				OrphanModSuppressions.Add(FOrphanModSuppression{Appraisal.Iid, Now + AnswerTimeoutSeconds});
				InFlight = FInFlightRequest();
			}
			else
			{
				// Still AwaitingAck / AwaitingSend: satisfy the mod now, but keep tracking dispatch silently so a
				// subsequent SENT ack/dispatch suppresses its own wire reply while a DEFERRED ack drops cleanly.
				InFlight.bCancelled = true;
			}
		}
		for (int32 Index = Queue.Num() - 1; Index >= 0; --Index)
		{
			if (Queue[Index].Iid == Appraisal.Iid)
			{
				bShouldBroadcast |= Queue[Index].HasAnyRequester();
				Queue.RemoveAt(Index, 1, EAllowShrinking::No);
			}
		}
		if (bShouldBroadcast)
		{
			BroadcastResult(Result);
		}
	}
}

void UAcUiAppraisals::AdvanceInFlight(double Now)
{
	if (InFlight.Stage == EInFlightStage::None)
	{
		return;
	}
	const int64 Iid = InFlight.Entry.Iid;
	const uint32 ObjectId = static_cast<uint32>(Iid);

	if (!CheckObjectKnown(ObjectId))
	{
		const bool bNotify = !InFlight.bCancelled && InFlight.Entry.HasAnyRequester();
		if (InFlight.bModReplyConsumed)
		{
			InFlight = FInFlightRequest();
		}
		else if (IsInFlightConfirmedDispatched())
		{
			OrphanModSuppressions.Add(FOrphanModSuppression{Iid, Now + AnswerTimeoutSeconds});
			InFlight = FInFlightRequest();
		}
		else
		{
			InFlight.Entry.Owners.Reset();
			InFlight.Entry.bHasUnownedRequester = false;
			InFlight.bCancelled = true;
		}
		if (bNotify)
		{
			FAcUiAppraisalResult Gone;
			Gone.Iid = Iid;
			Gone.Status = EAcUiAppraisalStatus::Gone;
			BroadcastResult(Gone);
		}
		if (InFlight.Stage == EInFlightStage::None || InFlight.Entry.Iid != Iid)
		{
			return;
		}
	}

	if (InFlight.Stage == EInFlightStage::AwaitingSend)
	{
		double SentAt = 0.0;
		EAcNativeAppraisalDispatch Dispatch = EAcNativeAppraisalDispatch::None;
		if (TestTransport && TestTransport->GetDispatch)
		{
			Dispatch = TestTransport->GetDispatch(ObjectId, InFlight.QueuedPlatformSeconds, SentAt);
		}
		else
		{
			const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
			if (Lobby && Lobby->IsNativeBackend())
			{
				Dispatch = Lobby->GetNativeAppraisalDispatch(ObjectId, InFlight.QueuedPlatformSeconds, SentAt);
			}
		}
		if (Dispatch == EAcNativeAppraisalDispatch::Sent)
		{
			if (InFlight.bCancelled || !InFlight.Entry.HasAnyRequester())
			{
				if (!InFlight.bModReplyConsumed)
				{
					OrphanModSuppressions.Add(FOrphanModSuppression{Iid, Now + AnswerTimeoutSeconds});
				}
				InFlight = FInFlightRequest();
				return;
			}
			InFlight.Stage = EInFlightStage::AwaitingAnswer;
			InFlight.Deadline = Now + AnswerTimeoutSeconds;
			return;
		}
		if (Dispatch == EAcNativeAppraisalDispatch::None || Now >= InFlight.Deadline)
		{
			const bool bNotify = !InFlight.bCancelled && InFlight.Entry.HasAnyRequester();
			InFlight = FInFlightRequest();
			if (bNotify)
			{
				FAcUiAppraisalResult TimedOut;
				TimedOut.Iid = Iid;
				TimedOut.Status = EAcUiAppraisalStatus::TimedOut;
				BroadcastResult(TimedOut);
			}
		}
		return;
	}

	if (InFlight.Stage == EInFlightStage::AwaitingAck)
	{
		FAcBridgeInputWriter* Writer = Subsystem ? Subsystem->GetInputWriter() : nullptr;
		FAcAppraisalAckState Ack;
		if (Writer && InFlight.RetailAckSeq != 0u && Writer->ReadAppraisalAck(Ack) &&
			Ack.RequestSeq == InFlight.RetailAckSeq)
		{
			InFlight.RetailAckSeq = 0u;
			if (Ack.Result == AC_APPRAISAL_ACK_SENT)
			{
				if (InFlight.bCancelled || !InFlight.Entry.HasAnyRequester())
				{
					if (!InFlight.bModReplyConsumed)
					{
						OrphanModSuppressions.Add(FOrphanModSuppression{Iid, Now + AnswerTimeoutSeconds});
					}
					InFlight = FInFlightRequest();
					return;
				}
				InFlight.Stage = EInFlightStage::AwaitingAnswer;
				InFlight.Deadline = Now + AnswerTimeoutSeconds;
				return;
			}
			if (Ack.Result == AC_APPRAISAL_ACK_DEFERRED)
			{
				FQueueEntry RetryEntry = MoveTemp(InFlight.Entry);
				const bool bKeep = !InFlight.bCancelled && RetryEntry.HasAnyRequester();
				InFlight = FInFlightRequest();
				if (bKeep)
				{
					Queue.Insert(MoveTemp(RetryEntry), 0);
				}
				NextAllowedSendSeconds = FMath::Max(NextAllowedSendSeconds, Now + DeferredRetrySeconds);
				return;
			}
			const bool bNotify = !InFlight.bCancelled && InFlight.Entry.HasAnyRequester();
			InFlight = FInFlightRequest();
			if (bNotify)
			{
				FAcUiAppraisalResult Ended;
				Ended.Iid = Iid;
				Ended.Status = Ack.Result == AC_APPRAISAL_ACK_NOT_IN_WORLD
					? EAcUiAppraisalStatus::Gone : EAcUiAppraisalStatus::Failed;
				BroadcastResult(Ended);
			}
			return;
		}
		if (Now >= InFlight.Deadline)
		{
			const bool bNotify = !InFlight.bCancelled && InFlight.Entry.HasAnyRequester();
			InFlight = FInFlightRequest();
			if (bNotify)
			{
				FAcUiAppraisalResult TimedOut;
				TimedOut.Iid = Iid;
				TimedOut.Status = EAcUiAppraisalStatus::TimedOut;
				BroadcastResult(TimedOut);
			}
		}
		return;
	}

	if (Now >= InFlight.Deadline)
	{
		const bool bNotify = !InFlight.bCancelled && InFlight.Entry.HasAnyRequester();
		InFlight = FInFlightRequest();
		if (bNotify)
		{
			FAcUiAppraisalResult TimedOut;
			TimedOut.Iid = Iid;
			TimedOut.Status = EAcUiAppraisalStatus::TimedOut;
			BroadcastResult(TimedOut);
		}
	}
}

void UAcUiAppraisals::TryDispatchNext(double Now)
{
	while (InFlight.Stage == EInFlightStage::None && !Queue.IsEmpty())
	{
		if (!bInWorld || bInPortal || PendingPlayerExamineIid != 0)
		{
			return;
		}

		const int64 FrontIid = Queue[0].Iid;
		if (!CheckObjectKnown(static_cast<uint32>(FrontIid)))
		{
			FQueueEntry Entry = MoveTemp(Queue[0]);
			Queue.RemoveAt(0, 1, EAllowShrinking::No);
			if (Entry.HasAnyRequester())
			{
				FAcUiAppraisalResult Gone;
				Gone.Iid = Entry.Iid;
				Gone.Status = EAcUiAppraisalStatus::Gone;
				BroadcastResult(Gone);
			}
			continue;
		}

		if (Now < NextAllowedSendSeconds)
		{
			return;
		}

		const uint32 ObjectId = static_cast<uint32>(FrontIid);
		if (TestTransport && TestTransport->SendModAppraise)
		{
			const EAcNativeGameplayResult Result = TestTransport->SendModAppraise(ObjectId);
			if (Result == EAcNativeGameplayResult::Queued)
			{
				InFlight = FInFlightRequest();
				InFlight.Entry = MoveTemp(Queue[0]);
				Queue.RemoveAt(0, 1, EAllowShrinking::No);
				InFlight.QueuedPlatformSeconds = Now;
				if (HasServerAppraisalSpacing())
				{
					InFlight.Stage = EInFlightStage::AwaitingSend;
					InFlight.Deadline = Now + PacerWaitTimeoutSeconds;
				}
				else
				{
					InFlight.Stage = EInFlightStage::AwaitingAnswer;
					InFlight.Deadline = Now + AnswerTimeoutSeconds;
				}
				NextAllowedSendSeconds = Now + MinSpacingSeconds;
			}
			else if (Result == EAcNativeGameplayResult::Busy)
			{
				NextAllowedSendSeconds = Now + DeferredRetrySeconds;
			}
			else
			{
				FQueueEntry Entry = MoveTemp(Queue[0]);
				Queue.RemoveAt(0, 1, EAllowShrinking::No);
				if (Entry.HasAnyRequester())
				{
					FAcUiAppraisalResult Gone;
					Gone.Iid = Entry.Iid;
					Gone.Status = EAcUiAppraisalStatus::Gone;
					BroadcastResult(Gone);
				}
				continue;
			}
			return;
		}

		UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
		if (Lobby && Lobby->IsNativeBackend())
		{
			const double QueuedAt = FPlatformTime::Seconds();
			const EAcNativeGameplayResult Result = Lobby->RequestNativeModAppraise(ObjectId);
			if (Result == EAcNativeGameplayResult::Queued)
			{
				InFlight = FInFlightRequest();
				InFlight.Entry = MoveTemp(Queue[0]);
				Queue.RemoveAt(0, 1, EAllowShrinking::No);
				InFlight.QueuedPlatformSeconds = QueuedAt;
				if (Lobby->HasNativeAppraisalSpacing())
				{
					InFlight.Stage = EInFlightStage::AwaitingSend;
					InFlight.Deadline = Now + PacerWaitTimeoutSeconds;
				}
				else
				{
					InFlight.Stage = EInFlightStage::AwaitingAnswer;
					InFlight.Deadline = Now + AnswerTimeoutSeconds;
				}
				NextAllowedSendSeconds = Now + MinSpacingSeconds;
			}
			else if (Result == EAcNativeGameplayResult::Busy)
			{
				NextAllowedSendSeconds = Now + DeferredRetrySeconds;
			}
			else
			{
				FQueueEntry Entry = MoveTemp(Queue[0]);
				Queue.RemoveAt(0, 1, EAllowShrinking::No);
				if (Entry.HasAnyRequester())
				{
					FAcUiAppraisalResult Gone;
					Gone.Iid = Entry.Iid;
					Gone.Status = EAcUiAppraisalStatus::Gone;
					BroadcastResult(Gone);
				}
				continue;
			}
			return;
		}

		const UAcInventoryDomain* InventoryDomain = Subsystem ? Subsystem->GetInventoryDomain() : nullptr;
		if (InventoryDomain && InventoryDomain->IsRetailAppraisalAckPending())
		{
			return;
		}
		FAcBridgeInputWriter* Writer = Subsystem ? Subsystem->GetInputWriter() : nullptr;
		if (!Writer)
		{
			return;
		}
		const uint32 Seq = Writer->RequestAppraisal(ObjectId);
		if (Seq != 0u)
		{
			InFlight = FInFlightRequest();
			InFlight.Entry = MoveTemp(Queue[0]);
			Queue.RemoveAt(0, 1, EAllowShrinking::No);
			InFlight.Stage = EInFlightStage::AwaitingAck;
			InFlight.RetailAckSeq = Seq;
			InFlight.Deadline = Now + AckTimeoutSeconds;
			NextAllowedSendSeconds = Now + MinSpacingSeconds;
		}
		return;
	}
}

void UAcUiAppraisals::FinishPendingAsGone(bool bClearCache)
{
	TArray<int64> NotifyIids;
	if (InFlight.Stage != EInFlightStage::None)
	{
		if (!InFlight.bCancelled && InFlight.Entry.HasAnyRequester())
		{
			NotifyIids.Add(InFlight.Entry.Iid);
		}
		if (bClearCache || InFlight.bModReplyConsumed)
		{
			InFlight = FInFlightRequest();
		}
		else if (IsInFlightConfirmedDispatched())
		{
			const double Now = bHasStepNow ? LastStepNow : FPlatformTime::Seconds();
			OrphanModSuppressions.Add(FOrphanModSuppression{InFlight.Entry.Iid, Now + AnswerTimeoutSeconds});
			InFlight = FInFlightRequest();
		}
		else
		{
			InFlight.Entry.Owners.Reset();
			InFlight.Entry.bHasUnownedRequester = false;
			InFlight.bCancelled = true;
		}
	}
	for (const FQueueEntry& Entry : Queue)
	{
		if (Entry.HasAnyRequester())
		{
			NotifyIids.Add(Entry.Iid);
		}
	}
	Queue.Reset();
	if (bClearCache)
	{
		OrphanModSuppressions.Reset();
		CachedResults.Reset();
		CacheSequence = 0;
	}
	for (const int64 Iid : NotifyIids)
	{
		FAcUiAppraisalResult Gone;
		Gone.Iid = Iid;
		Gone.Status = EAcUiAppraisalStatus::Gone;
		BroadcastResult(Gone);
	}
}

void UAcUiAppraisals::StoreCached(const FAcUiAppraisalResult& Result)
{
	if (!AcIsValidAppraisalId(Result.Iid))
	{
		return;
	}
	if (!CachedResults.Contains(Result.Iid) && CachedResults.Num() >= MaxCachedResults)
	{
		int64 OldestKey = 0;
		uint64 OldestOrder = MAX_uint64;
		for (const TPair<int64, FCachedEntry>& Pair : CachedResults)
		{
			if (Pair.Value.Order < OldestOrder)
			{
				OldestOrder = Pair.Value.Order;
				OldestKey = Pair.Key;
			}
		}
		if (OldestKey != 0)
		{
			CachedResults.Remove(OldestKey);
		}
	}
	FCachedEntry& Slot = CachedResults.FindOrAdd(Result.Iid);
	Slot.Result = Result;
	Slot.Order = ++CacheSequence;
}

void UAcUiAppraisals::BroadcastResult(const FAcUiAppraisalResult& Result)
{
	OnAppraisalFinished.Broadcast(Result);
}

bool UAcUiAppraisals::CheckObjectKnown(uint32 ObjectId) const
{
	if (ObjectId == 0u)
	{
		return false;
	}
	if (TestTransport && TestTransport->IsObjectKnown)
	{
		return TestTransport->IsObjectKnown(ObjectId);
	}
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (Lobby && Lobby->IsNativeBackend())
	{
		if (Lobby->IsNativeObjectKnown(ObjectId))
		{
			return true;
		}
		FAcUiInventoryItem OwnedItem;
		return Inventory && Inventory->IsValid() && Inventory->FindItem(static_cast<int64>(ObjectId), OwnedItem);
	}
	return IsObjectKnownInRetailState(ObjectId, Subsystem ? Subsystem->GetLastInWorldFrame() : nullptr);
}

bool UAcUiAppraisals::IsObjectKnownInRetailState(uint32 ObjectId, const AcBridgeFrame* Frame) const
{
	if (ObjectId == 0u)
	{
		return false;
	}
	const int64 Iid = static_cast<int64>(ObjectId);
	if (Frame)
	{
		if (Frame->header.player_object_id == ObjectId)
		{
			return true;
		}
		const uint32 Count = FMath::Min<uint32>(Frame->header.object_count, AC_BRIDGE_MAX_OBJECTS);
		for (uint32 Index = 0u; Index < Count; ++Index)
		{
			if (Frame->objects[Index].object_id == ObjectId)
			{
				return true;
			}
		}
	}
	if (UiModel)
	{
		const FAcUiSelection& Sel = UiModel->GetSelection();
		if (Sel.bValid && Sel.bHasTarget && Sel.SelectedIid == Iid)
		{
			return true;
		}
		const FAcUiRadarState& Radar = UiModel->GetRadar();
		if (Radar.bValid)
		{
			for (const FAcUiRadarContact& Contact : Radar.Contacts)
			{
				if (Contact.ObjectIid == Iid)
				{
					return true;
				}
			}
		}
		const FAcNameplateRoster& Nameplates = UiModel->GetNameplates();
		if (Nameplates.bValid)
		{
			for (const FAcNameplate& Entry : Nameplates.Entries)
			{
				if (Entry.ObjectIid == ObjectId)
				{
					return true;
				}
			}
		}
	}
	if (Inventory && Inventory->IsValid())
	{
		FAcUiInventoryItem OwnedItem;
		if (Inventory->FindItem(Iid, OwnedItem))
		{
			return true;
		}
		const FAcUiExternalContainer Ext = Inventory->GetExternalContainer();
		if (Ext.bValid && Ext.bActive && (Ext.RootIid == Iid || Inventory->IsOpenExternalItem(Iid)))
		{
			return true;
		}
		const FAcUiVendor Vendor = Inventory->GetVendor();
		FAcUiVendorItem VendorItem;
		if (Vendor.bValid && Vendor.bActive && (Vendor.VendorIid == Iid || Inventory->FindVendorGoods(Iid, VendorItem)))
		{
			return true;
		}
		const FAcUiTrade& Trade = Inventory->GetTrade();
		if (Trade.bOpen && (Trade.PartnerIid == Iid || Inventory->IsTradeItem(Iid)))
		{
			return true;
		}
	}
	// Avoid false Gone when the world snapshot is absent/truncated or any active inventory/container/vendor/trade view
	// is still incomplete or overflowed.
	if (!Frame || Frame->header.object_count >= AC_BRIDGE_MAX_OBJECTS)
	{
		return true;
	}
	if (Inventory)
	{
		if (!Inventory->IsValid() || !Inventory->IsComplete())
		{
			return true;
		}
		const FAcUiExternalContainer Ext = Inventory->GetExternalContainer();
		if ((Ext.bActive || Ext.bOpening) && (!Ext.bValid || !Ext.bComplete))
		{
			return true;
		}
		const FAcUiVendor Vendor = Inventory->GetVendor();
		if (Vendor.bActive && (!Vendor.bValid || !Vendor.bComplete))
		{
			return true;
		}
		const FAcUiTrade& Trade = Inventory->GetTrade();
		if (Trade.bOpen && Trade.bOverflow)
		{
			return true;
		}
	}
	return false;
}

bool UAcUiAppraisals::HasServerAppraisalSpacing() const
{
	if (TestTransport && TestTransport->HasSpacing)
	{
		return TestTransport->HasSpacing();
	}
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	return Lobby && Lobby->IsNativeBackend() && Lobby->HasNativeAppraisalSpacing();
}
