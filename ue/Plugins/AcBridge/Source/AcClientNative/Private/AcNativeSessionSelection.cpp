#include "AcNativeSessionWorker.h"

#include "AcNativeGameplay.h"
#include "AcNativeSelectionLog.h"
#include "AcCore/AcCombatGameplay.h"
#include "AcCore/AcSelectionCycle.h"
#include "Misc/ScopeLock.h"

const AcCore::FPublicWeenieDesc* FAcNativeSessionWorker::FindSelectionDescriptionLocked(uint32 ObjectId) const
{
	const auto& Objects = WorldState.GetObjects();
	if (const auto Object = Objects.find(ObjectId); Object != Objects.end() && !Object->second.VisibilityExpiry)
	{
		return &Object->second.Description.Weenie;
	}
	// Vendor stock can have a selectable IID without a corresponding world object.
	const std::optional<AcCore::FVendorInfo>& Stock = WorldState.GetVendor();
	if (Vendor.Id && Stock && Stock->VendorId == Vendor.Id)
	{
		for (const AcCore::FItemProfile& Item : Stock->Items)
		{
			if (Item.ItemId == ObjectId && Item.Description)
			{
				return &*Item.Description;
			}
		}
	}
	return nullptr;
}

void FAcNativeSessionWorker::SetSelection(uint32 ObjectId, bool bFromPlugin)
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || bCloseRequested.load())
	{
		return;
	}
	if (ObjectId && !FindSelectionDescriptionLocked(ObjectId))
	{
		ObjectId = 0;
	}
	bCombatAutoTargetPending = false;
	bEarlyAutoTargetPending = false;
	// Chosen now, even when it already was the selection.
	UsePickedId = 0;
	if (ChangeSelectionLocked(ObjectId) && !bFromPlugin)
	{
		GameplayCommands.NotePlayerCommand();
	}
}

// UpdateMutex. Retail's SetSelectedObject (0x58D110): the object a change replaces becomes the previous selection.
bool FAcNativeSessionWorker::ChangeSelectionLocked(uint32 ObjectId)
{
	if (SelectedObjectId == ObjectId)
	{
		return false;
	}
	bCombatAutoTargetPending = false;
	bEarlyAutoTargetPending = false;
	StackSelection = {};
	UsePickedId = 0;
	PreviousSelectedObjectId = SelectedObjectId;
	SelectedObjectId = ObjectId;
	if (const AcCore::ETargetSide Side = AcCore::GetTargetSide(WorldState, ObjectId); Side == AcCore::ETargetSide::Friend)
	{
		LastFriendId = ObjectId;
	}
	else if (Side == AcCore::ETargetSide::Enemy)
	{
		LastEnemyId = ObjectId;
	}
	UnloggedSelections.Add(ObjectId);
	SelectionRange = {};
	SelectionQueries.Refresh(WorldState, SelectedObjectId);
	++SelectionRevision;
	++SelectionIdentityRevision;
	return true;
}

void FAcNativeSessionWorker::PumpSelectionLogLocked()
{
	for (const uint32 ObjectId : UnloggedSelections)
	{
		FString Details;
		const auto& Objects = WorldState.GetObjects();
		if (const auto Object = Objects.find(ObjectId); Object != Objects.end())
		{
			const AcCore::FCreateObject& Description = Object->second.Description;
			Details = AcDescribeNativeSelection(Description,
				PlayerMovement.FindTerrainHeight(Description.Physics.Position));
		}
		// The release rehearsal's player-path smoke reads this in the packaged game's log (#7371).
		UE_LOG(LogAcNativeSession, Log, TEXT("Native selection 0x%08X%s"), ObjectId, *Details);
	}
	UnloggedSelections.Reset();
}

void FAcNativeSessionWorker::LoseSelectionLocked()
{
	if (ChangeSelectionLocked(0))
	{
		bCombatAutoTargetPending = true;
	}
}

void FAcNativeSessionWorker::ObserveSelectionView(uint64 WorldEntrySequence, EAcNativeSelectionViewEvent Event,
	TFunctionRef<bool(uint32)> WasDrawn)
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || Update.WorldEntrySequence != WorldEntrySequence ||
		bCloseRequested.load())
	{
		return;
	}
	bOriginalSelectionView = Event != EAcNativeSelectionViewEvent::Exit;
	if (!bOriginalSelectionView)
	{
		SelectionRange = {};
		bSelectedPartVisible = false;
		bSelectionProbeAwaitingFrame = false;
		return;
	}
	if (Event == EAcNativeSelectionViewEvent::WorldProbe)
	{
		bSelectedPartVisible = false;
		// Wait for the post-probe draw before allowing the transport timer to use the latch.
		bSelectionProbeAwaitingFrame = true;
		return;
	}
	bSelectionProbeAwaitingFrame = false;
	if (!bSelectedPartVisible && SelectedObjectId && WasDrawn(SelectedObjectId))
	{
		bSelectedPartVisible = true;
	}
}

// Transport thread under UpdateMutex. Neither renderer feedback nor selection commands read live movement.
void FAcNativeSessionWorker::PumpSelectionRangeLocked(double Now, bool bInPortal)
{
	if (!bOriginalSelectionView || bSelectionProbeAwaitingFrame || bInPortal ||
		!SelectedObjectId || SelectedObjectId == PlayerId ||
		!SelectionRange.IsDue(Now))
	{
		return;
	}
	uint32 PlacedId = SelectedObjectId;
	const auto& Items = WorldState.GetItems();
	if (const auto Item = Items.find(SelectedObjectId); Item != Items.end() && Item->second.ParentId)
	{
		const uint32 ParentId = Item->second.ParentId;
		if (!Item->second.bWielded || WorldState.IsItemOwned(SelectedObjectId) ||
			ParentId == ExternalContainer.GetOpenId() || ParentId == Vendor.Id ||
			ParentId == WorldState.GetTrade().PartnerId)
		{
			SelectionRange = {};
			return;
		}
		PlacedId = ParentId;
	}
	const auto& Objects = WorldState.GetObjects();
	const auto Target = Objects.find(PlacedId);
	if (Target == Objects.end() || !Target->second.Description.Physics.Position.CellId)
	{
		return;
	}
	AcCore::FObjectPosition Player = PlayerMovement.GetSnapshot().Position;
	if (!Player.CellId)
	{
		if (const auto Object = Objects.find(PlayerId); Object != Objects.end())
		{
			Player = Object->second.Description.Physics.Position;
		}
	}
	if (!SelectionRange.IsRegistered())
	{
		SelectionRange.Register(Player, Now);
	}
	else if (SelectionRange.ShouldClear(Player, Target->second.Description.Physics.Position, Now, bSelectedPartVisible))
	{
		LoseSelectionLocked();
	}
}

void FAcNativeSessionWorker::ObserveInventorySelectionLocked(const AcCore::FInboundMessage& Message,
	uint32 OwnedSelection, uint32 OwnedPreviousSelection, double Now)
{
	if (ObserveStackSelectionLocked(Message, Now))
	{
		return;
	}
	using AcCore::EInventoryEventType;
	const auto* Event = std::get_if<AcCore::FInventoryEvent>(&Message.Payload);
	const uint32 RemovedId = Event && Event->Type == EInventoryEventType::Remove ? std::get<uint32>(Event->Payload) : 0u;
	const uint32 DroppedId = Event && Event->Type == EInventoryEventType::Drop ? std::get<uint32>(Event->Payload) : 0u;
	// Salvage and sales can leave the old description cached. A drop leaves the item available in the world.
	const auto IsLost = [this, RemovedId, DroppedId](uint32 ObjectId, uint32 OwnedBefore)
	{
		return ObjectId && (ObjectId == RemovedId ||
			(ObjectId == OwnedBefore && ObjectId != DroppedId && !WorldState.IsItemOwned(ObjectId)));
	};
	if (IsLost(SelectedObjectId, OwnedSelection))
	{
		LoseSelectionLocked();
		PreviousSelectedObjectId = 0;
	}
	else if (IsLost(PreviousSelectedObjectId, OwnedPreviousSelection))
	{
		PreviousSelectedObjectId = 0;
	}
	if (!SelectedObjectId)
	{
		return;
	}
	if (!FindSelectionDescriptionLocked(SelectedObjectId))
	{
		LoseSelectionLocked();
	}
	else if ((Message.ObjectId == SelectedObjectId && std::holds_alternative<AcCore::FCreateObject>(Message.Payload)) ||
		(Event && Event->Type == EInventoryEventType::VendorInfo && !WorldState.GetObjects().count(SelectedObjectId)))
	{
		++SelectionRevision;
	}
}

EAcNativeGameplayResult FAcNativeSessionWorker::RequestSelectionKey(uint32 RetailAction)
{
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::InWorld || !AcCore::IsSelectionKey(RetailAction))
	{
		return EAcNativeGameplayResult::Unavailable;
	}
	return GameplayCommands.Enqueue(FAcNativeSelectionKeyCommand{RetailAction});
}

EAcNativeGameplayResult FAcNativeSessionWorker::RequestFocusAction(EAcNativeFocusAction Action, uint32 AimSourceId,
	bool bHelpsOthers, bool bToGive, TArray<uint32> BehindWall, TOptional<TArray<uint32>> InSight, bool bTakesCaster, uint32 ShownUseId)
{
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::InWorld)
	{
		return EAcNativeGameplayResult::Unavailable;
	}
	return GameplayCommands.Enqueue(
		FAcNativeFocusCommand{Action, AimSourceId, bHelpsOthers, bToGive, bTakesCaster, MoveTemp(BehindWall),
			MoveTemp(InSight), ShownUseId});
}

// Transport thread, under UpdateMutex.
AcCore::FSelectionKeyContext FAcNativeSessionWorker::MakeSelectionContextLocked() const
{
	AcCore::FSelectionKeyContext Context;
	Context.Player = PlayerMovement.GetSnapshot().Position;
	if (!Context.Player.CellId)
	{
		if (const auto PlayerObject = WorldState.GetObjects().find(PlayerId); PlayerObject != WorldState.GetObjects().end())
		{
			Context.Player = PlayerObject->second.Description.Physics.Position;
		}
	}
	Context.Selection = SelectedObjectId;
	Context.bSelectionFromUse = SelectedObjectId && UsePickedId == SelectedObjectId;
	Context.PreviousSelection = PreviousSelectedObjectId;
	Context.IsCorpseOpened = [this](uint32 ObjectId)
	{
		return ExternalContainer.HasCorpseBeenOpened(ObjectId);
	};
	return Context;
}

void FAcNativeSessionWorker::ReturnToTarget(bool bToFriend, uint32 AimSourceId)
{
	FScopeLock Lock(&UpdateMutex);
	HelpStepId = 0;
	const AcCore::ETargetSide Wanted = bToFriend ? AcCore::ETargetSide::Friend : AcCore::ETargetSide::Enemy;
	const uint32 Id = bToFriend ? LastFriendId : LastEnemyId;
	const bool bOnPlayer = bToFriend && SelectedObjectId == PlayerId;
	if (bOnPlayer || AcCore::GetTargetSide(WorldState, SelectedObjectId) == Wanted ||
		AcCore::GetTargetSide(WorldState, Id) != Wanted || ConfirmedCombatDeaths.Contains(Id) ||
		!AcCore::CanReturnTo(WorldState, MakeSelectionContextLocked(), Id, AimSourceId != 0) ||
		(AimSourceId && !AcCore::IsAimTarget(WorldState, AimSourceId, Id, &Salvage)))
	{
		return;
	}
	ChangeSelectionLocked(Id);
}

void FAcNativeSessionWorker::ApplyFocusAction(const FAcNativeFocusCommand& Command, double Now)
{
	const EAcNativeFocusAction Action = Command.Action;
	if (Action == EAcNativeFocusAction::ReturnToFriend || Action == EAcNativeFocusAction::ReturnToEnemy)
	{
		ReturnToTarget(Action == EAcNativeFocusAction::ReturnToFriend, Command.AimSourceId);
		return;
	}
	uint32 UseId = 0;
	{
		FScopeLock Lock(&UpdateMutex);
		AcCore::FSelectionKeyContext Context = MakeSelectionContextLocked();
		std::optional<uint32> Target;
		if (Action == EAcNativeFocusAction::Use)
		{
			Target = FindUsePickLocked(Command.BehindWall, Command.ShownUseId, /*bPressed=*/true, Now);
		}
		else
		{
			const bool bNext = Action == EAcNativeFocusAction::NextTarget || Action == EAcNativeFocusAction::NextLockTarget;
			if (Action == EAcNativeFocusAction::NextLockTarget || Action == EAcNativeFocusAction::PreviousLockTarget)
			{
				Context.Reach = AcNativeLockOnReachMeters;
			}
			if (Command.InSight)
			{
				constexpr double GoesOnSeconds = 3.0;
				Context.bStepsOn = LastTargetStepAt && Now < *LastTargetStepAt + GoesOnSeconds;
				LastTargetStepAt = Now;
				if (!Context.bStepsOn || Action == EAcNativeFocusAction::NearestTarget)
				{
					TargetsSeen.Reset();
				}
				TargetsSeen.Append(*Command.InSight);
				Context.IsInSight = [this](uint32 ObjectId) { return TargetsSeen.Contains(ObjectId); };
			}
			if (LastDefendedAttackTime && Now - *LastDefendedAttackTime < AcNativeRecentAttackerSeconds)
			{
				const uint32 Attacker = AcCore::GetCurrentAttacker(WorldState);
				Context.Attacker = ConfirmedCombatDeaths.Contains(Attacker) ? 0u : Attacker;
			}
			const AcCore::ETargetStep Step = Action == EAcNativeFocusAction::NearestTarget
				? AcCore::ETargetStep::Nearest : bNext ? AcCore::ETargetStep::Next : AcCore::ETargetStep::Previous;
			if (Action == EAcNativeFocusAction::PreviousTarget && !Command.AimSourceId)
			{
				// Back into the one closed by accident; pressed again it steps on as usual.
				Context.JustClosedCorpse = ExternalContainer.FindLeftCorpse(WorldState);
				if (Context.JustClosedCorpse == SelectedObjectId && !UsePickedId)
				{
					Context.JustClosedCorpse = 0;
				}
			}
			const auto StepForStance = [&]()
			{
				return AcCore::FindStanceTarget(WorldState, Step, Context, Command.bHelpsOthers, Command.bTakesCaster);
			};
			const bool bHelps = Command.bHelpsOthers && !Command.AimSourceId &&
				AcCore::GetPlayerCombatMode(WorldState) == AcCore::ECombatMode::Magic;
			if (bHelps && SelectedObjectId != HelpStepId &&
				AcCore::GetTargetSide(WorldState, SelectedObjectId) == AcCore::ETargetSide::Enemy)
			{
				// The enemy of the fight: help starts at the first fellow, not at the next enemy (#10029).
				Context.Selection = 0;
				Target = StepForStance();
				Context.Selection = SelectedObjectId;
			}
			if (!Target || *Target == SelectedObjectId)
			{
				Target = !Command.AimSourceId ? StepForStance()
					: AcCore::FindAimTarget(WorldState, Step, Context, [this, &Command](uint32 ObjectId)
					{
						return Command.bToGive ? AcCore::IsGiveTarget(WorldState, ObjectId)
							: AcCore::IsAimTarget(WorldState, Command.AimSourceId, ObjectId, &Salvage);
					}, /*bFellowsFirst=*/!Command.bToGive);
			}
			HelpStepId = bHelps && Target ? *Target : 0u;
		}
		if (!Target && Command.AimSourceId)
		{
			PostGameplayNotice(Command.bToGive ? TEXT("There is nobody nearby to give that to.")
				: TEXT("There is nothing nearby to use that on."));
		}
		if (!Target || !FindSelectionDescriptionLocked(*Target))
		{
			return;
		}
		if (*Target == Context.JustClosedCorpse)
		{
			ExternalContainer.TakeLeftCorpse();
		}
		constexpr uint32 CorpseDescriptionFlag = 0x2000u;
		const bool bCorpse = (FindSelectionDescriptionLocked(*Target)->DescriptionFlags & CorpseDescriptionFlag) != 0;
		const bool bPlayersPick = SelectedObjectId == *Target && UsePickedId != *Target;
		// A chosen target stays the one to use, but a corpse only until it has been.
		const bool bChosen = Action != EAcNativeFocusAction::Use || (bPlayersPick && !bCorpse);
		const uint32 EnemyBefore = LastEnemyId;
		ChangeSelectionLocked(*Target);
		if (HelpStepId == *Target && EnemyBefore)
		{
			// Passed on the way to a friend: the enemy of the fight is still the one to go back to.
			LastEnemyId = EnemyBefore;
		}
		UsePickedId = bChosen ? 0 : *Target;
		if (Action == EAcNativeFocusAction::Use)
		{
			HoldInventoryLocked();
			UseId = *Target;
			if (bPlayersPick && UseId != FocusUse.ItemId)
			{
				// The player turned to another one on the way.
				ExternalContainer.ForgetOpening(FocusUse.ItemId);
			}
			FocusUseBrokenOffAt.reset();
			FocusUse = {UseId, Now};
		}
	}
	if (UseId)
	{
		SendInventory(FAcNativeInventoryCommand{.Intent = {AcCore::EInventoryIntent::Use, UseId}, .bFocusUse = true}, Now);
	}
}

// Transport thread: the world and the player's movement are this thread's; the selection is UpdateMutex's.
void FAcNativeSessionWorker::ApplySelectionKey(uint32 RetailAction, double Now)
{
	const AcCore::ESelectionKey Key = static_cast<AcCore::ESelectionKey>(RetailAction);
	uint32 UseCorpseId = 0;
	{
		FScopeLock Lock(&UpdateMutex);
		const AcCore::FSelectionKeyContext Context = MakeSelectionContextLocked();
		if (const std::optional<uint32> Target = AcCore::FindSelectionKeyTarget(WorldState, Key, Context))
		{
			ChangeSelectionLocked(*Target && FindSelectionDescriptionLocked(*Target) ? *Target : 0u);
			UsePickedId = 0;
		}
		// Retail's CPlayerSystem::OnAction (0x562BFD / 0x562C4C): after selecting, if the selected object is a
		// corpse, invoke UseObject on it.
		if (AcCore::IsCorpseUseSelectionKey(Key) && SelectedObjectId && !IsInventoryBusyLocked())
		{
			constexpr uint32 CorpseDescriptionFlag = 0x2000u;
			if (const AcCore::FPublicWeenieDesc* Description = FindSelectionDescriptionLocked(SelectedObjectId);
				Description && (Description->DescriptionFlags & CorpseDescriptionFlag) != 0)
			{
				HoldInventoryLocked();
				UseCorpseId = SelectedObjectId;
			}
		}
	}
	if (UseCorpseId)
	{
		SendInventory(FAcNativeInventoryCommand{AcCore::FInventoryIntent{AcCore::EInventoryIntent::Use, UseCorpseId}, 0}, Now);
	}
}

void FAcNativeSessionWorker::ObserveSelectionQueriesLocked(const AcCore::FInboundMessage& Message, double Now)
{
	const bool bSelectionChanged = SelectionQueries.Refresh(WorldState, SelectedObjectId);
	std::optional<float> Health;
	const bool bResponseChanged = SelectionQueries.Observe(Message, PlayerId, Health);
	if (Health)
	{
		if (*Health == 0.0f)
		{
			ConfirmCombatTargetDeathLocked(SelectedObjectId, TEXT("health"), Now);
		}
		else if (ConfirmedCombatDeaths.Remove(SelectedObjectId))
		{
			CombatVictims.Forget(SelectedObjectId);
			bEarlyAutoTargetPending = false;
		}
	}
	const auto* Inventory = std::get_if<AcCore::FInventoryEvent>(&Message.Payload);
	const auto* Stack = Inventory ? std::get_if<AcCore::FStackSizeUpdate>(&Inventory->Payload) : nullptr;
	const bool bTargetChanged = SelectedObjectId && ((Stack && Stack->ItemId == SelectedObjectId) ||
		(Message.ObjectId == SelectedObjectId && std::holds_alternative<AcCore::FQualityDelta>(Message.Payload)));
	if (bSelectionChanged || bResponseChanged || bTargetChanged)
	{
		++SelectionRevision;
	}
}

bool FAcNativeSessionWorker::PumpSelectionQueries(double Now)
{
	// At most two stops and two starts can be pending for the two query channels.
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const uint32 Sequence = LastActionSequence.load() + 1u;
		std::vector<uint8> Message;
		{
			FScopeLock Lock(&UpdateMutex);
			if (SelectionQueries.Refresh(WorldState, SelectedObjectId))
			{
				++SelectionRevision;
			}
			Message = SelectionQueries.TakeAction(Sequence, Now, GetClientRules().HealthQueryInterval);
		}
		if (Message.empty())
		{
			return true;
		}
		if (!SendGameAction(Sequence, std::move(Message)))
		{
			return false;
		}
	}
	return true;
}
