#include "AcUiInventory.h"

#include "AcBridgeInput.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcInventoryDomain.h"
#include "AcInventoryHelpers.h"
#include "AcLobbyDomain.h"
#include "AcUiInventoryModel.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

static bool AcIsValidInventoryObjectId(int64 Iid)
{
	return Iid > 0 && Iid <= 0xFFFFFFFFll;
}

static bool AcIsSameOpenContainer(const FAcUiOpenContainer& Left, const FAcUiOpenContainer& Right)
{
	return FAcUiOpenContainer::StaticStruct()->CompareScriptStruct(&Left, &Right, PPF_None);
}

static bool AcIsSameContainerItems(const TArray<FAcUiContainerItem>& Left, const TArray<FAcUiContainerItem>& Right)
{
	if (Left.Num() != Right.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < Left.Num(); ++Index)
	{
		if (!FAcUiContainerItem::StaticStruct()->CompareScriptStruct(&Left[Index], &Right[Index], PPF_None))
		{
			return false;
		}
	}
	return true;
}

static int32 AcToModContainerCapacity(int64 RawCapacity)
{
	if (RawCapacity >= static_cast<int64>(MAX_uint32))
	{
		return -1;
	}
	return static_cast<int32>(FMath::Clamp<int64>(RawCapacity, 0, MAX_int32));
}

static EAcUiContainerCloseReason AcContainerCloseReasonFromWire(int32 WireReason)
{
	switch (WireReason)
	{
	case AC_EXTERNAL_CLOSE_USER: return EAcUiContainerCloseReason::Closed;
	case AC_EXTERNAL_CLOSE_RANGE: return EAcUiContainerCloseReason::OutOfRange;
	case AC_EXTERNAL_CLOSE_SERVER: return EAcUiContainerCloseReason::Server;
	case AC_EXTERNAL_CLOSE_PLAYER_EPOCH: return EAcUiContainerCloseReason::LeftWorld;
	default: return EAcUiContainerCloseReason::Closed;
	}
}

static bool AcIsTerminalInventoryResultState(int32 State)
{
	return State == AC_INVENTORY_OPERATION_SUCCEEDED ||
		State == AC_INVENTORY_OPERATION_FAILED ||
		State == AC_INVENTORY_OPERATION_CANCELLED ||
		State == AC_INVENTORY_OPERATION_TIMED_OUT ||
		State == AC_INVENTORY_OPERATION_INDETERMINATE;
}

void UAcUiInventory::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	UAcInventoryDomain* Domain = Owner.GetInventoryDomain();
	Bind(Domain, Domain ? Domain->GetModel() : Owner.GetInventoryModel());
	if (UAcBridgeInput* Input = Owner.GetInputSource())
	{
		Input->OnPlayerObjectUseRequested().AddUObject(this, &UAcUiInventory::HandlePlayerObjectUseRequested);
	}
}

void UAcUiInventory::Deinitialize()
{
	if (UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		Input->OnPlayerObjectUseRequested().RemoveAll(this);
	}
	Unbind();
	Queue.Reset();
	InFlight = FInFlightRequest();
	PendingResults.Reset();
	SuppressedInventoryRequestIds.Reset();
	OnContainerOpened.Clear();
	OnContainerContentsChanged.Clear();
	OnContainerClosed.Clear();
	OnActionFinished.Clear();
	TestTransport.Reset();
	bInWorld = false;
	bInPortal = false;
	bHasOpenContainer = false;
	OpenContainerSessionGen = 0;
	CurrentContainer = FAcUiOpenContainer();
	bContainerContentsLoaded = false;
	ContainerContents.Reset();
	LastBridgeEpoch = 0;
	LastPlayerIid = 0;
	LastTeleportSeq.Reset();
	LastNativeTeleportSeq = 0;
	NextAllowedSendSeconds = 0.0;
	PlayerYieldUntilSeconds = 0.0;
	LastStepNow = 0.0;
	bHasStepNow = false;
	Subsystem = nullptr;
}

void UAcUiInventory::Bind(UAcInventoryDomain* InInventoryDomain, UAcUiInventoryModel* InInventoryModel)
{
	Unbind();
	InventoryDomain = InInventoryDomain;
	InventoryModel = InInventoryModel;
	bExternalDirty = true;
	if (InventoryModel)
	{
		InventoryModel->OnExternalContainerChanged.AddUniqueDynamic(this, &UAcUiInventory::HandleExternalContainerChanged);
		InventoryModel->OnOperationResult.AddUniqueDynamic(this, &UAcUiInventory::HandleOperationResult);
	}
}

void UAcUiInventory::Unbind()
{
	if (InventoryModel)
	{
		InventoryModel->OnExternalContainerChanged.RemoveDynamic(this, &UAcUiInventory::HandleExternalContainerChanged);
		InventoryModel->OnOperationResult.RemoveDynamic(this, &UAcUiInventory::HandleOperationResult);
	}
	InventoryDomain = nullptr;
	InventoryModel = nullptr;
}

void UAcUiInventory::OnBridgeLost()
{
	bInWorld = false;
	bInPortal = false;
	LastBridgeEpoch = 0;
	LastPlayerIid = 0;
	LastTeleportSeq.Reset();
	LastNativeTeleportSeq = 0;
	PlayerYieldUntilSeconds = 0.0;
	PendingResults.Reset();
	SuppressedInventoryRequestIds.Reset();
	RefreshExternalContainer(/*bInWorldNow=*/false);
	FinishAllPending(EAcUiItemActionStatus::Gone, TEXT("Left the world."));
}

void UAcUiInventory::HandleExternalContainerChanged()
{
	bExternalDirty = true;
}

void UAcUiInventory::HandleOperationResult(const FAcUiInventoryOperationResult& Result)
{
	if (Result.RequestId <= 0 || !AcIsTerminalInventoryResultState(Result.State))
	{
		return;
	}
	if (SuppressedInventoryRequestIds.Remove(Result.RequestId) > 0)
	{
		return;
	}
	if (InFlight.Stage != EInFlightStage::None && InFlight.InventoryRequestId == Result.RequestId)
	{
		PendingResults.Add(Result);
	}
}

void UAcUiInventory::HandlePlayerObjectUseRequested(uint32 ObjectId)
{
	HandlePlayerObjectUseRequestedAt(ObjectId, bHasStepNow ? LastStepNow : FPlatformTime::Seconds());
}

void UAcUiInventory::HandlePlayerObjectUseRequestedAt(uint32 ObjectId, double Now)
{
	if (ObjectId == 0u)
	{
		return;
	}
	PlayerYieldUntilSeconds = FMath::Max(PlayerYieldUntilSeconds, Now + PlayerActionYieldSeconds);
	FString DummyReason;
	if (CheckOpenContainer(static_cast<int64>(ObjectId), DummyReason) == EAcNativeOpenContainerCheck::Ok)
	{
		InterruptContainerRequestsForPlayer(static_cast<int64>(ObjectId), TEXT("The player opened another container."));
	}
}

bool UAcUiInventory::IsLoaded() const
{
	return bInWorld && !bInPortal && InventoryModel != nullptr && InventoryModel->IsValid() && InventoryModel->IsComplete();
}

bool UAcUiInventory::GetOpenContainer(FAcUiOpenContainer& OutContainer) const
{
	if (!IsLoaded() || !bHasOpenContainer)
	{
		OutContainer = FAcUiOpenContainer();
		return false;
	}
	OutContainer = CurrentContainer;
	return true;
}

bool UAcUiInventory::GetContainerContents(TArray<FAcUiContainerItem>& OutItems) const
{
	if (!IsLoaded() || !bHasOpenContainer || !bContainerContentsLoaded)
	{
		OutItems.Reset();
		return false;
	}
	OutItems = ContainerContents;
	return true;
}

bool UAcUiInventory::FindContainerItem(int64 ItemIid, FAcUiContainerItem& OutItem) const
{
	if (!IsLoaded() || !bHasOpenContainer || !bContainerContentsLoaded || !AcIsValidInventoryObjectId(ItemIid))
	{
		OutItem = FAcUiContainerItem();
		return false;
	}
	for (const FAcUiContainerItem& Item : ContainerContents)
	{
		if (Item.Iid == ItemIid)
		{
			OutItem = Item;
			return true;
		}
	}
	OutItem = FAcUiContainerItem();
	return false;
}

bool UAcUiInventory::OpenContainer(int64 ContainerIid, int64& OutRequestId, UObject* Owner)
{
	OutRequestId = 0;
	if (!bInWorld || bInPortal || !AcIsValidInventoryObjectId(ContainerIid) || !CanOpenWorldContainers())
	{
		return false;
	}
	FQueueEntry Entry;
	Entry.Kind = EAcUiItemActionKind::OpenContainer;
	Entry.ItemIid = ContainerIid;
	Entry.Owner = Owner;
	Entry.bHasOwner = Owner != nullptr;
	return EnqueueRequest(MoveTemp(Entry), OutRequestId);
}

bool UAcUiInventory::CloseContainer(int64& OutRequestId, UObject* Owner)
{
	OutRequestId = 0;
	if (!bInWorld || bInPortal || InventoryDomain == nullptr || InventoryModel == nullptr)
	{
		return false;
	}
	FQueueEntry Entry;
	Entry.Kind = EAcUiItemActionKind::CloseContainer;
	Entry.ItemIid = bHasOpenContainer ? CurrentContainer.Iid : 0;
	Entry.Owner = Owner;
	Entry.bHasOwner = Owner != nullptr;
	return EnqueueRequest(MoveTemp(Entry), OutRequestId);
}

bool UAcUiInventory::TakeItem(int64 ItemIid, int64 DestinationPackIid, int32 Quantity, int64& OutRequestId, UObject* Owner)
{
	OutRequestId = 0;
	if (!bInWorld || bInPortal || InventoryDomain == nullptr || InventoryModel == nullptr ||
		!AcIsValidInventoryObjectId(ItemIid) ||
		(DestinationPackIid != 0 && !AcIsValidInventoryObjectId(DestinationPackIid)) ||
		Quantity < 0)
	{
		return false;
	}
	FQueueEntry Entry;
	Entry.Kind = EAcUiItemActionKind::TakeItem;
	Entry.ItemIid = ItemIid;
	Entry.TargetIid = DestinationPackIid;
	Entry.Quantity = Quantity;
	// Remember which container was targeted: the last queued OpenContainer if any, else the currently open one.
	int64 ExpectedContainer = bHasOpenContainer ? CurrentContainer.Iid : 0;
	if (InFlight.Stage != EInFlightStage::None && InFlight.Entry.Kind == EAcUiItemActionKind::OpenContainer)
	{
		ExpectedContainer = InFlight.Entry.ItemIid;
	}
	for (const FQueueEntry& Queued : Queue)
	{
		if (Queued.Kind == EAcUiItemActionKind::OpenContainer)
		{
			ExpectedContainer = Queued.ItemIid;
		}
		else if (Queued.Kind == EAcUiItemActionKind::CloseContainer)
		{
			ExpectedContainer = 0;
		}
	}
	Entry.ExpectedContainerIid = ExpectedContainer;
	Entry.Owner = Owner;
	Entry.bHasOwner = Owner != nullptr;
	return EnqueueRequest(MoveTemp(Entry), OutRequestId);
}

bool UAcUiInventory::EnqueueRequest(FQueueEntry&& Entry, int64& OutRequestId)
{
	PruneDeadOwners();
	const int32 ActiveCount = Queue.Num() + (InFlight.Stage != EInFlightStage::None ? 1 : 0);
	if (ActiveCount >= MaxQueueSize)
	{
		OutRequestId = 0;
		return false;
	}
	Entry.RequestId = NextRequestId++;
	if (NextRequestId <= 0)
	{
		NextRequestId = 1;
	}
	OutRequestId = Entry.RequestId;
	Queue.Add(MoveTemp(Entry));
	return true;
}

void UAcUiInventory::CancelRequest(int64 RequestId, UObject* Owner)
{
	if (RequestId <= 0)
	{
		return;
	}
	CancelEntriesForOwner(Owner, RequestId, /*bBroadcast=*/true);
}

void UAcUiInventory::CancelAll(UObject* Owner)
{
	if (Owner == nullptr)
	{
		return;
	}
	CancelEntriesForOwner(Owner, /*OnlyRequestId=*/0, /*bBroadcast=*/true);
}

void UAcUiInventory::UnbindObject(const UObject* Object)
{
	if (Object == nullptr)
	{
		return;
	}
	OnContainerOpened.RemoveAll(Object);
	OnContainerContentsChanged.RemoveAll(Object);
	OnContainerClosed.RemoveAll(Object);
	OnActionFinished.RemoveAll(Object);
	CancelEntriesForOwner(Object, /*OnlyRequestId=*/0, /*bBroadcast=*/false);
}

int32 UAcUiInventory::GetQueueCount() const
{
	return Queue.Num() + (InFlight.Stage != EInFlightStage::None ? 1 : 0);
}

bool UAcUiInventory::OwnerMatches(const FQueueEntry& Entry, const UObject* Owner)
{
	if (Owner == nullptr)
	{
		return !Entry.bHasOwner;
	}
	return Entry.bHasOwner && Entry.Owner.Get() == Owner;
}

bool UAcUiInventory::IsEntryOwnerDead(const FQueueEntry& Entry)
{
	return Entry.bHasOwner && !Entry.Owner.IsValid();
}

void UAcUiInventory::CancelEntriesForOwner(const UObject* Owner, int64 OnlyRequestId, bool bBroadcast)
{
	TArray<FQueueEntry> Cancelled;
	if (InFlight.Stage != EInFlightStage::None &&
		(OnlyRequestId == 0 || InFlight.Entry.RequestId == OnlyRequestId) &&
		OwnerMatches(InFlight.Entry, Owner))
	{
		if (InFlight.InventoryRequestId > 0)
		{
			SuppressedInventoryRequestIds.AddUnique(InFlight.InventoryRequestId);
		}
		Cancelled.Add(MoveTemp(InFlight.Entry));
		InFlight = FInFlightRequest();
	}
	for (int32 Index = 0; Index < Queue.Num();)
	{
		if ((OnlyRequestId == 0 || Queue[Index].RequestId == OnlyRequestId) &&
			OwnerMatches(Queue[Index], Owner))
		{
			Cancelled.Add(MoveTemp(Queue[Index]));
			Queue.RemoveAt(Index, 1, EAllowShrinking::No);
		}
		else
		{
			++Index;
		}
	}
	if (bBroadcast)
	{
		for (const FQueueEntry& Entry : Cancelled)
		{
			BroadcastActionResult(Entry, EAcUiItemActionStatus::Interrupted, 0, TEXT("Cancelled."));
		}
	}
}

void UAcUiInventory::PruneDeadOwners()
{
	if (InFlight.Stage != EInFlightStage::None && IsEntryOwnerDead(InFlight.Entry))
	{
		if (InFlight.InventoryRequestId > 0)
		{
			SuppressedInventoryRequestIds.AddUnique(InFlight.InventoryRequestId);
		}
		InFlight = FInFlightRequest();
	}
	Queue.RemoveAll([](const FQueueEntry& Entry)
	{
		return IsEntryOwnerDead(Entry);
	});
}

void UAcUiInventory::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Dt;
	FAcTeleportState Teleport{};
	const bool bHaveTeleport = Ctx.Reader && Ctx.Reader->ReadTeleport(Teleport);
	const uint32 NativeTeleportSeq = Ctx.Reader ? Ctx.Reader->GetNativeTeleportSequence() : 0u;
	Step(FPlatformTime::Seconds(), Ctx.bInWorld, Ctx.BridgeEpoch, static_cast<int64>(Ctx.PlayerGuid),
		bHaveTeleport, bHaveTeleport && Teleport.bActive, Teleport.TeleportSeq, NativeTeleportSeq);
}

void UAcUiInventory::Step(double Now, bool bInWorldNow, uint32 BridgeEpoch, int64 PlayerIid, bool bHaveTeleport,
	bool bTeleportActive, uint32 TeleportSeq, uint32 NativeTeleportSeq)
{
	LastStepNow = Now;
	bHasStepNow = true;

	if (!bInWorldNow)
	{
		if (bInWorld)
		{
			OnBridgeLost();
		}
		return;
	}

	const bool bSessionReset = bInWorld &&
		((LastBridgeEpoch != 0u && BridgeEpoch != 0u && BridgeEpoch != LastBridgeEpoch) ||
		 (LastPlayerIid != 0 && PlayerIid != 0 && PlayerIid != LastPlayerIid));
	const bool bTeleportSeqMoved = bHaveTeleport && LastTeleportSeq.IsSet() && TeleportSeq != *LastTeleportSeq;
	const bool bNativeTeleportMoved = bHaveTeleport && LastNativeTeleportSeq != 0u &&
		NativeTeleportSeq != LastNativeTeleportSeq;
	const bool bPortalTransition = bSessionReset || bTeleportActive || bTeleportSeqMoved || bNativeTeleportMoved;

	bInWorld = true;
	bInPortal = bTeleportActive;
	if (BridgeEpoch != 0u)
	{
		LastBridgeEpoch = BridgeEpoch;
	}
	if (PlayerIid != 0)
	{
		LastPlayerIid = PlayerIid;
	}
	if (bHaveTeleport)
	{
		LastTeleportSeq = TeleportSeq;
		LastNativeTeleportSeq = NativeTeleportSeq;
	}

	if (bPortalTransition)
	{
		PendingResults.Reset();
		SuppressedInventoryRequestIds.Reset();
		RefreshExternalContainer(/*bInWorldNow=*/false);
		FinishAllPending(EAcUiItemActionStatus::Gone,
			bSessionReset ? TEXT("Character or world session changed.") : TEXT("Cancelled by portal transition."));
		return;
	}

	if (bExternalDirty)
	{
		bExternalDirty = false;
		RefreshExternalContainer(/*bInWorldNow=*/true);
	}

	PruneDeadOwners();
	ProcessBufferedResults(Now);
	AdvanceInFlight(Now);
	TryDispatchNext(Now);
}

FAcUiOpenContainer UAcUiInventory::BuildOpenContainer(const FAcUiExternalContainer& Ext)
{
	FAcUiOpenContainer Out;
	Out.Iid = Ext.bActive ? Ext.RootIid : Ext.RequestedIid;
	Out.Wcid = Ext.Wcid;
	Out.Name = Ext.Name;
	Out.ItemType = Ext.ItemType;
	Out.bLoading = Ext.bOpening || !Ext.bActive || !Ext.bValid || !Ext.bComplete;
	Out.bHouseStorage = Ext.bHouseStorage;
	Out.bHouseHook = Ext.bHouseHook;
	Out.ItemCapacity = AcToModContainerCapacity(Ext.ItemCapacity);
	Out.ContainerCapacity = AcToModContainerCapacity(Ext.ContainerCapacity);
	if (!Out.bLoading)
	{
		Out.DirectCount = FMath::Max(0, Ext.DirectCount);
		Out.TotalCount = FMath::Max(0, Ext.DirectCount + Ext.RecursiveCount);
	}
	return Out;
}

TArray<FAcUiContainerItem> UAcUiInventory::BuildContainerContents(const UAcUiInventoryModel& Model)
{
	TArray<FAcUiContainerItem> Out;
	const TArray<FAcUiInventoryItem> Source = Model.GetExternalItems();
	Out.Reserve(Source.Num());
	for (const FAcUiInventoryItem& Src : Source)
	{
		FAcUiContainerItem& Dst = Out.AddDefaulted_GetRef();
		Dst.Iid = Src.Iid;
		Dst.Wcid = Src.Wcid;
		Dst.Name = Src.Name;
		Dst.ItemType = Src.ItemType;
		Dst.ParentIid = Src.ParentIid;
		Dst.bContainer = Src.bContainerSlot;
		Dst.Ordinal = Src.Ordinal;
		Dst.Depth = Src.Depth;
		Dst.StackSize = FMath::Max(1, Src.StackSize);
		Dst.MaxStackSize = FMath::Max(1, Src.MaxStackSize);
		Dst.Uses = Src.Structure;
		Dst.MaxUses = Src.MaxStructure;
		Dst.ItemCapacity = Src.bContainerSlot ? Src.ItemCapacity : 0;
		Dst.ContainerCapacity = Src.bContainerSlot ? Src.ContainerCapacity : 0;
	}
	return Out;
}

void UAcUiInventory::RefreshExternalContainer(bool bInWorldNow)
{
	if (!bInWorldNow || InventoryModel == nullptr)
	{
		if (bHasOpenContainer)
		{
			const int64 ClosedIid = CurrentContainer.Iid;
			bHasOpenContainer = false;
			OpenContainerSessionGen = 0;
			CurrentContainer = FAcUiOpenContainer();
			bContainerContentsLoaded = false;
			ContainerContents.Reset();
			OnContainerClosed.Broadcast({ClosedIid, EAcUiContainerCloseReason::LeftWorld});
		}
		return;
	}

	const FAcUiExternalContainer Ext = InventoryModel->GetExternalContainer();
	const bool bExtPresent = (Ext.bOpening && Ext.RequestedIid > 0) || (Ext.bActive && Ext.RootIid > 0);
	if (!bExtPresent)
	{
		if (bHasOpenContainer)
		{
			const int64 ClosedIid = CurrentContainer.Iid;
			const EAcUiContainerCloseReason Reason = AcContainerCloseReasonFromWire(Ext.CloseReason);
			bHasOpenContainer = false;
			OpenContainerSessionGen = 0;
			CurrentContainer = FAcUiOpenContainer();
			bContainerContentsLoaded = false;
			ContainerContents.Reset();
			OnContainerClosed.Broadcast({ClosedIid, Reason});
		}
		return;
	}

	const FAcUiOpenContainer NextContainer = BuildOpenContainer(Ext);
	const bool bNextLoaded = !NextContainer.bLoading;
	TArray<FAcUiContainerItem> NextContents = bNextLoaded ? BuildContainerContents(*InventoryModel) : TArray<FAcUiContainerItem>();

	// Detect player opening a different container than what the mod requested.
	const bool bModRequestedThis =
		InFlight.Stage != EInFlightStage::None &&
		InFlight.Entry.Kind == EAcUiItemActionKind::OpenContainer &&
		InFlight.Entry.ItemIid == NextContainer.Iid;
	const bool bNewSession = !bHasOpenContainer ||
		Ext.SessionGeneration != OpenContainerSessionGen ||
		NextContainer.Iid != CurrentContainer.Iid;

	if (bNewSession)
	{
		const bool bWasOpen = bHasOpenContainer;
		const int64 OldIid = CurrentContainer.Iid;
		bHasOpenContainer = true;
		OpenContainerSessionGen = Ext.SessionGeneration;
		CurrentContainer = NextContainer;
		bContainerContentsLoaded = bNextLoaded;
		ContainerContents = MoveTemp(NextContents);
		if (bModRequestedThis)
		{
			InFlight.bTargetContainerSeen = true;
		}
		if (bWasOpen)
		{
			OnContainerClosed.Broadcast({OldIid, EAcUiContainerCloseReason::Replaced});
		}
		if (!bModRequestedThis)
		{
			InterruptContainerRequestsForPlayer(NextContainer.Iid, TEXT("The player opened another container."));
		}
		OnContainerOpened.Broadcast(CurrentContainer);
		return;
	}

	const bool bLoadedTransition = bNextLoaded && !bContainerContentsLoaded;
	const bool bLoadedChanged = bNextLoaded && bContainerContentsLoaded &&
		(!AcIsSameOpenContainer(NextContainer, CurrentContainer) ||
		 !AcIsSameContainerItems(NextContents, ContainerContents));
	CurrentContainer = NextContainer;
	bContainerContentsLoaded = bNextLoaded;
	ContainerContents = MoveTemp(NextContents);
	if (bLoadedTransition || bLoadedChanged)
	{
		OnContainerContentsChanged.Broadcast(CurrentContainer);
	}
}

void UAcUiInventory::InterruptContainerRequestsForPlayer(int64 PlayerObjectId, const FString& Reason)
{
	TArray<FQueueEntry> Interrupted;
	if (InFlight.Stage != EInFlightStage::None)
	{
		const bool bOpenOther = InFlight.Entry.Kind == EAcUiItemActionKind::OpenContainer &&
			InFlight.Entry.ItemIid != PlayerObjectId;
		const bool bTakeOther = InFlight.Entry.Kind == EAcUiItemActionKind::TakeItem &&
			InFlight.bHadOpenContainerAtDispatch &&
			(InFlight.DispatchContainerIid != PlayerObjectId ||
			 (bHasOpenContainer && CurrentContainer.Iid == PlayerObjectId &&
			  OpenContainerSessionGen != InFlight.DispatchSessionGen));
		if (bOpenOther || bTakeOther)
		{
			if (InFlight.InventoryRequestId > 0)
			{
				SuppressedInventoryRequestIds.AddUnique(InFlight.InventoryRequestId);
			}
			Interrupted.Add(MoveTemp(InFlight.Entry));
			InFlight = FInFlightRequest();
		}
	}
	for (int32 Index = 0; Index < Queue.Num();)
	{
		const FQueueEntry& Entry = Queue[Index];
		const bool bOpenOther = Entry.Kind == EAcUiItemActionKind::OpenContainer && Entry.ItemIid != PlayerObjectId;
		const bool bTakeOther = Entry.Kind == EAcUiItemActionKind::TakeItem &&
			Entry.ExpectedContainerIid != 0 && Entry.ExpectedContainerIid != PlayerObjectId;
		if (bOpenOther || bTakeOther)
		{
			Interrupted.Add(MoveTemp(Queue[Index]));
			Queue.RemoveAt(Index, 1, EAllowShrinking::No);
		}
		else
		{
			++Index;
		}
	}
	for (const FQueueEntry& Entry : Interrupted)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Interrupted, 0, Reason);
	}
}

void UAcUiInventory::ProcessBufferedResults(double Now)
{
	if (PendingResults.IsEmpty())
	{
		return;
	}
	TArray<FAcUiInventoryOperationResult> Results = MoveTemp(PendingResults);
	PendingResults.Reset();
	for (const FAcUiInventoryOperationResult& Result : Results)
	{
		if (InFlight.Stage != EInFlightStage::AwaitingOperationResult ||
			InFlight.InventoryRequestId != Result.RequestId)
		{
			continue;
		}
		InFlight.InventoryRequestId = 0;
		const auto ResolveReason = [this, &Result]() -> FString
		{
			if (!Result.Reason.IsEmpty())
			{
				return Result.Reason;
			}
			if (InventoryModel != nullptr)
			{
				const FText Detailed = AcInventoryHelpers::InventoryResultRefusalText(*InventoryModel, Result);
				if (!Detailed.IsEmpty())
				{
					return Detailed.ToString();
				}
			}
			return AcInventoryHelpers::InventoryRefusalText(Result.Action, Result.Error).ToString();
		};
		if (Result.State == AC_INVENTORY_OPERATION_TIMED_OUT)
		{
			FinishInFlight(EAcUiItemActionStatus::TimedOut, Result.NativeError, ResolveReason());
			continue;
		}
		if (Result.State == AC_INVENTORY_OPERATION_CANCELLED)
		{
			FinishInFlight(EAcUiItemActionStatus::Interrupted, Result.NativeError, ResolveReason());
			continue;
		}
		if (Result.State == AC_INVENTORY_OPERATION_INDETERMINATE)
		{
			FAcUiInventoryItem Owned;
			if (InFlight.Entry.Kind == EAcUiItemActionKind::TakeItem && InventoryModel &&
				InventoryModel->FindItem(InFlight.Entry.ItemIid, Owned))
			{
				FinishInFlight(EAcUiItemActionStatus::Done);
			}
			else if (InFlight.Entry.Kind == EAcUiItemActionKind::CloseContainer && !bHasOpenContainer)
			{
				FinishInFlight(EAcUiItemActionStatus::Done);
			}
			else
			{
				FinishInFlight(EAcUiItemActionStatus::TimedOut, Result.NativeError, ResolveReason());
			}
			continue;
		}
		if (Result.State == AC_INVENTORY_OPERATION_FAILED)
		{
			FAcUiInventoryItem StillExternal;
			const bool bTakeVanished = InFlight.Entry.Kind == EAcUiItemActionKind::TakeItem &&
				Result.NativeError == 0 &&
				(!bHasOpenContainer || !InventoryModel || !InventoryModel->FindExternalItem(InFlight.Entry.ItemIid, StillExternal));
			const bool bSourceGone = Result.Error == AC_INVENTORY_ERROR_SOURCE_NOT_FOUND || bTakeVanished;
			FinishInFlight(bSourceGone ? EAcUiItemActionStatus::Gone : EAcUiItemActionStatus::Refused,
				Result.NativeError, ResolveReason());
			continue;
		}

		// SUCCEEDED
		if (InFlight.Entry.Kind == EAcUiItemActionKind::OpenContainer)
		{
			const bool bSameAsDispatchContainer = bHasOpenContainer && InFlight.bHadOpenContainerAtDispatch &&
				CurrentContainer.Iid == InFlight.DispatchContainerIid &&
				OpenContainerSessionGen == InFlight.DispatchSessionGen;
			if (bHasOpenContainer && CurrentContainer.Iid == InFlight.Entry.ItemIid && bContainerContentsLoaded)
			{
				FinishInFlight(EAcUiItemActionStatus::Done);
			}
			else if (bHasOpenContainer && CurrentContainer.Iid == InFlight.Entry.ItemIid)
			{
				// UseDone arrived before ViewContents or item descriptions finished arriving.
				InFlight.bTargetContainerSeen = true;
				InFlight.Stage = EInFlightStage::AwaitingContainerLoad;
				InFlight.Deadline = Now + ActionTimeoutSeconds;
			}
			else if (bHasOpenContainer && CurrentContainer.Iid != InFlight.Entry.ItemIid && !bSameAsDispatchContainer)
			{
				FinishInFlight(EAcUiItemActionStatus::Interrupted, 0, TEXT("The player opened another container."));
			}
			else if (bSameAsDispatchContainer)
			{
				// UseDone arrived while the previously open container is still cached; wait for the switchover.
				InFlight.Stage = EInFlightStage::AwaitingContainerLoad;
				InFlight.Deadline = Now + ActionTimeoutSeconds;
			}
			else
			{
				// UseDone succeeded without opening any container (e.g. locked or non-openable).
				FString CheckReason;
				const EAcNativeOpenContainerCheck Check = CheckOpenContainer(InFlight.Entry.ItemIid, CheckReason);
				if (Check == EAcNativeOpenContainerCheck::Gone)
				{
					FinishInFlight(EAcUiItemActionStatus::Gone, 0,
						CheckReason.IsEmpty() ? TEXT("That container is no longer nearby.") : CheckReason);
				}
				else
				{
					FinishInFlight(EAcUiItemActionStatus::Refused, 0,
						CheckReason.IsEmpty() ? TEXT("That container could not be opened.") : CheckReason);
				}
			}
		}
		else
		{
			FinishInFlight(EAcUiItemActionStatus::Done);
		}
	}
}

void UAcUiInventory::AdvanceInFlight(double Now)
{
	if (InFlight.Stage == EInFlightStage::None)
	{
		return;
	}
	if (InFlight.Entry.Kind == EAcUiItemActionKind::OpenContainer)
	{
		const bool bSameAsDispatchContainer = bHasOpenContainer && InFlight.bHadOpenContainerAtDispatch &&
			CurrentContainer.Iid == InFlight.DispatchContainerIid &&
			OpenContainerSessionGen == InFlight.DispatchSessionGen;
		if (bHasOpenContainer && CurrentContainer.Iid == InFlight.Entry.ItemIid)
		{
			InFlight.bTargetContainerSeen = true;
			if (bContainerContentsLoaded)
			{
				if (InFlight.InventoryRequestId > 0)
				{
					SuppressedInventoryRequestIds.AddUnique(InFlight.InventoryRequestId);
				}
				FinishInFlight(EAcUiItemActionStatus::Done);
				return;
			}
		}
		else if (bHasOpenContainer && CurrentContainer.Iid != InFlight.Entry.ItemIid && !bSameAsDispatchContainer)
		{
			if (InFlight.InventoryRequestId > 0)
			{
				SuppressedInventoryRequestIds.AddUnique(InFlight.InventoryRequestId);
			}
			FinishInFlight(EAcUiItemActionStatus::Interrupted, 0, TEXT("The player opened another container."));
			return;
		}
		else if (InFlight.Stage == EInFlightStage::AwaitingContainerLoad && !bHasOpenContainer &&
			InFlight.bTargetContainerSeen)
		{
			FinishInFlight(EAcUiItemActionStatus::Gone, 0, TEXT("The container closed before its contents finished loading."));
			return;
		}
	}
	else if (InFlight.Entry.Kind == EAcUiItemActionKind::TakeItem)
	{
		const bool bContainerLost = !bHasOpenContainer;
		const bool bContainerReplaced = bHasOpenContainer && InFlight.bHadOpenContainerAtDispatch &&
			(CurrentContainer.Iid != InFlight.DispatchContainerIid ||
			 OpenContainerSessionGen != InFlight.DispatchSessionGen);
		if (bContainerLost || bContainerReplaced)
		{
			if (InFlight.InventoryRequestId > 0)
			{
				SuppressedInventoryRequestIds.AddUnique(InFlight.InventoryRequestId);
			}
			FinishInFlight(
				bContainerReplaced ? EAcUiItemActionStatus::Interrupted : EAcUiItemActionStatus::Gone,
				0,
				bContainerReplaced ? TEXT("The player opened another container.") : TEXT("The container closed."));
			return;
		}
	}
	else if (InFlight.Entry.Kind == EAcUiItemActionKind::CloseContainer && !bHasOpenContainer)
	{
		if (InFlight.InventoryRequestId > 0)
		{
			SuppressedInventoryRequestIds.AddUnique(InFlight.InventoryRequestId);
		}
		FinishInFlight(EAcUiItemActionStatus::Done);
		return;
	}

	if (Now >= InFlight.Deadline)
	{
		if (InFlight.InventoryRequestId > 0)
		{
			SuppressedInventoryRequestIds.AddUnique(InFlight.InventoryRequestId);
		}
		FinishInFlight(EAcUiItemActionStatus::TimedOut, 0, TEXT("Timed out waiting for the server."));
	}
}

bool UAcUiInventory::IsPlayerBusy(double Now) const
{
	if (Now < PlayerYieldUntilSeconds)
	{
		return true;
	}
	if (InventoryDomain && InventoryDomain->IsPlayerWorkflowBusy())
	{
		return true;
	}
	if (InventoryModel && InventoryModel->IsOperationPending())
	{
		const int64 PendingId = InventoryModel->GetPendingRequestId();
		if (InFlight.Stage == EInFlightStage::None || PendingId != InFlight.InventoryRequestId)
		{
			return true;
		}
	}
	// If the player initiated opening a world container that hasn't finished loading yet, yield to them.
	if (bHasOpenContainer && CurrentContainer.bLoading &&
		(InFlight.Stage == EInFlightStage::None ||
		 InFlight.Entry.Kind != EAcUiItemActionKind::OpenContainer ||
		 InFlight.Entry.ItemIid != CurrentContainer.Iid))
	{
		return true;
	}
	return false;
}

void UAcUiInventory::TryDispatchNext(double Now)
{
	while (InFlight.Stage == EInFlightStage::None && !Queue.IsEmpty())
	{
		if (!IsLoaded() || IsPlayerBusy(Now))
		{
			return;
		}
		// Pacing: at least MinSpacingSeconds between consecutive sends (never added after server replies).
		if (Now < NextAllowedSendSeconds)
		{
			return;
		}
		FQueueEntry Next = MoveTemp(Queue[0]);
		Queue.RemoveAt(0, 1, EAllowShrinking::No);
		if (IsEntryOwnerDead(Next))
		{
			continue;
		}

		bool bSentOrAwaiting = false;
		switch (Next.Kind)
		{
		case EAcUiItemActionKind::OpenContainer:
			bSentOrAwaiting = DispatchOpenContainer(Next, Now);
			break;
		case EAcUiItemActionKind::CloseContainer:
			bSentOrAwaiting = DispatchCloseContainer(Next, Now);
			break;
		case EAcUiItemActionKind::TakeItem:
			bSentOrAwaiting = DispatchTakeItem(Next, Now);
			break;
		case EAcUiItemActionKind::MoveItem:
			bSentOrAwaiting = DispatchMoveItem(Next, Now);
			break;
		case EAcUiItemActionKind::SplitStack:
			bSentOrAwaiting = DispatchSplitStack(Next, Now);
			break;
		case EAcUiItemActionKind::MergeStacks:
			bSentOrAwaiting = DispatchMergeStacks(Next, Now);
			break;
		case EAcUiItemActionKind::UseItem:
			bSentOrAwaiting = DispatchUseItem(Next, Now);
			break;
		case EAcUiItemActionKind::UseItemOnTarget:
			bSentOrAwaiting = DispatchUseItemOnTarget(Next, Now);
			break;
		case EAcUiItemActionKind::DropItem:
			bSentOrAwaiting = DispatchDropItem(Next, Now);
			break;
		case EAcUiItemActionKind::GiveItem:
			bSentOrAwaiting = DispatchGiveItem(Next, Now);
			break;
		default:
			BroadcastActionResult(Next, EAcUiItemActionStatus::Refused, 0, TEXT("Unsupported item action."));
			break;
		}
		if (bSentOrAwaiting)
		{
			return;
		}
	}
}

bool UAcUiInventory::CanOpenWorldContainers() const
{
	if (TestTransport)
	{
		return TestTransport->bCanOpenWorldContainer;
	}
	if (!Subsystem || !InventoryDomain || !InventoryModel)
	{
		return false;
	}
	const UAcBridgeInput* Input = Subsystem->GetInputSource();
	return Input != nullptr && Input->UsesNativeGameplayInput();
}

EAcNativeOpenContainerCheck UAcUiInventory::CheckOpenContainer(int64 ContainerIid, FString& OutReason) const
{
	if (!AcIsValidInventoryObjectId(ContainerIid))
	{
		OutReason = TEXT("Invalid container id.");
		return EAcNativeOpenContainerCheck::Refused;
	}
	if (TestTransport && TestTransport->CheckOpenContainer)
	{
		return TestTransport->CheckOpenContainer(static_cast<uint32>(ContainerIid), OutReason);
	}
	if (const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr)
	{
		if (Lobby->IsNativeBackend())
		{
			return Lobby->CheckNativeOpenContainer(static_cast<uint32>(ContainerIid), OutReason);
		}
	}
	OutReason = TEXT("Opening containers without changing target is unavailable on the retail client.");
	return EAcNativeOpenContainerCheck::Refused;
}

bool UAcUiInventory::DispatchOpenContainer(const FQueueEntry& Entry, double Now)
{
	if (bHasOpenContainer && CurrentContainer.Iid == Entry.ItemIid)
	{
		if (bContainerContentsLoaded)
		{
			BroadcastActionResult(Entry, EAcUiItemActionStatus::Done);
			return false;
		}
		InFlight = FInFlightRequest();
		InFlight.Entry = Entry;
		InFlight.Stage = EInFlightStage::AwaitingContainerLoad;
		InFlight.InventoryRequestId = 0;
		InFlight.Deadline = Now + ActionTimeoutSeconds;
		InFlight.bHadOpenContainerAtDispatch = true;
		InFlight.DispatchContainerIid = CurrentContainer.Iid;
		InFlight.DispatchSessionGen = OpenContainerSessionGen;
		InFlight.bTargetContainerSeen = true;
		return true;
	}

	FString CheckReason;
	const EAcNativeOpenContainerCheck Check = CheckOpenContainer(Entry.ItemIid, CheckReason);
	if (Check == EAcNativeOpenContainerCheck::Gone)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Gone, 0, CheckReason);
		return false;
	}
	if (Check == EAcNativeOpenContainerCheck::Refused)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, CheckReason);
		return false;
	}

	if (!InventoryDomain || !InventoryDomain->OpenExternalContainerWithoutSelect(Entry.ItemIid))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0,
			TEXT("Could not send the request to open that container."));
		return false;
	}

	NextAllowedSendSeconds = Now + MinSpacingSeconds;
	InFlight = FInFlightRequest();
	InFlight.Entry = Entry;
	InFlight.Stage = EInFlightStage::AwaitingOperationResult;
	InFlight.InventoryRequestId = InventoryModel ? InventoryModel->GetPendingRequestId() : 0;
	InFlight.Deadline = Now + ActionTimeoutSeconds;
	InFlight.bHadOpenContainerAtDispatch = bHasOpenContainer;
	InFlight.DispatchContainerIid = bHasOpenContainer ? CurrentContainer.Iid : 0;
	InFlight.DispatchSessionGen = bHasOpenContainer ? OpenContainerSessionGen : 0;
	InFlight.bTargetContainerSeen = false;
	return true;
}

bool UAcUiInventory::DispatchCloseContainer(const FQueueEntry& Entry, double Now)
{
	if (!bHasOpenContainer || !InventoryDomain || !InventoryModel)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Gone, 0, TEXT("No container is open."));
		return false;
	}
	if (!InventoryDomain->CloseExternalContainer())
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("Could not close the open container."));
		return false;
	}
	NextAllowedSendSeconds = Now + MinSpacingSeconds;
	InFlight = FInFlightRequest();
	InFlight.Entry = Entry;
	InFlight.Entry.ItemIid = CurrentContainer.Iid;
	InFlight.Stage = EInFlightStage::AwaitingOperationResult;
	InFlight.InventoryRequestId = InventoryModel->GetPendingRequestId();
	InFlight.Deadline = Now + ActionTimeoutSeconds;
	InFlight.bHadOpenContainerAtDispatch = bHasOpenContainer;
	InFlight.DispatchContainerIid = CurrentContainer.Iid;
	InFlight.DispatchSessionGen = OpenContainerSessionGen;
	return true;
}

bool UAcUiInventory::FindAutoMergePack(const FAcUiInventoryItem& ExternalItem, int32 Quantity, int64 SpecificPackIid,
	int64& OutPackIid) const
{
	OutPackIid = 0;
	if (!InventoryModel || ExternalItem.bContainerSlot || ExternalItem.MaxStackSize <= 1 ||
		ExternalItem.Wcid <= 0 || Quantity <= 0)
	{
		return false;
	}
	const auto PackHasMergeRoom = [this, &ExternalItem, Quantity](int64 PackIid) -> bool
	{
		for (const FAcUiInventoryItem& Child : InventoryModel->GetChildren(PackIid))
		{
			if (!Child.bContainerSlot && !Child.bWielded && Child.Wcid == ExternalItem.Wcid &&
				Child.MaxStackSize > 1 && !InventoryModel->IsOfferedInTrade(Child.Iid) &&
				Child.StackSize > 0 && Child.StackSize < Child.MaxStackSize &&
				static_cast<int64>(Child.StackSize) + Quantity <= Child.MaxStackSize)
			{
				return true;
			}
		}
		return false;
	};
	if (SpecificPackIid > 0)
	{
		if (PackHasMergeRoom(SpecificPackIid))
		{
			OutPackIid = SpecificPackIid;
			return true;
		}
		return false;
	}
	const int64 PlayerIid = static_cast<int64>(InventoryModel->GetPlayerIid());
	if (PackHasMergeRoom(PlayerIid))
	{
		OutPackIid = PlayerIid;
		return true;
	}
	for (const FAcUiInventoryItem& Pack : InventoryModel->GetChildren(PlayerIid))
	{
		if (Pack.bContainerSlot && !Pack.bWielded && !InventoryModel->IsOfferedInTrade(Pack.Iid) &&
			PackHasMergeRoom(Pack.Iid))
		{
			OutPackIid = Pack.Iid;
			return true;
		}
	}
	return false;
}

bool UAcUiInventory::FindPreferredPartialDestination(const FAcUiInventoryItem& ExternalItem, int32 Quantity,
	int64& OutPackIid, int32& OutOrdinal) const
{
	OutPackIid = 0;
	OutOrdinal = -1;
	if (!InventoryModel)
	{
		return false;
	}
	int64 MergePack = 0;
	if (FindAutoMergePack(ExternalItem, Quantity, /*SpecificPackIid=*/0, MergePack))
	{
		OutPackIid = MergePack;
		const int32 FreeOrdinal = InventoryModel->GetFirstFreeOrdinal(MergePack, /*bContainerSlot=*/false);
		OutOrdinal = FreeOrdinal >= 0 ? FreeOrdinal : 0;
		return true;
	}
	const int64 PlayerIid = static_cast<int64>(InventoryModel->GetPlayerIid());
	const int32 MainFree = InventoryModel->GetFirstFreeOrdinal(PlayerIid, /*bContainerSlot=*/false);
	if (MainFree >= 0)
	{
		OutPackIid = PlayerIid;
		OutOrdinal = MainFree;
		return true;
	}
	for (const FAcUiInventoryItem& Pack : InventoryModel->GetChildren(PlayerIid))
	{
		if (Pack.bContainerSlot && !Pack.bWielded)
		{
			const int32 PackFree = InventoryModel->GetFirstFreeOrdinal(Pack.Iid, /*bContainerSlot=*/false);
			if (PackFree >= 0)
			{
				OutPackIid = Pack.Iid;
				OutOrdinal = PackFree;
				return true;
			}
		}
	}
	return false;
}

bool UAcUiInventory::DispatchTakeItem(const FQueueEntry& Entry, double Now)
{
	if (!InventoryDomain || !InventoryModel || !bHasOpenContainer || !bContainerContentsLoaded)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Gone, 0, TEXT("The container closed."));
		return false;
	}
	FAcUiInventoryItem Item;
	if (!InventoryModel->FindExternalItem(Entry.ItemIid, Item))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Gone, 0, TEXT("That item is no longer in the container."));
		return false;
	}

	const int32 LiveStack = FMath::Max(1, Item.StackSize);
	if (Entry.Quantity < 0 || Entry.Quantity > LiveStack)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("That item quantity is unavailable."));
		return false;
	}
	const int32 EffectiveQty = Entry.Quantity == 0 ? LiveStack : Entry.Quantity;
	const bool bPartial = EffectiveQty < LiveStack;
	const int64 PlayerIid = static_cast<int64>(InventoryModel->GetPlayerIid());

	bool bSent = false;
	if (Entry.TargetIid == 0)
	{
		if (!bPartial)
		{
			// Pre-check that some pack has a free slot or an auto-merge stack.
			int64 MergePack = 0;
			bool bHasRoom = FindAutoMergePack(Item, EffectiveQty, 0, MergePack) ||
				InventoryModel->GetFirstFreeOrdinal(PlayerIid, Item.bContainerSlot) >= 0;
			if (!bHasRoom && !Item.bContainerSlot)
			{
				for (const FAcUiInventoryItem& Pack : InventoryModel->GetChildren(PlayerIid))
				{
					if (Pack.bContainerSlot && !Pack.bWielded &&
						InventoryModel->GetFirstFreeOrdinal(Pack.Iid, /*bContainerSlot=*/false) >= 0)
					{
						bHasRoom = true;
						break;
					}
				}
			}
			if (!bHasRoom)
			{
				BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("There is no room for that item."));
				return false;
			}
			bSent = InventoryDomain->TakeItemPreferred(Entry.ItemIid);
		}
		else
		{
			int64 DestPack = 0;
			int32 DestOrdinal = -1;
			if (!FindPreferredPartialDestination(Item, EffectiveQty, DestPack, DestOrdinal))
			{
				BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("There is no room for that item."));
				return false;
			}
			bSent = InventoryDomain->TakePartOfContainerStackExact(Entry.ItemIid, EffectiveQty, DestPack, DestOrdinal);
		}
	}
	else
	{
		const bool bIsMainPack = Entry.TargetIid == PlayerIid;
		FAcUiInventoryItem DestPack;
		const bool bIsOwnedSidePack = !bIsMainPack && InventoryModel->FindItem(Entry.TargetIid, DestPack) &&
			DestPack.bContainerSlot && DestPack.ParentIid == PlayerIid && !DestPack.bWielded;
		if (!bIsMainPack && !bIsOwnedSidePack)
		{
			BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("Choose an accessible pack."));
			return false;
		}
		if (Item.bContainerSlot && !bIsMainPack)
		{
			BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("Packs can only go into your main pack."));
			return false;
		}
		int32 Ordinal = InventoryModel->GetFirstFreeOrdinal(Entry.TargetIid, Item.bContainerSlot);
		if (Ordinal < 0)
		{
			int64 MergePack = 0;
			if (FindAutoMergePack(Item, EffectiveQty, Entry.TargetIid, MergePack))
			{
				Ordinal = 0;
			}
			else
			{
				BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("That pack is full."));
				return false;
			}
		}
		bSent = bPartial
			? InventoryDomain->TakePartOfContainerStackExact(Entry.ItemIid, EffectiveQty, Entry.TargetIid, Ordinal)
			: InventoryDomain->TakeItemExact(Entry.ItemIid, Entry.TargetIid, Ordinal);
	}

	if (!bSent)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("Could not take that item right now."));
		return false;
	}

	NextAllowedSendSeconds = Now + MinSpacingSeconds;
	InFlight = FInFlightRequest();
	InFlight.Entry = Entry;
	InFlight.Stage = EInFlightStage::AwaitingOperationResult;
	InFlight.InventoryRequestId = InventoryModel->GetPendingRequestId();
	InFlight.Deadline = Now + ActionTimeoutSeconds;
	InFlight.bHadOpenContainerAtDispatch = bHasOpenContainer;
	InFlight.DispatchContainerIid = CurrentContainer.Iid;
	InFlight.DispatchSessionGen = OpenContainerSessionGen;
	return true;
}

void UAcUiInventory::FinishAllPending(EAcUiItemActionStatus Status, const FString& Reason)
{
	TArray<FQueueEntry> Pending;
	if (InFlight.Stage != EInFlightStage::None)
	{
		if (InFlight.InventoryRequestId > 0)
		{
			SuppressedInventoryRequestIds.AddUnique(InFlight.InventoryRequestId);
		}
		Pending.Add(MoveTemp(InFlight.Entry));
		InFlight = FInFlightRequest();
	}
	for (FQueueEntry& Entry : Queue)
	{
		Pending.Add(MoveTemp(Entry));
	}
	Queue.Reset();
	for (const FQueueEntry& Entry : Pending)
	{
		if (!IsEntryOwnerDead(Entry))
		{
			BroadcastActionResult(Entry, Status, 0, Reason);
		}
	}
}

void UAcUiInventory::FinishInFlight(EAcUiItemActionStatus Status, int32 ServerError, const FString& Reason)
{
	if (InFlight.Stage == EInFlightStage::None)
	{
		return;
	}
	const FQueueEntry Completed = MoveTemp(InFlight.Entry);
	InFlight = FInFlightRequest();
	if (!IsEntryOwnerDead(Completed))
	{
		BroadcastActionResult(Completed, Status, ServerError, Reason);
	}
}

void UAcUiInventory::BroadcastActionResult(const FQueueEntry& Entry, EAcUiItemActionStatus Status, int32 ServerError,
	const FString& Reason)
{
	FAcUiItemActionResult Out;
	Out.RequestId = Entry.RequestId;
	Out.Kind = Entry.Kind;
	Out.Status = Status;
	Out.ItemIid = Entry.ItemIid;
	Out.TargetIid = Entry.TargetIid;
	Out.Quantity = Entry.Quantity;
	Out.ServerError = ServerError;
	Out.Reason = Reason;
	OnActionFinished.Broadcast(Out);
}
