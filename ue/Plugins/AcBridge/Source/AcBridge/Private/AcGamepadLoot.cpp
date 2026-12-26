#include "AcGamepadLoot.h"

#include "AcExternalContainerWidget.h"
#include "AcInventoryDomain.h"
#include "AcUiInventoryModel.h"
#include "AcUiWindowManager.h"
#include "AcWorldOverlayAnchor.h"
#include "ac_bridge_protocol.h"

#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"

/** How long a take or a close waits for the game before it is given up. */
static constexpr double WaitSeconds = 10.0;

void FAcGamepadLoot::RefreshList(const UAcInventoryDomain& Domain)
{
	if (UAcExternalContainerWidget* Widget = Domain.GetExternalContainerWidget())
	{
		Widget->RefreshItems();
	}
}

bool FAcGamepadLoot::IsTaken(int64 Iid) const
{
	return Takes.ContainsByPredicate([Iid](const FTake& Each) { return Each.Iid == Iid; });
}

bool FAcGamepadLoot::IsClosing(const UAcInventoryDomain& Domain) const
{
	return CloseDeadline > 0.0 || Domain.IsExternalCloseDeferred() ||
		(Domain.GetModel()->IsOperationPending() && Domain.GetModel()->GetPendingAction() == AC_INVENTORY_ACTION_CLOSE_EXTERNAL);
}

void FAcGamepadLoot::AdoptSession(const UAcInventoryDomain& Domain)
{
	const int32 OpenSession = Domain.GetModel()->GetExternalContainer().SessionGeneration;
	if (OpenSession != Session)
	{
		*this = {};
		Session = OpenSession;
	}
}

void FAcGamepadLoot::FollowLootAll(const UAcInventoryDomain& Domain)
{
	AdoptSession(Domain);
	bFollowsLootAll = true;
}

bool FAcGamepadLoot::Take(UAcInventoryDomain& Domain, int64 Iid)
{
	const UAcUiInventoryModel* Model = Domain.GetModel();
	FAcUiInventoryItem Item;
	if (!Model || Domain.GetOpenExternalRootIid() <= 0 || !Model->FindExternalItem(Iid, Item) || Item.bContainerSlot)
	{
		return false;
	}
	AdoptSession(Domain);
	constexpr int32 MaxTakes = 4;
	if (IsClosing(Domain) || IsTaken(Iid) || Takes.Num() >= MaxTakes)
	{
		return false;
	}
	FTake& Added = Takes.AddDefaulted_GetRef();
	Added.Iid = Iid;
	Added.StackSize = Item.StackSize;
	Added.Deadline = FPlatformTime::Seconds() + WaitSeconds;
	SendNext(Domain);
	RefreshList(Domain);
	return true;
}

void FAcGamepadLoot::DropWaiting(UAcInventoryDomain& Domain)
{
	if (Takes.RemoveAll([](const FTake& Each) { return Each.RequestId == 0; }) > 0)
	{
		RefreshList(Domain);
	}
}

void FAcGamepadLoot::SendNext(UAcInventoryDomain& Domain)
{
	if (Takes.IsEmpty() || Takes[0].RequestId != 0 || Domain.GetModel()->IsOperationPending())
	{
		return;
	}
	if (Domain.TakeItemPreferred(Takes[0].Iid))
	{
		Takes[0].RequestId = Domain.GetModel()->GetPendingRequestId();
		Takes[0].Deadline = 0.0;
	}
}

void FAcGamepadLoot::HandleResult(UAcInventoryDomain& Domain, const FAcUiInventoryOperationResult& Result)
{
	if (Takes.IsEmpty() || Takes[0].RequestId == 0 || Takes[0].RequestId != Result.RequestId)
	{
		return;
	}
	if (Result.State == AC_INVENTORY_OPERATION_SUCCEEDED)
	{
		Takes[0].bConfirmed = true;
		Takes[0].Deadline = FPlatformTime::Seconds() + WaitSeconds;
		bCloseWhenEmpty = true;
	}
	else if (Result.State == AC_INVENTORY_OPERATION_FAILED || Result.State == AC_INVENTORY_OPERATION_CANCELLED ||
		Result.State == AC_INVENTORY_OPERATION_TIMED_OUT || Result.State == AC_INVENTORY_OPERATION_INDETERMINATE)
	{
		// What stopped this one (a full pack) would stop the next. The window says why.
		Takes.Reset();
		bCloseWhenEmpty = false;
		RefreshList(Domain);
	}
}

void FAcGamepadLoot::SettleConfirmed(UAcInventoryDomain& Domain)
{
	const double Now = FPlatformTime::Seconds();
	bool bChanged = false;
	for (int32 Index = Takes.Num() - 1; Index >= 0; --Index)
	{
		const FTake& Each = Takes[Index];
		const bool bOver = Each.Deadline > 0.0 && Now >= Each.Deadline;
		FAcUiInventoryItem Item;
		const bool bThere = Domain.GetModel()->FindExternalItem(Each.Iid, Item);
		// Only part of a stack may have found room: the rest is back in the list.
		const bool bLeft = !bThere || (Each.bConfirmed && Item.StackSize != Each.StackSize);
		if ((bLeft && (Each.bConfirmed || Each.RequestId == 0)) || bOver)
		{
			if (!Each.bConfirmed && bThere)
			{
				if (UAcExternalContainerWidget* Widget = Domain.GetExternalContainerWidget())
				{
					Widget->SayFailed(AC_INVENTORY_ACTION_TAKE_PREFERRED, AC_INVENTORY_ERROR_TIMEOUT);
				}
			}
			Takes.RemoveAt(Index);
			bChanged = true;
		}
	}
	if (bChanged)
	{
		RefreshList(Domain);
	}
}

bool FAcGamepadLoot::Close(UAcInventoryDomain& Domain)
{
	const UAcUiInventoryModel* Model = Domain.GetModel();
	if (!Model || !Model->GetExternalContainer().bActive)
	{
		return false;
	}
	AdoptSession(Domain);
	DropWaiting(Domain);
	if (!IsClosing(Domain))
	{
		CloseDeadline = FPlatformTime::Seconds() + WaitSeconds;
		TickClose(Domain);
	}
	return true;
}

void FAcGamepadLoot::TickClose(UAcInventoryDomain& Domain)
{
	if (CloseDeadline <= 0.0)
	{
		return;
	}
	const EAcExternalCloseRequest Asked = Domain.GetModel()->IsOperationPending() && !Domain.GetLootAllStatus().IsRunning()
		? EAcExternalCloseRequest::AlreadyPending : Domain.RequestExternalContainerClose();
	if (Asked == EAcExternalCloseRequest::Submitted || Asked == EAcExternalCloseRequest::Deferred ||
		FPlatformTime::Seconds() >= CloseDeadline)
	{
		CloseDeadline = 0.0;
	}
}

void FAcGamepadLoot::Tick(UAcInventoryDomain& Domain)
{
	const UAcUiInventoryModel* Model = Domain.GetModel();
	if (!Model || (Takes.IsEmpty() && !bFollowsLootAll && !bCloseWhenEmpty && CloseDeadline <= 0.0))
	{
		return;
	}
	const FAcUiExternalContainer Container = Model->GetExternalContainer();
	if (!Container.bActive || Container.SessionGeneration != Session)
	{
		*this = {};
		return;
	}
	const FAcInventoryLootAllStatus Loot = Domain.GetLootAllStatus();
	if (bFollowsLootAll && !Loot.IsRunning())
	{
		bFollowsLootAll = false;
		bCloseWhenEmpty |= Loot.State == EAcInventoryLootAllState::Completed;
	}
	if (!Container.bComplete)
	{
		return;
	}
	SettleConfirmed(Domain);
	SendNext(Domain);
	if (bCloseWhenEmpty && Takes.IsEmpty() && !Loot.IsRunning())
	{
		// A house's own chests and hooks are where the player sorts things.
		bCloseWhenEmpty = false;
		if (!Container.bHouseStorage && !Container.bHouseHook && Model->GetExternalChildren(Container.RootIid).IsEmpty())
		{
			Close(Domain);
		}
	}
	TickClose(Domain);
}

bool AcGamepadLoot::IsLootStep(const UAcUiWindowManager& Windows, const FAcUiEscapeStep& Step)
{
	static const FName Container(TEXT("ExternalContainer"));
	static const FName Inventory(TEXT("Inventory"));
	const bool bClose = Step.Kind == EAcUiEscapeStepKind::WindowClose;
	if (Step.Id == Container)
	{
		return bClose || Step.Kind == EAcUiEscapeStepKind::WindowDismiss;
	}
	FAcUiDockReport Dock;
	// Open for another window too (a vendor), it does not close with the container, so it is closed itself.
	return bClose && Step.Id == Inventory && Windows.DescribeDock(Inventory, Dock) && Dock.bOpenedByDocking &&
		Dock.Guests.Num() == 1 && Dock.Guests[0] == Container;
}

TArray<uint32> AcGamepadLoot::FindBehindWalls(const UWorld& World, const AActor& Player,
	const TMap<uint32, TWeakObjectPtr<AActor>>& Actors)
{
	// As far as the use button looks (AcCore::FindUseTarget), and a little for what moved since.
	constexpr double ReachCm = 1600.0;
	constexpr double EyeShare = 0.8;
	const FVector From = Player.GetActorLocation();
	const FVector Eyes = From + AcWorldOverlayAnchor::HeadOffset(Player) * EyeShare;
	TArray<uint32> Hidden;
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Each : Actors)
	{
		const AActor* Target = Each.Value.Get();
		if (!Target || Target == &Player || FVector::DistSquared(From, Target->GetActorLocation()) > FMath::Square(ReachCm))
		{
			continue;
		}
		FCollisionQueryParams Params(SCENE_QUERY_STAT(AcGamepadLootSight), /*bTraceComplex*/ true);
		Params.AddIgnoredActor(&Player);
		Params.AddIgnoredActor(Target);
		// Over a step or a low table it is still in sight.
		bool bSeen = false;
		for (const double HeightCm : {20.0, 90.0})
		{
			bSeen |= !World.LineTraceTestByChannel(Eyes, Target->GetActorLocation() + FVector(0.0, 0.0, HeightCm), ECC_Camera, Params);
		}
		if (!bSeen)
		{
			Hidden.Add(Each.Key);
		}
	}
	return Hidden;
}
