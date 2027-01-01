// === AcBridgeInput: writer-facade command requests ===
// Object/spell/combat/chat/logoff command requests plus the ac.Combat.Toggle
// console command for UAcBridgeInput. Split out of AcBridgeInput.cpp (verbatim).

#include "AcBridgeInput.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeInputLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCore/AcInventoryGameplay.h"
#include "AcCore/AcMotionInterpreter.h"
#include "AcGamepad.h"
#include "AcHudVisibility.h"
#include "AcInventoryDomain.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativePlayerState.h"
#include "AcNativeCommerceCommands.h"
#include "AcNativePlayerState.h"
#include "AcNativeSessionTypes.h"
#include "AcNotificationsDomain.h"
#include "AcServerFeatures.h"
#include "AcTradeDomain.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// Retail's pick-ups go to the pack its inventory window has open (CPlayerSystem::PlaceInBackpack).
static uint32 FindOriginalViewOpenPack(const UWorld* World)
{
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcInventoryDomain* Inventory = Bridge ? Bridge->GetDomain<UAcInventoryDomain>() : nullptr;
	return Inventory ? Inventory->FindOriginalViewOpenPack() : 0u;
}

namespace
{
	// ADR 0024 C1d-A: drive the PRODUCTION combat/peace toggle from the editor console, so the
	// cursor-cert harness's stance stimulus goes through UE's own input writer (single AcInput
	// writer preserved) -> bridge ApplyCombatToggle -> ClientCombatSystem::ToggleCombatMode,
	// with no frida (issue #531). Read-only w.r.t. game logic: it only pulses the same input a
	// keypress would. Optional arg = how many button-writes to hold the toggle (default 6).
	FAutoConsoleCommandWithWorldAndArgs GCombatToggleCmd(
		TEXT("ac.Combat.Toggle"),
		TEXT("ac.Combat.Toggle [frames] -- pulse the combat/peace toggle through the UE input writer."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				const int32 Frames = Args.Num() > 0 ? FCString::Atoi(*Args[0]) : 6;
				UAcBridgeSubsystem* Sub = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
				UAcBridgeInput* Input = Sub ? Sub->GetInputSource() : nullptr;
				if (Input != nullptr)
				{
					const bool bAccepted = Input->RequestCombatToggle(Frames);
					UE_LOG(LogAcBridgeInput, Display,
						TEXT("AC_COMBAT_TOGGLE requested frames=%d accepted=%d"),
						Frames, bAccepted ? 1 : 0);
				}
				else
				{
					UE_LOG(LogAcBridgeInput, Warning,
						TEXT("AC_COMBAT_TOGGLE error=no-input-source"));
				}
			}));
}

void UAcBridgeInput::PublishExamineRequest(uint32 ObjectId)
{
	++ExamineRequestCount;
	LastExamineIid = ObjectId;
	ExamineRequested.Broadcast(ObjectId);
}

bool UAcBridgeInput::IsPlacedInWorld(uint32 ObjectId) const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (PlacedForTest)
	{
		return PlacedForTest(ObjectId);
	}
#endif
	const UAcLobbyDomain* Lobby = NativeLobby.Get();
	return ObjectId != 0u && Lobby && Lobby->IsNativePlaced(ObjectId);
}

bool UAcBridgeInput::HasGamepadWorldTarget() const
{
	const uint32 Target = GetGamepadAimTarget();
	const UAcLobbyDomain* Lobby = NativeLobby.Get();
	return AcGamepad::IsEnabled() && GetLastInputDevice() == EAcInputDevice::Gamepad && Lobby && Target != 0u &&
		Target != Lobby->GetNativePlayerObjectId() && IsPlacedInWorld(Target);
}

bool UAcBridgeInput::KeepsGamepadTarget(uint32 ObjectId) const
{
	return ObjectId != 0u && HasGamepadWorldTarget() && !IsPlacedInWorld(ObjectId);
}

void UAcBridgeInput::SendObjectCommand(uint32 Verb, uint32 ObjectId, bool bOriginalViewToolbarUse)
{
	if (UAcLobbyDomain* Lobby = NativeLobby.Get())
	{
		const auto Select = [this, Lobby, ObjectId]()
		{
			if (KeepsGamepadTarget(ObjectId))
			{
				return;
			}
#if WITH_DEV_AUTOMATION_TESTS
			if (GamepadAimTargetForTest)
			{
				GamepadAimTargetForTest = ObjectId;
			}
#endif
			Lobby->SetNativeSelection(ObjectId);
		};
		if (Verb == AC_USE_VERB_SELECT || Verb == AC_USE_VERB_USE)
		{
			Select();
			if (Verb == AC_USE_VERB_USE && ObjectId != 0)
			{
				PlayerObjectUseRequested.Broadcast(ObjectId);
				RequestNativeObjectUse(ObjectId, bOriginalViewToolbarUse);
			}
		}
		else if (Verb == AC_USE_VERB_EXAMINE)
		{
			if (ObjectId)
			{
				Select();
				const EAcNativeGameplayResult Result = Lobby->RequestNativeAppraise(ObjectId);
				if (Result == EAcNativeGameplayResult::Queued)
				{
					PublishExamineRequest(ObjectId);
				}
				else
				{
					PostNativeInputRefusal(Result == EAcNativeGameplayResult::Busy ?
						NSLOCTEXT("MattekarNativeInput", "AppraiseBusy", "Wait before examining another object.") :
						NSLOCTEXT("MattekarNativeInput", "AppraiseUnavailable", "Enter the world before examining objects."));
				}
			}
		}
		else
		{
			RefuseUnsupportedNativeGameplay();
		}
		return;
	}
	if (ObjectId != 0 && RefuseUnsupportedNativeGameplay())
	{
		return;
	}
	if (Verb == AC_USE_VERB_EXAMINE && ObjectId != 0)
	{
		PublishExamineRequest(ObjectId);
	}
	if (Verb == AC_USE_VERB_USE && ObjectId != 0)
	{
		PlayerObjectUseRequested.Broadcast(ObjectId);
	}
	// ObjectId 0 is valid only for SELECT (deselect on empty-world click).
	if (Writer != nullptr && (ObjectId != 0 || Verb == AC_USE_VERB_SELECT))
	{
		UE_LOG(LogAcBridgeInput, Log, TEXT("object command verb=%u iid=0x%08X"), Verb, ObjectId);
		Writer->RequestObjectCommand(Verb, ObjectId);
	}
}

void UAcBridgeInput::RequestNativeObjectUse(uint32 ObjectId, bool bOriginalViewToolbarUse)
{
	const UWorld* CurrentWorld = World.Get();
	const UAcBridgeSubsystem* Bridge = CurrentWorld ? CurrentWorld->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	if (const UAcLobbyDomain* Lobby = NativeLobby.Get(); Lobby && Lobby->IsNativeOtherPlayer(ObjectId))
	{
		UAcTradeDomain* Trade = Bridge ? Bridge->GetDomain<UAcTradeDomain>() : nullptr;
		if (Trade && AcServerFeatures::IsSupported(Bridge, AcCore::EServerFeature::Trade))
		{
			Trade->RequestOpen(ObjectId);
		}
		return;
	}

	UAcInventoryDomain* Inventory = Bridge ? Bridge->GetInventoryDomain() : nullptr;
	const UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	FAcUiInventoryItem Item;
	if (Model && Model->FindItem(ObjectId, Item))
	{
		// The selected-item shortcut must enter the same target mode as the toolbar's Use button.
		Inventory->UseItem(ObjectId);
		return;
	}

	AcCore::FInventoryIntent Intent{AcCore::EInventoryIntent::Use, ObjectId};
	Intent.OpenPackId = FindOriginalViewOpenPack(CurrentWorld);
	if (bOriginalViewToolbarUse)
	{
		Intent.Presentation = AcCore::EInventoryPresentation::OriginalViewToolbarUse;
	}
	SubmitNativeInventoryIntent(Intent, 0);
}

bool UAcBridgeInput::RequestNativeInventory(const FAcInventoryOperationRequest& Request, bool bMergeFromGround)
{
	using AcCore::EInventoryIntent;
	if (!NativeLobby.IsValid())
	{
		return false;
	}
	AcCore::FInventoryIntent Intent;
	Intent.ItemId = Request.SourceIid;
	Intent.TargetId = Request.TargetIid;
	Intent.DestinationId = Request.DestinationIid;
	Intent.Slot = Request.OrdinalOrWieldLocation;
	Intent.Quantity = Request.Quantity;
	Intent.OpenPackId = FindOriginalViewOpenPack(World.Get());
	switch (Request.Action)
	{
	case AC_INVENTORY_ACTION_USE: Intent.Kind = EInventoryIntent::Use; break;
	case AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET: Intent.Kind = EInventoryIntent::UseOnTarget; break;
	case AC_INVENTORY_ACTION_TAKE_PREFERRED: Intent.Kind = EInventoryIntent::PickUp; break;
	case AC_INVENTORY_ACTION_STOW: Intent.Kind = EInventoryIntent::Stow; break;
	case AC_INVENTORY_ACTION_TAKE_EXACT:
	case AC_INVENTORY_ACTION_STORE_EXACT:
	case AC_INVENTORY_ACTION_MOVE_EXACT: Intent.Kind = EInventoryIntent::Move; break;
	case AC_INVENTORY_ACTION_PLACE_HOOK_EXACT: Intent.Kind = EInventoryIntent::PlaceOnHook; break;
	case AC_INVENTORY_ACTION_EQUIP_AUTOMATIC:
	case AC_INVENTORY_ACTION_EQUIP_EXACT: Intent.Kind = EInventoryIntent::Wield; break;
	case AC_INVENTORY_ACTION_EQUIP_SLOT: Intent.Kind = EInventoryIntent::WieldSlot; break;
	case AC_INVENTORY_ACTION_DROP: Intent.Kind = EInventoryIntent::Drop; break;
	case AC_INVENTORY_ACTION_GIVE: Intent.Kind = EInventoryIntent::Give; break;
	case AC_INVENTORY_ACTION_MERGE:
		Intent.Kind = bMergeFromGround ? EInventoryIntent::MergeFromGround : EInventoryIntent::Merge;
		break;
	case AC_INVENTORY_ACTION_SPLIT_FROM_WORLD:
	case AC_INVENTORY_ACTION_SPLIT: Intent.Kind = EInventoryIntent::SplitToContainer; break;
	case AC_INVENTORY_ACTION_CLOSE_EXTERNAL:
		Intent.Kind = EInventoryIntent::CloseContainer;
		if (AcHudVisibility::IsOriginalViewPresented(World.Get()))
		{
			Intent.Presentation = AcCore::EInventoryPresentation::OriginalViewExternalClose;
		}
		break;
	default:
		RefuseUnsupportedNativeGameplay();
		return false;
	}

	return SubmitNativeInventoryIntent(Intent, Request.RequestId);
}

bool UAcBridgeInput::RequestNativeOpenContainer(uint32 ContainerId, uint64 RequestId)
{
	if (!NativeLobby.IsValid() || ContainerId == 0u)
	{
		return false;
	}
	AcCore::FInventoryIntent Intent{AcCore::EInventoryIntent::Use, ContainerId};
	Intent.OpenPackId = FindOriginalViewOpenPack(World.Get());
	return SubmitNativeInventoryIntent(Intent, RequestId);
}

bool UAcBridgeInput::SubmitNativeInventoryIntent(const AcCore::FInventoryIntent& Intent, uint64 RequestId)
{
	UAcLobbyDomain* Lobby = NativeLobby.Get();
	if (!Lobby)
	{
		return false;
	}
	const EAcNativeGameplayResult Result = Lobby->RequestNativeInventory(Intent, RequestId);
	if (Result == EAcNativeGameplayResult::Queued)
	{
		return true;
	}
	if (Result == EAcNativeGameplayResult::BusyCasting)
	{
		PostNativeInputRefusal(NSLOCTEXT("MattekarNativeInput", "UseBusyCasting", "You're too busy!"));
		return false;
	}
	PostNativeInputRefusal(Result == EAcNativeGameplayResult::Busy ?
		NSLOCTEXT("MattekarNativeInput", "InventoryBusy", "You can only move or use one item at a time.") :
		NSLOCTEXT("MattekarNativeInput", "InventoryUnavailable", "Enter the world before moving or using items."));
	return false;
}

bool UAcBridgeInput::RequestNativeEndowmentCast(uint32 ItemId, uint32 SpellId)
{
	UAcLobbyDomain* Lobby = NativeLobby.Get();
	if (!Lobby || !ItemId || !SpellId)
	{
		return false;
	}
	AcCore::FInventoryIntent Intent;
	Intent.Kind = AcCore::EInventoryIntent::UseEndowment;
	Intent.ItemId = ItemId;
	Intent.EndowmentSpellId = SpellId;
	const EAcNativeGameplayResult Result = Lobby->RequestNativeInventory(Intent, 0);
	if (Result == EAcNativeGameplayResult::Queued)
	{
		return true;
	}
	PostNativeInputRefusal(Result == EAcNativeGameplayResult::Busy ?
		NSLOCTEXT("MattekarNativeInput", "InventoryBusy", "You can only move or use one item at a time.") :
		NSLOCTEXT("MattekarNativeInput", "CastUnavailable", "Enter the world before casting spells."));
	return false;
}

bool UAcBridgeInput::TakeNativeInventoryResult(FAcNativeInventoryResult& Out)
{
	UAcLobbyDomain* Lobby = NativeLobby.Get();
	return Lobby && Lobby->TakeNativeInventoryResult(Out);
}

bool UAcBridgeInput::CopyNativeVendorStage(uint32 Epoch, FAcNativeVendorStageView& InOut) const
{
	const UAcLobbyDomain* Lobby = NativeLobby.Get();
	return Lobby && Lobby->CopyNativeVendorStage(Epoch, InOut);
}

uint64 UAcBridgeInput::EditNativeVendorStage(uint32 Epoch, const FAcNativeVendorStageEdit& Edit)
{
	UAcLobbyDomain* Lobby = NativeLobby.Get();
	return Lobby ? Lobby->EditNativeVendorStage(Epoch, Edit) : 0;
}

bool UAcBridgeInput::RequestNativeVendor(const FAcInventoryOperationRequest& Request, uint64 StageRevision,
	bool bWholeStageSide)
{
	UAcLobbyDomain* Lobby = NativeLobby.Get();
	if (!Lobby)
	{
		return false;
	}
	FAcNativeVendorCommand Command;
	Command.RequestId = Request.RequestId;
	Command.SessionGeneration = Request.VendorSessionGeneration;
	Command.StageRevision = StageRevision;
	Command.bWholeStageSide = bWholeStageSide;
	Command.bSingleItem = !bWholeStageSide;
	Command.Order.VendorId = Request.SourceIid;
	Command.Quote = Request.VendorTotal;
	Command.bClose = Request.Action == AC_INVENTORY_ACTION_VENDOR_CLOSE;
	Command.bSell = (Request.Flags & AC_INVENTORY_REQUEST_VENDOR_SELL) != 0;
	if (!Command.bClose && !Command.bSell)
	{
		Command.Order.CurrencyDataId = Request.VendorCurrencyWcid;
	}
	for (const AcVendorTransactionLine& Line : Request.VendorLines)
	{
		AcCore::FItemProfile& Item = Command.Order.Items.emplace_back();
		Item.ItemId = Line.iid;
		Item.Amount = static_cast<int32>(Line.quantity);
	}
	const EAcNativeGameplayResult Result = Lobby->RequestNativeVendor(Command, Request.PlayerEpoch);
	if (Result != EAcNativeGameplayResult::Queued)
	{
		PostNativeInputRefusal(NSLOCTEXT("MattekarNativeInput", "VendorUnavailable", "The vendor cannot take this request yet."));
	}
	return Result == EAcNativeGameplayResult::Queued;
}

bool UAcBridgeInput::RequestNativeTrade(uint32 Epoch, uint32 SessionGeneration, uint32 Operation, uint32 TargetId, uint32 Sequence)
{
	UAcLobbyDomain* Lobby = NativeLobby.Get();
	return Lobby && Lobby->RequestNativeTrade({Operation, TargetId, SessionGeneration, Sequence}, Epoch) ==
		EAcNativeGameplayResult::Queued;
}

uint32 UAcBridgeInput::GetNativeSelectedObjectId() const
{
	const UAcLobbyDomain* Lobby = NativeLobby.Get();
	uint32 Revision = 0;
	uint32 ObjectId = 0;
	FString Name;
	AcSelectionUse Use{};
	bool bHealthValid = false;
	float HealthFraction = 0.0f;
	AcSelectionMana Mana{};
	uint32 CastFlags = 0;
	if (!Lobby || !Lobby->ReadNativeSelection(Revision, ObjectId, Name, Use,
		bHealthValid, HealthFraction, Mana, CastFlags))
	{
		return 0;
	}
	return ObjectId;
}

void UAcBridgeInput::RequestSelectedNativeItem(bool bPickUp)
{
	const uint32 ObjectId = GetNativeSelectedObjectId();
	if (!ObjectId)
	{
		PostNativeInputRefusal(NSLOCTEXT("MattekarNativeInput", "SelectItem", "Select an item first."));
		return;
	}
	if (UWorld* CurrentWorld = World.Get(); AcHudVisibility::IsOriginalViewPresented(CurrentWorld))
	{
		const UAcBridgeSubsystem* Bridge = CurrentWorld->GetSubsystem<UAcBridgeSubsystem>();
		const UAcInventoryDomain* Inventory = Bridge ? Bridge->GetInventoryDomain() : nullptr;
		if (Inventory && Inventory->HandleRetailStagedVendorShortcut(ObjectId, bPickUp))
		{
			return;
		}
	}
	if (!bPickUp)
	{
		PlayerObjectUseRequested.Broadcast(ObjectId);
		RequestNativeObjectUse(ObjectId);
		return;
	}
	FAcInventoryOperationRequest Request;
	Request.Action = AC_INVENTORY_ACTION_TAKE_PREFERRED;
	Request.SourceIid = ObjectId;
	RequestNativeInventory(Request);
}

void UAcBridgeInput::RequestSelectedNativeShortcut()
{
	UAcLobbyDomain* Lobby = NativeLobby.Get();
	if (!Lobby || !AcLobbyNativePlayerState::RequestPlayerState(*Lobby, {FAcNativeCreateItemShortcut{GetNativeSelectedObjectId(), FindOriginalViewOpenPack(World.Get())}}))
	{
		PostNativeInputRefusal(NSLOCTEXT("MattekarNativeInput", "ShortcutUnavailable", "Your shortcuts can't be changed right now."));
	}
}

bool UAcBridgeInput::RequestAnimationEmote(int64 MotionId)
{
	if (MotionId <= 0 || MotionId > MAX_uint32)
	{
		return false;
	}
	const uint32 Command = static_cast<uint32>(MotionId);
	if (UAcLobbyDomain* Lobby = NativeLobby.Get())
	{
		const EAcNativeGameplayResult Result = Lobby->RequestNativeAnimationEmote(Command);
		if (Result == EAcNativeGameplayResult::Busy)
		{
			PostNativeInputRefusal(NSLOCTEXT("MattekarNativeInput", "EmoteBusy", "Wait a moment before trying that again."));
		}
		return Result == EAcNativeGameplayResult::Queued;
	}
	return Writer && Writer->RequestAnimationEmote(Command);
}

bool UAcBridgeInput::RequestNativeAnimationEmoteAction(FName ActionId)
{
	static const TPair<FName, uint32> Emotes[] = {
		{TEXT("emote.cheer"), AcCore::MotionCommand::Cheer},
		{TEXT("emote.cry"), AcCore::MotionCommand::Cry},
		{TEXT("emote.laugh"), AcCore::MotionCommand::Laugh},
		{TEXT("emote.point"), AcCore::MotionCommand::PointState},
		{TEXT("emote.wave"), AcCore::MotionCommand::Wave},
	};
	for (const TPair<FName, uint32>& Emote : Emotes)
	{
		if (Emote.Key == ActionId)
		{
			RequestAnimationEmote(Emote.Value);
			return true;
		}
	}
	return false;
}

bool UAcBridgeInput::RequestSpellCast(int64 SpellId)
{
	if (UsesNativeGameplayInput())
	{
		return RequestNativeSpellCast(SpellId);
	}
	// Reject the trivially-invalid id here (0 or out of a uint32); the writer + bridge
	// also reject 0, and the client validates whether a nonzero id names a real spell.
	if (Writer == nullptr || SpellId <= 0 || SpellId > MAX_uint32)
	{
		return false;
	}
	return Writer->RequestSpellCast(static_cast<uint32>(SpellId));
}

bool UAcBridgeInput::RequestCombatToggle(int32 Frames)
{
	if (UsesNativeGameplayInput())
	{
		return RequestNativeCombat({EAcNativeCombatInputKind::Toggle});
	}
	if (Writer != nullptr)
	{
		return Writer->RequestCombatToggle(Frames);
	}
	return false;
}

bool UAcBridgeInput::RequestCombatMode(uint32 Mode)
{
	if (!UsesNativeGameplayInput())
	{
		return false;
	}
	FAcNativeCombatInput Request;
	Request.Kind = EAcNativeCombatInputKind::Mode;
	Request.CombatMode = Mode;
	return RequestNativeCombat(Request);
}

bool UAcBridgeInput::RequestSpellSelection(int64 SpellId)
{
	if (RefuseUnsupportedNativeGameplay() || Writer == nullptr || SpellId <= 0 || SpellId > MAX_uint32)
	{
		return false;
	}
	return Writer->RequestSpellSelection(static_cast<uint32>(SpellId));
}

bool UAcBridgeInput::RequestFavoriteSpellCast(int64 SpellId)
{
	if (UsesNativeGameplayInput())
	{
		return RequestNativeSpellCast(SpellId);
	}
	if (Writer == nullptr || SpellId <= 0 || SpellId > MAX_uint32)
	{
		return false;
	}
	return Writer->RequestFavoriteSpellCast(static_cast<uint32>(SpellId));
}

bool UAcBridgeInput::RequestNativeSpellCast(int64 SpellId, uint32 TargetId)
{
#if WITH_DEV_AUTOMATION_TESTS
	if (SpellCastForTest)
	{
		return SpellCastForTest(SpellId, TargetId);
	}
#endif
	if (SpellId <= 0 || SpellId > MAX_uint32)
	{
		PostNativeInputRefusal(NSLOCTEXT("MattekarNativeInput", "CastUnknown", "Choose a learned spell."));
		return false;
	}
	UAcLobbyDomain* Lobby = NativeLobby.Get();
	const EAcNativeGameplayResult Result = Lobby ? Lobby->RequestNativeSpellCast(static_cast<uint32>(SpellId), TargetId) : EAcNativeGameplayResult::Unavailable;
	if (Result == EAcNativeGameplayResult::Queued)
	{
		return true;
	}
	PostNativeInputRefusal(Result == EAcNativeGameplayResult::Busy ?
		NSLOCTEXT("MattekarNativeInput", "CastBusy", "Wait before sending another spell.") :
		NSLOCTEXT("MattekarNativeInput", "CastUnavailable", "Enter the world before casting spells."));
	return false;
}

bool UAcBridgeInput::RequestAttackPower(float Power)
{
	if (UsesNativeGameplayInput())
	{
		if (!FMath::IsFinite(Power) || Power < 0.0f || Power > 1.0f)
		{
			return false;
		}
		if (!RequestNativeCombat({EAcNativeCombatInputKind::Power, 0, Power}))
		{
			return false;
		}
		// Moved some other way while a gamepad holds an attack: its next step goes on from there.
		GamepadAttackPower = Power;
		bGamepadSetPower = IsGamepadAttackHeld();
		return true;
	}
	return Writer != nullptr && FMath::IsFinite(Power) && Power >= 0.0f && Power <= 1.0f &&
		Writer->RequestAttackPower(Power);
}

void UAcBridgeInput::SetCombatAttackHeld(int32 Height, bool bHeld)
{
	SetAttackSourceHeld(bRequestedAttackHeld, Height, bHeld);
}

bool UAcBridgeInput::RequestNativeCombat(const FAcNativeCombatInput& Input)
{
#if WITH_DEV_AUTOMATION_TESTS
	if (CombatForTest)
	{
		return CombatForTest(Input);
	}
#endif
	UAcLobbyDomain* Lobby = NativeLobby.Get();
	const EAcNativeGameplayResult Result = Lobby ? Lobby->RequestNativeCombat(Input) :
		EAcNativeGameplayResult::Unavailable;
	if (Result == EAcNativeGameplayResult::Queued)
	{
		return true;
	}
	if (Input.Kind != EAcNativeCombatInputKind::Cancel && Input.Kind != EAcNativeCombatInputKind::Release)
	{
		PostNativeInputRefusal(Result == EAcNativeGameplayResult::Busy ?
			NSLOCTEXT("MattekarNativeInput", "CombatBusy", "Wait before sending another combat request.") :
			NSLOCTEXT("MattekarNativeInput", "CombatUnavailable", "Enter the world before requesting combat."));
	}
	return false;
}

static bool FindNativeMovementAction(FName ActionId, EAcNativeMovementAction& OutAction)
{
	static const TPair<FName, EAcNativeMovementAction> Actions[] = {
		{TEXT("move.autorun"), EAcNativeMovementAction::ToggleAutorun},
		{TEXT("move.stop"), EAcNativeMovementAction::Stop},
		{TEXT("combat.sit"), EAcNativeMovementAction::ToggleSit},
		{TEXT("posture.ready"), EAcNativeMovementAction::Ready},
		{TEXT("posture.crouch"), EAcNativeMovementAction::Crouch},
		{TEXT("posture.sleep"), EAcNativeMovementAction::Sleep},
	};
	for (const TPair<FName, EAcNativeMovementAction>& Action : Actions)
	{
		if (Action.Key == ActionId)
		{
			OutAction = Action.Value;
			return true;
		}
	}
	return false;
}

bool UAcBridgeInput::RequestNativeMovementAction(FName ActionId)
{
	EAcNativeMovementAction Action = EAcNativeMovementAction::Stop;
	if (!FindNativeMovementAction(ActionId, Action))
	{
		return false;
	}
	UAcLobbyDomain* Lobby = NativeLobby.Get();
	const EAcNativeGameplayResult Result = Lobby ? Lobby->RequestNativeMovementAction(Action) :
		EAcNativeGameplayResult::Unavailable;
	if (Result != EAcNativeGameplayResult::Queued)
	{
		PostNativeInputRefusal(Result == EAcNativeGameplayResult::Busy ?
			NSLOCTEXT("MattekarNativeInput", "MovementBusy", "Wait a moment before trying that again.") :
			NSLOCTEXT("MattekarNativeInput", "MovementUnavailable", "Enter the world before moving."));
	}
	return true;
}

void UAcBridgeInput::RequestNativeSelectionKey(uint32 RetailAction)
{
	UAcLobbyDomain* Lobby = NativeLobby.Get();
	const EAcNativeGameplayResult Result = Lobby ? Lobby->RequestNativeSelectionKey(RetailAction) :
		EAcNativeGameplayResult::Unavailable;
	if (Result != EAcNativeGameplayResult::Queued)
	{
		PostNativeInputRefusal(Result == EAcNativeGameplayResult::Busy ?
			NSLOCTEXT("MattekarNativeInput", "SelectionBusy", "Wait a moment before selecting again.") :
			NSLOCTEXT("MattekarNativeInput", "SelectionUnavailable", "Enter the world before selecting."));
	}
}

void UAcBridgeInput::SetAttackSourceHeld(bool& bOutSourceHeld, int32 Height, bool bHeld)
{
	// #3698: the attack keys and the requests (the combat bar's buttons, tools) each hold the attack; it goes on
	// the last release of either.
	const bool bPreviouslyHeld = bRequestedAttackHeld || bAttackKeyHeld || bDecalAttackHeld;
	if (bHeld)
	{
		if (Height < AC_ATK_HEIGHT_HIGH || Height > AC_ATK_HEIGHT_LOW)
		{
			return;
		}
		CombatAttackHeight = static_cast<uint32>(Height);
	}
	bOutSourceHeld = bHeld;
	if (UsesNativeGameplayInput())
	{
		const bool bNowHeld = bRequestedAttackHeld || bAttackKeyHeld || bDecalAttackHeld;
		if (bNowHeld != bPreviouslyHeld)
		{
			RequestNativeCombat({bNowHeld ? EAcNativeCombatInputKind::Press : EAcNativeCombatInputKind::Release,
				CombatAttackHeight});
		}
		return;
	}
	if (bRequestedAttackHeld || bAttackKeyHeld)
	{
		ButtonMask |= AC_IN_ATTACK;
	}
	else
	{
		ButtonMask &= ~AC_IN_ATTACK;
	}
}

void UAcBridgeInput::SetCombatMode(EAcInputCombatModes Mode)
{
	const bool bWasMeleeOrMissile = EnumHasAnyFlags(CurrentCombatMode, EAcInputCombatModes::MeleeOrMissile);
	CurrentCombatMode = Mode;
	if (!bWasMeleeOrMissile && EnumHasAnyFlags(Mode, EAcInputCombatModes::MeleeOrMissile) &&
		GamepadAttackHeight != AC_ATK_HEIGHT_MEDIUM)
	{
		// A height the pad chose is the last fight's, and the bar still shows it. One chosen since with the keys or the
		// bar stays, and so does that of an attack already held.
		const bool bHeld = bRequestedAttackHeld || bAttackKeyHeld || bDecalAttackHeld;
		const bool bPadHeight = AcGamepad::IsEnabled() && CombatAttackHeight == GamepadAttackHeight && !bHeld;
		GamepadAttackHeight = AC_ATK_HEIGHT_MEDIUM;
		if (bPadHeight)
		{
			CombatAttackHeight = AC_ATK_HEIGHT_MEDIUM;
			RequestNativeCombat({EAcNativeCombatInputKind::Height, AC_ATK_HEIGHT_MEDIUM});
		}
	}
	if (bWasMeleeOrMissile && !EnumHasAnyFlags(Mode, EAcInputCombatModes::MeleeOrMissile))
	{
		// Leaving melee and missile (out of world too) lets go of any attack still held.
		SetAttackSourceHeld(bAttackKeyHeld, AC_ATK_HEIGHT_MEDIUM, false);
		SetAttackSourceHeld(bRequestedAttackHeld, AC_ATK_HEIGHT_MEDIUM, false);
		SetAttackSourceHeld(bDecalAttackHeld, AC_ATK_HEIGHT_MEDIUM, false);
		for (TSet<int32>::TIterator It(ActiveDecalBindings); It; ++It)
		{
			if (AcInputActionCatalog::AttackHeightOfAction(DecalBindings[*It].ActionId) != 0)
			{
				It.RemoveCurrent();
			}
		}
	}
}

bool UAcBridgeInput::RequestChatCommand(const FString& Command, uint32 RecipientId)
{
	if (UAcLobbyDomain* Lobby = NativeLobby.Get())
	{
		switch (Lobby->RequestNativeChatCommand(Command, RecipientId))
		{
		case EAcNativeGameplayResult::Queued:
			return true;
		case EAcNativeGameplayResult::Unsupported:
			PostNativeInputRefusal(NSLOCTEXT("MattekarNativeInput", "UnsupportedChat",
				"That chat command is unavailable in the native client."));
			break;
		case EAcNativeGameplayResult::InvalidText:
			PostNativeInputRefusal(NSLOCTEXT("MattekarNativeInput", "InvalidChat",
				"That can't be sent: it is empty or too long, or has a character the game's chat cannot carry."));
			break;
		case EAcNativeGameplayResult::Busy:
			PostNativeInputRefusal(NSLOCTEXT("MattekarNativeInput", "ChatBusy",
				"Chat is busy. Try again in a moment."));
			break;
		case EAcNativeGameplayResult::Unavailable:
			PostNativeInputRefusal(NSLOCTEXT("MattekarNativeInput", "ChatUnavailable",
				"Enter the world before sending chat."));
			break;
		case EAcNativeGameplayResult::ChatRoomUnavailable:
			PostNativeInputRefusal(NSLOCTEXT("MattekarNativeInput", "ChatRoomUnavailable",
				"That chat room is unavailable."));
			break;
		}
		return false;
	}
	return Writer != nullptr && Writer->RequestChatCommand(Command);
}

bool UAcBridgeInput::RequestChatLinkClick(uint32 Id, const FString& Text)
{
	// The retail backend's links are the retail client's own; only the native sidecar takes a click from here.
	UAcLobbyDomain* Lobby = NativeLobby.Get();
	return Lobby && Lobby->RequestNativeChatLinkClick(Id, Text);
}

bool UAcBridgeInput::RequestChatCoordinateClick(double NorthSouth, double EastWest)
{
	UAcLobbyDomain* Lobby = NativeLobby.Get();
	return Lobby && Lobby->RequestNativeChatCoordinateClick(NorthSouth, EastWest);
}

bool UAcBridgeInput::RefuseUnsupportedNativeGameplay()
{
	const UAcLobbyDomain* Lobby = NativeLobby.Get();
	if (!Lobby)
	{
		return false;
	}
	if (Lobby->GetPhase() == EAcLobbyPhase::NativeInWorld)
	{
		PostNativeInputRefusal(NSLOCTEXT("MattekarNativeInput", "UnsupportedAction",
			"That action is unavailable in the native client."));
	}
	return true;
}

void UAcBridgeInput::PostNativeInputRefusal(const FText& Message) const
{
	if (UWorld* CurrentWorld = World.Get())
	{
		if (const UAcBridgeSubsystem* Bridge = CurrentWorld->GetSubsystem<UAcBridgeSubsystem>())
		{
			if (UAcNotificationsDomain* Notifications = Bridge->GetDomain<UAcNotificationsDomain>())
			{
				Notifications->Post(Message, EAcNotificationSeverity::Warning);
			}
		}
	}
	UE_LOG(LogAcBridgeInput, Log, TEXT("%s"), *Message.ToString());
}

void UAcBridgeInput::GetNativeGameplayStatusForDiagnostics(int32& OutPendingCommands, uint32& OutLastActionSequence,
	bool& bOutCoreMovement, float& OutLastServerDistance, float& OutMaximumServerDistance, uint32& OutForceCorrections) const
{
	const UAcLobbyDomain* Lobby = NativeLobby.Get();
	const FAcNativeGameplayStatus Status = Lobby ? Lobby->GetNativeGameplayStatus() : FAcNativeGameplayStatus{};
	OutPendingCommands = Status.PendingCommands;
	OutLastActionSequence = Status.LastActionSequence;
	bOutCoreMovement = Status.bCoreMovement;
	OutLastServerDistance = Status.LastServerDistance;
	OutMaximumServerDistance = Status.MaximumServerDistance;
	OutForceCorrections = Status.ForceCorrections;
}

bool UAcBridgeInput::RequestLogoff()
{
	if (UAcLobbyDomain* Lobby = NativeLobby.Get())
	{
		return Lobby->RequestNativeCharacterLogoff();
	}
	if (Writer == nullptr)
	{
		return false;
	}
	UE_LOG(LogAcBridgeInput, Log, TEXT("logoff requested -> character select"));
	return Writer->RequestLogoff();
}

bool UAcBridgeInput::PublishLegacyViewControl(bool bConsumerReady,
	bool bRequested, uint32 RequestSeq, bool bHideClientUi)
{
	if (Writer == nullptr || (!Writer->IsConnected() && !Writer->EnsureOpen()))
	{
		return false;
	}
	return Writer->WriteLegacyViewControl(bConsumerReady, bRequested, RequestSeq, bHideClientUi);
}

bool UAcBridgeInput::PublishClientDisplaySize(uint32 Width, uint32 Height)
{
	if (Writer == nullptr || (!Writer->IsConnected() && !Writer->EnsureOpen()))
	{
		return false;
	}
	return Writer->WriteClientDisplayRequest(Width, Height);
}

bool UAcBridgeInput::PublishRetailCameraRequest(bool bEnabled, uint32 CellId, const float Origin[3],
	const float Rotation[4], float VerticalFov)
{
	if (Writer == nullptr || (!Writer->IsConnected() && !Writer->EnsureOpen()))
	{
		return false;
	}
	return Writer->WriteRetailCameraRequest(bEnabled, CellId, Origin, Rotation, VerticalFov);
}

void UAcBridgeInput::PublishStreamReady(uint32 Landblock)
{
	if (Writer == nullptr)
	{
		return;
	}
	if (!Writer->IsConnected() && !Writer->EnsureOpen())
	{
		return;
	}
	Writer->RequestReady(Landblock);
}

bool UAcBridgeInput::SetFastPortal(bool bEnabled)
{
	if (Writer == nullptr || (!Writer->IsConnected() && !Writer->EnsureOpen()))
	{
		return false;
	}
	return Writer->SetFastPortal(bEnabled);
}
