// ADR 0046 P3-14b: the Inventory's background appraisal. The queue (AcBackgroundAppraisal.h) decides
// what to appraise and when. This sends its requests through the active backend without selecting.
// HandleAppraisal and IngestItemDetails report the answers to the queue.

#include "AcInventoryDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeLog.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeSubsystem.h"
#include "AcCantripTier.h"
#include "AcCharacterDomain.h"
#include "AcExternalContainerWidget.h"
#include "AcFrameContext.h"
#include "AcInventoryWidget.h"
#include "AcLobbyDomain.h"
#include "AcMagicModel.h"
#include "AcNativeSessionTypes.h"
#include "AcTradeDomain.h"
#include "AcUiAppraisals.h"
#include "AcUiInventoryModel.h"
#include "AcVendorWidget.h"
#include "AcWorldTooltipDomain.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Kit/AcUiItemSlot.h"
#include "MattekarPlayerSettings.h"

/** #8221: a capture's override of Color Items by Cantrip, never saved: -1 the player's setting, 0 off, 1 on. */
static TAutoConsoleVariable<int32> CVarAcUiCantripColors(TEXT("ac.UI.CantripColors"), -1,
	TEXT("Color Items by Cantrip for this session: -1 the player's setting (default), 0 off, 1 on. Not saved."));

bool UAcInventoryDomain::IsColorItemsByCantripOn()
{
	if (const int32 Override = CVarAcUiCantripColors.GetValueOnGameThread(); Override >= 0)
	{
		return Override != 0;
	}
	const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	return Settings && Settings->GetColorItemsByCantrip();
}

EAcUiLootTier UAcInventoryDomain::GetLootTier(const FAcUiInventoryItem& Item) const
{
	return GetLootTier(Item.Iid, Item.UiEffects, AcCantripTier::IsContainer(Item));
}

EAcUiLootTier UAcInventoryDomain::GetLootTier(int64 Iid, int64 UiEffects, bool bContainer) const
{
	if (Iid <= 0 || !IsColorItemsByCantripOn())
	{
		return EAcUiLootTier::None;
	}
	FLootTierEntry Entry;
	Entry.UiEffects = UiEffects;
	Entry.bContainer = bContainer;
	Entry.Tier = AcCantripTier::Resolve(UiEffects, bContainer, Model ? Model->FindItemDetail(Iid) : nullptr,
		GetMagicModel());
	LootTiers.Add(Iid, Entry);
	return Entry.Tier;
}

void UAcInventoryDomain::TickLootTiers()
{
	const bool bOn = IsColorItemsByCantripOn();
	if (bOn != bLootTiersOn)
	{
		bLootTiersOn = bOn;
		LootTiers.Reset();
		LootTiersChanged.Broadcast();
		return;
	}
	if (!bOn || !Model)
	{
		return;
	}
	if (LootTiers.Num() > MaxLootTierEntries)
	{
		// A long session's worth of items no slot may show again: every slot asks again for its own.
		LootTiers.Reset();
		LootTiersChanged.Broadcast();
		return;
	}
	const UAcMagicModel* Magic = GetMagicModel();
	const uint64 DetailRevision = Model->GetDetailRevision();
	const int64 MagicGeneration = Magic ? Magic->GetGeneration() : -1;
	const int32 MagicSpellCount = Magic ? Magic->GetSpellValues().Num() : -1;
	if (DetailRevision == LootTiersDetailRevision && MagicGeneration == LootTiersMagicGeneration &&
		MagicSpellCount == LootTiersMagicSpellCount)
	{
		return;
	}
	LootTiersDetailRevision = DetailRevision;
	LootTiersMagicGeneration = MagicGeneration;
	LootTiersMagicSpellCount = MagicSpellCount;
	// Only the items some slot asked about: a slot asks again when it shows another.
	bool bChanged = false;
	for (TPair<int64, FLootTierEntry>& Pair : LootTiers)
	{
		const EAcUiLootTier Tier = AcCantripTier::Resolve(Pair.Value.UiEffects, Pair.Value.bContainer,
			Model->FindItemDetail(Pair.Key), Magic);
		bChanged |= Tier != Pair.Value.Tier;
		Pair.Value.Tier = Tier;
	}
	if (bChanged)
	{
		LootTiersChanged.Broadcast();
	}
}

double UAcInventoryDomain::GetWorldSeconds() const
{
	const UWorld* World = GetWorld();
	return World != nullptr ? World->GetTimeSeconds() : 0.0;
}

void UAcInventoryDomain::NoteItemHovered(int64 Iid, bool bHovered)
{
	if (bHovered)
	{
		BackgroundAppraisal.SetHovered(Iid, GetWorldSeconds());
	}
	else
	{
		BackgroundAppraisal.ClearHovered(Iid);
	}
}

bool UAcInventoryDomain::IsDetailRequestAbandoned(int64 Iid) const
{
	return BackgroundAppraisal.IsGivenUp(Iid, GetWorldSeconds());
}

bool UAcInventoryDomain::IsDetailRequestWaiting(int64 Iid) const
{
	return Iid > 0 && !IsDetailRequestPending(Iid) && FAcBackgroundAppraisalQueue::IsGateHold(BackgroundAppraisalHold);
}

bool UAcInventoryDomain::IsInventoryWorkPending() const
{
	return (Model != nullptr && Model->IsOperationPending()) || PendingDetailIid != 0 ||
		Compaction.Status.State == EAcInventoryCompactionState::Running ||
		Compaction.Status.State == EAcInventoryCompactionState::Cancelling ||
		BulkMove.Status.State == EAcInventoryBulkMoveState::Running ||
		BulkMove.Status.State == EAcInventoryBulkMoveState::Cancelling ||
		LootAll.IsActive() || bCloseExternalAfterLootAll ||
		Vendor.Status.State == EAcVendorTransactionState::Running;
}

bool UAcInventoryDomain::IsItemWindowShown() const
{
	// On screen, not just open: the HUD toggle hides every window without closing it.
	if ((InventoryWidget != nullptr && InventoryWidget->IsEffectivelyShown()) ||
		(VendorWidget != nullptr && VendorWidget->IsEffectivelyShown()) ||
		(ExternalContainerWidget != nullptr && ExternalContainerWidget->IsEffectivelyShown()))
	{
		return true;
	}
	const UAcTradeDomain* Trade = Subsystem != nullptr ? Subsystem->GetDomain<UAcTradeDomain>() : nullptr;
	return Trade != nullptr && Trade->IsWindowEffectivelyShown();
}

bool UAcInventoryDomain::HasInventoryWorkOverrun(double Now)
{
	// #7488: a request that never gets its result would hold the queue until the next login. The clock restarts
	// with each new request, so a long workflow (a bulk move, Loot All) that keeps making progress still holds it.
	const int64 RequestId = Model != nullptr ? Model->GetPendingRequestId() : 0;
	if (InventoryWorkPendingSinceSeconds <= 0.0 || RequestId != InventoryWorkPendingRequestId)
	{
		InventoryWorkPendingSinceSeconds = Now;
		InventoryWorkPendingRequestId = RequestId;
		bInventoryWorkOverrunLogged = false;
		return false;
	}
	if (Now - InventoryWorkPendingSinceSeconds < FAcBackgroundAppraisalQueue::OperationPendingHoldLimitSeconds)
	{
		return false;
	}
	if (!bInventoryWorkOverrunLogged)
	{
		bInventoryWorkOverrunLogged = true;
		UE_LOG(LogAcInventory, Warning,
			TEXT("Inventory work has been pending for %.0f s with no new request (request %lld, detail %lld): "
				"background appraisal no longer waits for it."),
			Now - InventoryWorkPendingSinceSeconds, RequestId, PendingDetailIid);
	}
	return true;
}

void UAcInventoryDomain::NoteBackgroundAppraisalHold(EAcBackgroundAppraisalHold Hold, double Now)
{
	if (Hold != BackgroundAppraisalHold)
	{
		UE_LOG(LogAcInventory, VeryVerbose, TEXT("Background appraisal hold: %s -> %s"),
			FAcBackgroundAppraisalQueue::HoldName(BackgroundAppraisalHold), FAcBackgroundAppraisalQueue::HoldName(Hold));
		BackgroundAppraisalHold = Hold;
		BackgroundAppraisalHoldSinceSeconds = Now;
		bBackgroundAppraisalLongHoldLogged = false;
		return;
	}
	// #7488, #8754: a player's report of a hover that never resolves needs the reason in a default log. Measure from
	// when both the hold and the current hover were active, so a long unfocused window before hovering does not report
	// the whole unfocused duration as the hover's wait.
	if (!bBackgroundAppraisalLongHoldLogged && FAcBackgroundAppraisalQueue::IsGateHold(Hold) &&
		BackgroundAppraisal.GetHoveredIid() != 0)
	{
		const double WaitSeconds = Now - FMath::Max(BackgroundAppraisalHoldSinceSeconds,
			BackgroundAppraisal.GetHoverSinceSeconds());
		if (WaitSeconds >= FAcBackgroundAppraisalQueue::LongHoldLogSeconds)
		{
			bBackgroundAppraisalLongHoldLogged = true;
			if (Hold == EAcBackgroundAppraisalHold::InputDisabled)
			{
				const UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
				const FString Detail = Input ? Input->DescribeGameplayInputSuppression() : FString(TEXT("no_input"));
				UE_LOG(LogAcInventory, Log,
					TEXT("Background appraisal held by %s (%s) for %.0f s with item 0x%08llX hovered."),
					FAcBackgroundAppraisalQueue::HoldName(Hold), *Detail, WaitSeconds,
					static_cast<uint64>(BackgroundAppraisal.GetHoveredIid()));
			}
			else
			{
				UE_LOG(LogAcInventory, Log,
					TEXT("Background appraisal held by %s for %.0f s with item 0x%08llX hovered."),
					FAcBackgroundAppraisalQueue::HoldName(Hold), WaitSeconds,
					static_cast<uint64>(BackgroundAppraisal.GetHoveredIid()));
			}
		}
	}
}

void UAcInventoryDomain::TickBackgroundAppraisal(FAcBridgeInputWriter* Writer, const FAcFrameContextV2& Ctx)
{
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	UAcLobbyDomain* NativeLobby = Lobby && Lobby->IsNativeBackend() ? Lobby : nullptr;
	if (!Model || !InventoryWidget || (!Writer && !NativeLobby))
	{
		return;
	}
	const double Now = GetWorldSeconds();
	if (Model->GetPlayerEpoch() != BackgroundAppraisalEpoch)
	{
		BackgroundAppraisal.Reset();
		BackgroundAppraisalQueuedPlatformSeconds = 0.0;
		BackgroundAppraisalEpoch = Model->GetPlayerEpoch();
		BackgroundAppraisalHold = EAcBackgroundAppraisalHold::None;
		bBackgroundAppraisalLongHoldLogged = false;
		InventoryWorkPendingSinceSeconds = 0.0;
		bInventoryWorkOverrunLogged = false;
	}
	// A hover only counts while a window that shows it is up (the Inventory, the Vendor's rows, #2321,
	// the loot window's slots, #2325, or the Trade window's, #3019): a window that closes under the
	// pointer sends no unhover.
	const bool bItemWindowShown = IsItemWindowShown();
	if (!bItemWindowShown)
	{
		BackgroundAppraisal.SetHovered(0, Now);
	}
	if (const uint32 AwaitedSeq = BackgroundAppraisal.GetAwaitedAckSeq(); Writer && AwaitedSeq != 0u)
	{
		FAcAppraisalAckState Ack;
		if (Writer->ReadAppraisalAck(Ack) && Ack.RequestSeq == AwaitedSeq)
		{
			BackgroundAppraisal.NoteAck(Ack.RequestSeq, Ack.Result, Now);
		}
	}
	if (NativeLobby && BackgroundAppraisal.IsAwaitingSend())
	{
		const int64 WaitingIid = BackgroundAppraisal.GetInFlightIid();
		double SentAt = 0.0;
		const EAcNativeAppraisalDispatch Dispatch = WaitingIid > 0 && WaitingIid <= 0xFFFFFFFFll
			? NativeLobby->GetNativeAppraisalDispatch(static_cast<uint32>(WaitingIid),
				BackgroundAppraisalQueuedPlatformSeconds, SentAt)
			: EAcNativeAppraisalDispatch::None;
		if (Dispatch == EAcNativeAppraisalDispatch::Sent)
		{
			BackgroundAppraisal.NoteDispatched(WaitingIid, Now);
		}
		else if (Dispatch == EAcNativeAppraisalDispatch::None)
		{
			BackgroundAppraisal.CancelAwaitingSend();
		}
	}
	BackgroundAppraisal.Tick(Now);

	FAcBackgroundAppraisalGate Gate;
	Gate.bSnapshotComplete = Model->IsValid() && Model->IsComplete() && (!NativeLobby || Ctx.bInWorld);
	const UAcBridgeInput* Input = Subsystem != nullptr ? Subsystem->GetInputSource() : nullptr;
	Gate.bInputDisabled = Input == nullptr || Input->IsBackgroundAppraisalInputSuppressed();
	const bool bWorkPending = IsInventoryWorkPending();
	Gate.bOperationPending = bWorkPending && !HasInventoryWorkOverrun(Now);
	if (!bWorkPending)
	{
		InventoryWorkPendingSinceSeconds = 0.0;
	}
	const double LastCommand = NativeLobby ? NativeLobby->GetLastNativePlayerCommandSeconds() : Writer->GetLastCommandSeconds();
	if (LastCommand > 0.0)
	{
		Gate.SecondsSincePlayerCommand = FPlatformTime::Seconds() - LastCommand;
	}
	// The bridge holds its own channel after an MCP appraise or command; the native session's admin commands hold here.
	if (const double LastAdminTarget = NativeLobby ? NativeLobby->GetLastNativeAdminTargetSeconds() : 0.0; LastAdminTarget > 0.0)
	{
		Gate.SecondsSinceAdminTargetUse = FPlatformTime::Seconds() - LastAdminTarget;
	}
	FAcBackgroundAppraisalFocus Focus;
	Focus.SelectedIid = InventoryWidget->GetSelectedItemIid();
	Focus.OpenPackIid = InventoryWidget->GetSelectedContainerIid();
	Focus.bItemWindowShown = bItemWindowShown;
	Focus.bSweepOpenContainer = bLootTiersOn && ExternalContainerWidget && ExternalContainerWidget->IsEffectivelyShown();
	const UAcCharacterDomain* Character = Subsystem ? Subsystem->GetDomain<UAcCharacterDomain>() : nullptr;
	Focus.bSweepEquipped = Character && Character->IsCantripsPageShown();
	// The creature the player looks at in the world, for the level the target frame and world tooltip frame, or a
	// portal, for the restrictions the world tooltip shows (v163).
	if (const UAcWorldTooltipDomain* WorldTooltip = Subsystem != nullptr ? Subsystem->GetDomain<UAcWorldTooltipDomain>() : nullptr)
	{
		Focus.WorldIid = static_cast<int64>(WorldTooltip->FindLevelWantedIid(Ctx.PlayerGuid, Ctx.Frame,
			[this, Now](uint32 Iid) { return BackgroundAppraisal.IsWorldWanted(static_cast<int64>(Iid), Now); }));
	}

	// #8646: retail's examination panel appraises its creature again in a combat stance (gmExaminationUI::UseTime).
	if (UiModel != nullptr && Input != nullptr && Input->GetCombatMode() != EAcInputCombatModes::Peace)
	{
		Focus.LiveIid = UiModel->GetLiveAppraisalIid();
		// #8650: and Original View's examination window, the same way.
		Focus.ExaminedLiveIid = UiModel->GetExaminationLiveAppraisalIid();
	}

	int64 Iid = 0;
	bool bHover = false;
	const EAcBackgroundAppraisalHold Hold = BackgroundAppraisal.Next(*Model, Gate, Focus, Now, Iid, &bHover);
	NoteBackgroundAppraisalHold(Hold, Now);
	if (Hold != EAcBackgroundAppraisalHold::None || Iid <= 0 || Iid > 0xFFFFFFFFll)
	{
		return;
	}
	const uint32 ObjectId = static_cast<uint32>(Iid);
	if (NativeLobby)
	{
		const double QueuedAt = FPlatformTime::Seconds();
		if (NativeLobby->RequestNativeAppraise(ObjectId, /*bBackground=*/true, /*bHoldAdminTarget=*/false, bHover) ==
			EAcNativeGameplayResult::Queued)
		{
			if (NativeLobby->HasNativeAppraisalSpacing())
			{
				if (!BackgroundAppraisal.IsAwaitingSend() || BackgroundAppraisal.GetInFlightIid() != Iid)
				{
					BackgroundAppraisalQueuedPlatformSeconds = QueuedAt;
				}
				BackgroundAppraisal.NoteAwaitingSend(Iid, bHover);
			}
			else
			{
				BackgroundAppraisal.NoteQueued(Iid, Now);
			}
		}
		else
		{
			BackgroundAppraisal.DeferSubmission(Now);
		}
	}
	else
	{
		const UAcUiAppraisals* ModAppraisal = Subsystem ? Subsystem->GetDomain<UAcUiAppraisals>() : nullptr;
		if ((!ModAppraisal || !ModAppraisal->IsRetailAppraisalAckPending()))
		{
			if (const uint32 Seq = Writer->RequestAppraisal(ObjectId); Seq != 0u)
			{
				BackgroundAppraisal.NoteSent(Iid, Seq, Now);
			}
		}
	}
}
