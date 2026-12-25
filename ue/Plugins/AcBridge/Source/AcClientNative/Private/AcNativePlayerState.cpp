#include "AcNativePlayerState.h"
#include "AcNativeSession.h"
#include "AcNativeSessionWorker.h"
#include "AcNativeSpellbook.h"
#include "AcCore/AcCombatGameplay.h"
#include "AcCore/AcItemNames.h"
#include "AcCore/AcUiLayoutState.h"

#include "Containers/Set.h"
#include "Misc/ScopeLock.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcNativeDecalChannel.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#endif

#include <algorithm>

bool FAcNativeSessionWorker::CopyCombatBar(uint32& InOutRevision, uint32& OutMode, AcCombatBar& Out,
	FAcNativeSpellFavorites& OutFavorites) const
{
	FScopeLock Lock(&UpdateMutex);
	if (CombatRevision == InOutRevision || Update.Phase != EAcNativeSessionPhase::InWorld)
	{
		return false;
	}
	InOutRevision = CombatRevision;
	OutMode = PublishedCombatMode;
	Out = PublishedCombatBar;
	OutFavorites = {};
	OutFavorites.bReady = PlayerState && OutMode == static_cast<uint32>(AcCore::ECombatMode::Magic);
	if (OutFavorites.bReady)
	{
		if (const auto Spell = SpellDat.Spells.find(ObservedEndowment.SpellId); Spell != SpellDat.Spells.end())
		{
			OutFavorites.EndowmentItemId = ObservedEndowment.ItemId;
			OutFavorites.Endowment = {ObservedEndowment.SpellId, Spell->second, false};
		}
	}
	OutFavorites.bKnown = PlayerState.has_value();
	if (PlayerState)
	{
		const auto& Bars = PlayerState->GetOptions().SpellFavorites;
		for (int32 Bar = 0; Bar < AcCore::SpellFavoriteBarCount; ++Bar)
		{
			for (uint32 SpellId : Bars[Bar])
			{
				const auto Spell = SpellDat.Spells.find(SpellId);
				OutFavorites.Bars[Bar].Add({SpellId, Spell != SpellDat.Spells.end() ? Spell->second : AcCore::FSpellBase{}});
			}
		}
	}
	return true;
}

void FAcNativeSessionWorker::ObserveSpellEndowment()
{
	if (PublishedCombatMode != static_cast<uint32>(AcCore::ECombatMode::Magic))
	{
		return;
	}
	const AcCore::FWieldedSpellEndowment Endowment = AcCore::FindWieldedSpellEndowment(WorldState);
	if (Endowment.ItemId != ObservedEndowment.ItemId || Endowment.SpellId != ObservedEndowment.SpellId)
	{
		ObservedEndowment = Endowment;
		++CombatRevision;
	}
}


void FAcNativeSessionWorker::ObservePlayerState(const AcCore::FInboundMessage& Message)
{
	if (!PlayerId || (Message.ObjectId && Message.ObjectId != PlayerId))
	{
		return;
	}
	if (const auto* Description = std::get_if<AcCore::FPlayerDescription>(&Message.Payload))
	{
		PlayerState.emplace(Description->Options);
		++PlayerStateRevision;
		++PlayerDescriptionRevision;
		++OptionRevision;
		++MagicRevision;
		++CombatRevision;
		return;
	}
	const auto* Magic = std::get_if<AcCore::FMagicCombatEvent>(&Message.Payload);
	if (!Magic)
	{
		return;
	}
	using AcCore::EMagicCombatEventType;
	switch (Magic->Type)
	{
	case EMagicCombatEventType::UpdateSpell:
	case EMagicCombatEventType::UpdateEnchantment:
	case EMagicCombatEventType::RemoveEnchantment:
	case EMagicCombatEventType::UpdateMultipleEnchantments:
	case EMagicCombatEventType::RemoveMultipleEnchantments:
	case EMagicCombatEventType::PurgeEnchantments:
	case EMagicCombatEventType::DispelEnchantment:
	case EMagicCombatEventType::DispelMultipleEnchantments:
	case EMagicCombatEventType::PurgeBadEnchantments:
		++MagicRevision;
		break;
	case EMagicCombatEventType::RemoveSpell:
	{
		++MagicRevision;
		const uint32 SpellId = std::get<AcCore::FSpellbookChange>(Magic->Payload).SpellId;
		for (int32 Bar = 0; Bar < AcCore::SpellFavoriteBarCount; ++Bar)
		{
			if (PlayerState && PlayerState->RemoveSpellFavorite(Bar, SpellId))
			{
				++CombatRevision;
			}
		}
		break;
	}
	default:
		break;
	}
}

bool FAcNativeSessionWorker::IsPlayerOptionEnabled(uint32 OptionId) const
{
	return PlayerState && (AcCore::GetPlayerOptionBits(PlayerState->GetOptions()) & (uint64{1} << OptionId)) != 0;
}

bool FAcNativeSession::CopyComponents(TArray<FAcNativeComponentDefinition>& Out) const
{
	return Worker && Worker->CopyComponents(Out);
}

bool FAcNativeSessionWorker::CopyComponents(TArray<FAcNativeComponentDefinition>& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || !bSpellDatReady)
	{
		return false;
	}
	Out.Reset();
	TSet<uint32> SeenClasses;
	for (const auto& [Id, ClassId] : SpellDat.ComponentClasses)
	{
		const auto Component = SpellDat.Components.find(Id);
		if (ClassId && Component != SpellDat.Components.end() && !Component->second.Name.empty() &&
			!SeenClasses.Contains(ClassId))
		{
			SeenClasses.Add(ClassId);
			// Desired levels identify the purchasable item, whose class is listed by the formula component.
			Out.Add({ClassId, ANSI_TO_TCHAR(Component->second.Name.c_str())});
		}
	}
	Out.Sort([](const FAcNativeComponentDefinition& Left, const FAcNativeComponentDefinition& Right)
	{
		return Left.Name.Compare(Right.Name) < 0;
	});
	return true;
}

bool FAcNativeSession::CopyPlayerState(uint32& InOutRevision, FAcNativePlayerState& Out) const
{
	return Worker && Worker->CopyPlayerState(InOutRevision, Out);
}

EAcNativeGameplayResult FAcNativeSession::RequestPlayerState(const FAcNativePlayerStateCommand& Command)
{
	return Worker ? Worker->RequestPlayerState(Command) : EAcNativeGameplayResult::Unavailable;
}

bool FAcNativeSessionWorker::CopyPlayerState(uint32& InOutRevision, FAcNativePlayerState& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || !PlayerState || InOutRevision == PlayerStateRevision)
	{
		return false;
	}

	const AcCore::FPlayerDescriptionOptions& Options = PlayerState->GetOptions();
	Out = {};
	Out.PlayerId = Update.ActiveCharacterId;
	Out.OptionBits = AcCore::GetPlayerOptionBits(Options);
	Out.OptionRevision = OptionRevision;
	Out.SpellbookFilters = Options.SpellbookFilters;
	for (const AcCore::FPlayerDescriptionShortcut& Shortcut : Options.WireShortcuts)
	{
		Out.Shortcuts.Add(Shortcut);
	}
	for (const auto& [ComponentId, Level] : Options.DesiredComponents.Entries)
	{
		Out.DesiredComponents.Add(ComponentId, Level);
	}
	Out.DescriptionRevision = PlayerDescriptionRevision;
	Out.GameplayOptions = Options.GameplayOptions;
	Out.bUiLocked = AcCore::IsUiLocked(Options);
	Out.WorldName = WorldState.GetWorldName();
	InOutRevision = PlayerStateRevision;
	return true;
}

EAcNativeGameplayResult FAcNativeSessionWorker::RequestPlayerState(const FAcNativePlayerStateCommand& Command)
{
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::InWorld || !PlayerState)
	{
		return EAcNativeGameplayResult::Unavailable;
	}
	return GameplayCommands.Enqueue(Command);
}

void FAcNativeSessionWorker::SendPlayerStateAction(const AcCore::FPlayerStateAction& Action)
{
	const uint32 Sequence = LastActionSequence.load() + 1u;
	std::vector<uint8> Bytes = AcCore::EncodePlayerStateAction(Sequence, Action);
	if (!Bytes.empty() && Send(GameQueue, std::move(Bytes)))
	{
		LastActionSequence.store(Sequence);
	}
}

static void AppendPlayerStateAction(std::vector<AcCore::FPlayerStateAction>& Actions,
	std::optional<AcCore::FPlayerStateAction> Action)
{
	if (Action)
	{
		Actions.emplace_back(std::move(*Action));
	}
}

static void AppendPlayerStateActions(std::vector<AcCore::FPlayerStateAction>& Actions,
	std::vector<AcCore::FPlayerStateAction> NewActions)
{
	for (AcCore::FPlayerStateAction& Action : NewActions)
	{
		Actions.emplace_back(std::move(Action));
	}
}

static std::vector<AcCore::FPlayerStateAction> EditNativeShortcut(AcCore::FPlayerStateActions& State,
	const AcCore::FShadowState& World, const FAcNativeShortcutEdit& Edit)
{
	const auto& Shortcuts = State.GetOptions().WireShortcuts;
	const auto FindSlot = [&Shortcuts](int32 Slot)
	{
		return std::find_if(Shortcuts.begin(), Shortcuts.end(),
			[Slot](const AcCore::FPlayerDescriptionShortcut& Entry) { return Entry.Slot == Slot; });
	};
	const auto Target = FindSlot(Edit.Slot);
	const bool bMainPack = Edit.ObjectId != 0u && Edit.ObjectId == World.GetPlayerId();
	if (Edit.Slot < 0 || Edit.Slot >= AcCore::ItemShortcutSlotCount || Edit.Slot == Edit.SourceSlot ||
		(Target != Shortcuts.end() && Target->SpellId != 0) ||
		(!bMainPack && (!World.IsItemOwned(Edit.ObjectId) || World.GetObjects().count(Edit.ObjectId) == 0)))
	{
		return {};
	}
	AcCore::FShortcutItem Item;
	Item.ObjectId = Edit.ObjectId;
	Item.bResolved = true;
	Item.bOwned = true;
	Item.bOwnedForEligibility = true;
	if (Edit.SourceSlot == INDEX_NONE)
	{
		return State.DropItemShortcut(Item, Edit.Slot, AcCore::EShortcutDropSource::Inventory).Actions;
	}
	const auto Source = FindSlot(Edit.SourceSlot);
	if (Source == Shortcuts.end() || Source->ObjectId != Edit.ObjectId || Source->SpellId != 0)
	{
		return {};
	}
	std::vector<AcCore::FPlayerStateAction> Actions;
	AppendPlayerStateAction(Actions, State.RemoveItemShortcut(Edit.SourceSlot));
	AppendPlayerStateActions(Actions, State.DropItemShortcut(Item, Edit.Slot,
		AcCore::EShortcutDropSource::ToolbarAlias, Edit.SourceSlot).Actions);
	return Actions;
}

static std::vector<AcCore::FPlayerStateAction> EditNativeFavorite(AcCore::FPlayerStateActions& PlayerActions,
	const FAcNativeFavoriteEdit& Edit)
{
	if (!Edit.SpellId || Edit.Bar < 0 || Edit.Bar >= AcCore::SpellFavoriteBarCount)
	{
		return {};
	}
	if (Edit.ReplacedId)
	{
		return PlayerActions.ReplaceSpellFavorite(Edit.Bar, Edit.SpellId, Edit.ReplacedId);
	}
	std::vector<AcCore::FPlayerStateAction> Actions = PlayerActions.AddSpellFavorite(
		Edit.Bar, Edit.SpellId, Edit.Position, Edit.bForce);
	if (Edit.SourceBar != Edit.Bar)
	{
		// An existing destination still satisfies a cross-bar move.
		AppendPlayerStateAction(Actions, PlayerActions.RemoveSpellFavorite(Edit.SourceBar, Edit.SpellId));
	}
	return Actions;
}

static FString ShortcutRefusalText(AcCore::EShortcutRefusal Refusal, const FString& Name)
{
	using AcCore::EShortcutRefusal;
	switch (Refusal)
	{
	case EShortcutRefusal::MissingObject: return TEXT("Select an item first.");
	case EShortcutRefusal::IneligibleObject: return FString::Printf(TEXT("You cannot make a shortcut to the %s"), *Name);
	case EShortcutRefusal::NotCarrying: return FString::Printf(TEXT("You are not carrying the %s"), *Name);
	case EShortcutRefusal::AlreadyShortcut: return FString::Printf(TEXT("There is already a shortcut to the %s"), *Name);
	case EShortcutRefusal::NoFreeSlot: return TEXT("There are no free shortcut slots");
	default: return {};
	}
}

void FAcNativeSessionWorker::CreateItemShortcut(uint32 ObjectId, TOptional<double> PickupTime, uint32 OpenPackId)
{
	AcCore::FShortcutChange Change;
	FString Name;
	bool bInventoryBusy = false;
	bool bPickUp = false;
	{
		FScopeLock Lock(&UpdateMutex);
		if (!PlayerState || bCloseRequested.load())
		{
			return;
		}
		AcCore::FShortcutItem Item{};
		Item.ObjectId = ObjectId;
		const auto Object = WorldState.GetObjects().find(ObjectId);
		if (Object != WorldState.GetObjects().end())
		{
			const AcCore::FPublicWeenieDesc& Description = Object->second.Description.Weenie;
			Name = UTF8_TO_TCHAR(AcCore::FormatItemDisplayName(Description).c_str());
			Item.bResolved = true;
			Item.bOwned = WorldState.IsItemOwned(ObjectId);
			constexpr uint32 PlayerFlag = 1u << 3;
			Item.bOwnedForEligibility = (Description.DescriptionFlags & PlayerFlag) != 0;
			Item.PublicFlags = Description.DescriptionFlags;
			Item.ItemType = Description.ItemType;
			const auto Placement = WorldState.GetItems().find(ObjectId);
			Item.ContainerId = Placement == WorldState.GetItems().end() ? Description.ContainerId : Placement->second.ParentId;
			Item.ActiveVendorId = Vendor.Id;
		}
		if (Item.bResolved && !Item.bOwned && PickupTime.IsSet())
		{
			Change.Refusal = PlayerState->CheckItemShortcutPickup(Item);
			if (Change.Refusal == AcCore::EShortcutRefusal::None)
			{
				bInventoryBusy = IsInventoryBusyLocked();
				bPickUp = !bInventoryBusy;
				if (bPickUp)
				{
					HoldInventoryLocked();
					bCreateShortcutAfterPickup = true;
				}
			}
		}
		else
		{
			Change = PlayerState->CreateItemShortcut(Item);
			if (!Change.Actions.empty())
			{
				++PlayerStateRevision;
			}
		}
	}
	if (bPickUp)
	{
		AcCore::FInventoryIntent Intent{};
		Intent.Kind = AcCore::EInventoryIntent::PickUp;
		Intent.ItemId = ObjectId;
		Intent.OpenPackId = OpenPackId;
		SendInventory({Intent, 0}, PickupTime.GetValue());
	}
	else if (bInventoryBusy)
	{
		PostGameplayNotice(TEXT("Wait for the current item action to finish."));
	}
	else if (Change.Refusal != AcCore::EShortcutRefusal::None)
	{
		PostGameplayNotice(*ShortcutRefusalText(Change.Refusal, Name), false);
	}
	else if (!Change.Actions.empty())
	{
		SendPlayerStateAction(Change.Actions.front());
	}
}

static bool StoreNativeWindowMove(AcCore::FPlayerDescriptionGameplayOptions& Options, const FAcNativeWindowMove& Move)
{
	bool bStored = false;
	if (Move.Width > 0 && Move.Height > 0)
	{
		bStored |= AcCore::SetUiWindowSize(Options, Move.WindowId, Move.Width, Move.Height);
	}
	bStored |= AcCore::SetUiWindowPosition(Options, Move.WindowId, Move.X, Move.Y);
	return bStored;
}

void FAcNativeSessionWorker::ApplyPlayerState(const FAcNativePlayerStateCommand& Command, double Now)
{
	if (const FAcNativeCreateItemShortcut* Create = std::get_if<FAcNativeCreateItemShortcut>(&Command.Edit))
	{
		CreateItemShortcut(Create->ObjectId, Now, Create->OpenPackId);
		return;
	}
	std::vector<AcCore::FPlayerStateAction> Actions;
	{
		FScopeLock Lock(&UpdateMutex);
		if (!PlayerState)
		{
			return;
		}
		if (const auto* Visibility = std::get_if<FAcNativeWindowVisibility>(&Command.Edit))
		{
			// Only remembered: a toggle writes nothing to the module (re/wire/ui-layout-state.md); the logoff stores it.
			KeptWindowsKnown = Visibility->KnownMask;
			KeptWindowsShown = Visibility->ShownMask & Visibility->KnownMask;
			return;
		}
		AcCore::FPlayerStateActions& PlayerActions = *PlayerState;
		if (const auto* Options = std::get_if<FAcNativeOptionEdits>(&Command.Edit))
		{
			const bool bSharedExperience = IsPlayerOptionEnabled(AC_PLAYER_OPTION_FELLOWSHIP_SHARE_XP);
		const bool bChatPage = Options->Page == EAcNativeOptionPage::Chat;
		if (Options->Preview == EAcNativeOptionPreview::Reset)
		{
			if (bChatPage)
			{
				PlayerActions.ResetChatOptionPreview();
			}
			else
			{
				AppendPlayerStateActions(Actions, PlayerActions.ResetPlayerOptionPreview(Now));
			}
		}
		else if (Options->Preview == EAcNativeOptionPreview::Apply)
		{
			if (bChatPage)
			{
				PlayerActions.CommitChatOptionPreview(Now);
			}
			else
			{
				PlayerActions.CommitPlayerOptionPreview(Now);
			}
		}
		for (const AcCore::FPlayerOptionChange& Option : Options->Options)
			{
			AppendPlayerStateActions(Actions, Options->Preview == EAcNativeOptionPreview::Update
				? PlayerActions.PreviewPlayerOption(Option.OptionId, Option.WireEnabled != 0, Now)
				: PlayerActions.SetPlayerOption(Option.OptionId, Option.WireEnabled != 0, Now));
			}
			++OptionRevision;
			if (bSharedExperience != IsPlayerOptionEnabled(AC_PLAYER_OPTION_FELLOWSHIP_SHARE_XP))
			{
				++SocialRevision;
			}
			if (Options->bSave)
			{
				AppendPlayerStateAction(Actions, PlayerActions.FlushOptions());
			}
		}
		else if (std::holds_alternative<FAcNativeToggleUiLock>(Command.Edit))
		{
			constexpr uint32 UiLockOption = 51u;
			AppendPlayerStateActions(Actions,
				PlayerActions.SetPlayerOption(UiLockOption, !IsPlayerOptionEnabled(UiLockOption), Now));
			++OptionRevision;
		}
		else if (const auto* Shortcut = std::get_if<FAcNativeShortcutEdit>(&Command.Edit))
		{
			Actions = EditNativeShortcut(PlayerActions, WorldState, *Shortcut);
		}
		else if (const auto* Removal = std::get_if<AcCore::FRemoveItemShortcut>(&Command.Edit))
		{
			AppendPlayerStateAction(Actions, PlayerActions.RemoveItemShortcut(Removal->Slot));
		}
		else if (const auto* Favorite = std::get_if<FAcNativeFavoriteEdit>(&Command.Edit))
		{
			Actions = EditNativeFavorite(PlayerActions, *Favorite);
			if (!Actions.empty())
			{
				++CombatRevision;
			}
		}
		else if (const auto* FavoriteRemoval = std::get_if<AcCore::FRemoveSpellFavorite>(&Command.Edit))
		{
			AppendPlayerStateAction(Actions, PlayerActions.RemoveSpellFavorite(FavoriteRemoval->Bar, FavoriteRemoval->SpellId));
			if (!Actions.empty())
			{
				++CombatRevision;
			}
		}
		else if (const auto* Filter = std::get_if<FAcNativeFilterEdit>(&Command.Edit))
		{
			const uint32 Changed = (PlayerActions.GetOptions().SpellbookFilters ^ Filter->EnabledBits) & 0x2fffu;
			for (uint32 Bit = 1; Bit <= 0x2000u; Bit <<= 1)
			{
				if (Changed & Bit)
				{
					AppendPlayerStateAction(Actions, PlayerActions.SetSpellbookFilter(Bit, (Filter->EnabledBits & Bit) != 0));
				}
			}
		}
		else if (const auto* Component = std::get_if<AcCore::FSetDesiredComponent>(&Command.Edit))
		{
			if (!Component->ComponentId && Component->Level == -1)
			{
				Actions.push_back(PlayerActions.ClearDesiredComponents());
				AppendPlayerStateAction(Actions, PlayerActions.FlushOptions(true));
			}
			else
			{
				AppendPlayerStateAction(Actions, PlayerActions.SetDesiredComponent(Component->ComponentId, Component->Level));
			}
		}
		else if (const FAcNativeRefreshComponent* Refresh = std::get_if<FAcNativeRefreshComponent>(&Command.Edit))
		{
			AppendPlayerStateAction(Actions, PlayerActions.RefreshDesiredComponent(Refresh->WeenieClass));
		}
		else if (const auto* Spell = std::get_if<FAcNativeForgetSpell>(&Command.Edit))
		{
			AppendPlayerStateAction(Actions, AcCore::ConfirmSpellbookRemoval(Spell->SpellId, true));
		}
		else if (std::holds_alternative<FAcNativeWindowMove>(Command.Edit) ||
			std::holds_alternative<FAcNativeWindowLayout>(Command.Edit))
		{
			// As the window's ResizeTo and MoveTo store them; the module's next save (480 s, or logoff) carries them to the
			// server.
			AcCore::FPlayerDescriptionGameplayOptions WindowOptions =
				PlayerActions.GetOptions().GameplayOptions.value_or(AcCore::FPlayerDescriptionGameplayOptions{});
			bool bStored = false;
			if (const FAcNativeWindowMove* Move = std::get_if<FAcNativeWindowMove>(&Command.Edit))
			{
				bStored = StoreNativeWindowMove(WindowOptions, *Move);
			}
			else
			{
				for (const FAcNativeWindowMove& Window : std::get<FAcNativeWindowLayout>(Command.Edit).Windows)
				{
					bStored |= StoreNativeWindowMove(WindowOptions, Window);
				}
			}
			if (bStored)
			{
				PlayerActions.SetGameplayOptions(MoveTemp(WindowOptions), Now);
			}
		}
		else if (const auto* ChatFilter = std::get_if<FAcNativeChatFilterEdit>(&Command.Edit))
		{
			// As the Chat page's SetChatWindowOption stores it, a preview until the page's Apply.
			AcCore::FPlayerDescriptionGameplayOptions ChatOptions =
				PlayerActions.GetOptions().GameplayOptions.value_or(AcCore::FPlayerDescriptionGameplayOptions{});
			if (AcCore::SetUiWindowChatTextFilter(ChatOptions, ChatFilter->WindowId, ChatFilter->Mask))
			{
				PlayerActions.PreviewChatOptions(MoveTemp(ChatOptions), Now);
			}
		}
		else if (const auto* ChatTitle = std::get_if<FAcNativeChatTitleEdit>(&Command.Edit))
		{
			std::u16string Title;
			for (const TCHAR Unit : ChatTitle->Title)
			{
				Title.push_back(static_cast<char16_t>(Unit));
			}
			AcCore::FPlayerDescriptionGameplayOptions ChatOptions =
				PlayerActions.GetOptions().GameplayOptions.value_or(AcCore::FPlayerDescriptionGameplayOptions{});
			if (AcCore::SetUiWindowChatTitle(ChatOptions, ChatTitle->WindowId, Title))
			{
				PlayerActions.SetGameplayOptions(MoveTemp(ChatOptions), Now);
			}
		}
		else if (const auto* ChatOpacity = std::get_if<FAcNativeChatOpacityEdit>(&Command.Edit))
		{
			// The global options, as the Chat page's SetOption stores them; the chat windows read them at login.
			AcCore::FPlayerDescriptionGameplayOptions ChatOptions =
				PlayerActions.GetOptions().GameplayOptions.value_or(AcCore::FPlayerDescriptionGameplayOptions{});
			if (AcCore::SetUiChatOpacity(ChatOptions, ChatOpacity->Resting, ChatOpacity->Active))
			{
				PlayerActions.PreviewChatOptions(MoveTemp(ChatOptions), Now);
			}
		}
		++PlayerStateRevision;
	}
	for (const AcCore::FPlayerStateAction& Action : Actions)
	{
		SendPlayerStateAction(Action);
		if (Phase != EAcNativeSessionPhase::InWorld)
		{
			break;
		}
	}
}

void FAcNativeSessionWorker::TickPlayerOptions(double Now)
{
	std::optional<AcCore::FPlayerStateAction> Action;
	{
		FScopeLock Lock(&UpdateMutex);
		if (PlayerState)
		{
			Action = PlayerState->TickOptions(Now);
		}
	}
	if (Action)
	{
		SendPlayerStateAction(*Action);
	}
}

void FAcNativeSessionWorker::FlushPlayerOptions()
{
	// Close rejects new submissions. Apply already queued edits before the logoff message.
	TArray<FAcNativePlayerStateCommand> Edits;
	{
		FScopeLock Lock(&UpdateMutex);
		FAcNativeGameplayCommand Command;
		while (GameplayCommands.Dequeue(Command))
		{
			if (auto* Edit = std::get_if<FAcNativePlayerStateCommand>(&Command))
			{
				Edits.Add(MoveTemp(*Edit));
			}
		}
	}
	const double Now = FPlatformTime::Seconds();
	for (const FAcNativePlayerStateCommand& Edit : Edits)
	{
		ApplyPlayerState(Edit, Now);
	}
	StoreKeptWindowVisibility(Now);
	// A queued Apply is processed above. Any remaining Character or Chat preview belongs to the old session.
	ApplyPlayerState({FAcNativeOptionEdits{{}, false, EAcNativeOptionPreview::Reset, EAcNativeOptionPage::Chat}}, Now);
	ApplyPlayerState({FAcNativeOptionEdits{{}, true, EAcNativeOptionPreview::Reset}}, Now);
}

void FAcNativeSessionWorker::StoreKeptWindowVisibility(double Now)
{
	// As retail's windows write their visibility at logoff, before the logoff save sends the module.
	FScopeLock Lock(&UpdateMutex);
	if (!PlayerState || KeptWindowsKnown == 0u)
	{
		return;
	}
	AcCore::FPlayerDescriptionGameplayOptions WindowOptions =
		PlayerState->GetOptions().GameplayOptions.value_or(AcCore::FPlayerDescriptionGameplayOptions{});
	bool bStored = false;
	for (uint32 WindowId = 1; WindowId < 32u; ++WindowId)
	{
		const uint32 Bit = 1u << WindowId;
		if ((KeptWindowsKnown & Bit) != 0u && AcCore::IsUiWindowVisibilityKept(WindowId))
		{
			bStored |= AcCore::SetUiWindowVisibility(WindowOptions, WindowId, (KeptWindowsShown & Bit) != 0u);
		}
	}
	if (bStored)
	{
		PlayerState->SetGameplayOptions(MoveTemp(WindowOptions), Now);
		++PlayerStateRevision;
	}
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeMoveExistingFavoriteTest,
	"Mattekar.NativeCore.Gameplay.PlayerState.MoveToExistingFavorite",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeMoveExistingFavoriteTest::RunTest(const FString& Parameters)
{
	AcCore::FPlayerDescriptionOptions Options;
	Options.SpellFavorites[0] = {42u};
	Options.SpellFavorites[1] = {42u};
	AcCore::FPlayerStateActions PlayerActions(std::move(Options));
	TestTrue(TEXT("An unavailable destination leaves the source intact"),
		EditNativeFavorite(PlayerActions, {42u, -1, -1, 0}).empty());
	TestEqual(TEXT("The source still holds the spell"), PlayerActions.GetOptions().SpellFavorites[0].size(), size_t{1});

	const std::vector<AcCore::FPlayerStateAction> Actions = EditNativeFavorite(PlayerActions, {42u, 1, -1, 0});
	if (TestEqual(TEXT("A duplicate destination needs only the source removal"), Actions.size(), size_t{1}))
	{
		const auto* Removal = std::get_if<AcCore::FRemoveSpellFavorite>(&Actions.front());
		TestTrue(TEXT("The action removes the requested spell from the source"),
			Removal && Removal->SpellId == 42u && Removal->Bar == 0);
	}
	TestTrue(TEXT("The source is empty"), PlayerActions.GetOptions().SpellFavorites[0].empty());
	TestEqual(TEXT("The destination still holds one copy"), PlayerActions.GetOptions().SpellFavorites[1].size(), size_t{1});
	return true;
}

using FAcNativePlayerStateTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativePlayerStateTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativePlayerStateTestAccessTag>
{
	static constexpr uint32 FirstCharacter = 0x50001234;
	static constexpr uint32 SecondCharacter = 0x50001235;

	/** An in-world worker whose transport is connected to a loopback peer, so the logoff save goes out. */
	static TUniquePtr<FAcNativeSessionWorker> MakeConnectedWorker(FInternetAddr& Destination, uint16 Port)
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = FirstCharacter;
		Worker->Socket = Worker->Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Native player state client"),
			FNetworkProtocolTypes::IPv4);
		Worker->SendAddress = &Destination;
		// Synthetic connect request and sequenced confirmation.
		constexpr uint8 Challenge[] = {
			0, 0, 0, 0, 0, 0, 4, 0, 0x80, 0x96, 0xEC, 0x22, 11, 0, 5, 0, 32, 0, 7, 0,
			0, 0, 0, 0, 0, 0, 0x50, 0x40, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,
			0x33, 0x22, 0xBB, 0xAA, 0x78, 0x56, 0x34, 0x12, 0, 0, 0, 0, 1, 2, 3, 4
		};
		constexpr uint8 Confirm[] = {1, 0, 0, 0, 0, 0, 0, 0, 0xE9, 0x70, 0xFD, 0xBA, 11, 0, 5, 0, 0, 0, 7, 0};
		const AcCore::FTransportEndpoint Peer{{127, 0, 0, 1}, Port};
		const double Now = FPlatformTime::Seconds();
		const bool bConnected = Worker->Socket &&
			Worker->Connection.BeginLogin(Peer, {}, Now).State == AcCore::ETransportState::AwaitingConnect &&
			Worker->Connection.Receive(Peer, Challenge, sizeof(Challenge), Now).State ==
				AcCore::ETransportState::AwaitingConfirmation &&
			Worker->Connection.Receive(Peer, Confirm, sizeof(Confirm), Now).State == AcCore::ETransportState::Connected;
		if (!bConnected)
		{
			return nullptr;
		}
		Worker->State = AcCore::ETransportState::Connected;
		Worker->bSentDatEnd = true;
		AcCore::FPlayerDescriptionOptions Options;
		AcCore::FPlayerDescriptionGameplayOptions Gameplay;
		Gameplay.WireVersionHeader = 2;
		// The radar's position is already saved; the main chat was saved hidden.
		AcCore::SetUiWindowPosition(Gameplay, 0x0E, 904, 0);
		AcCore::SetUiWindowVisibility(Gameplay, 0x08, false);
		Options.GameplayOptions = Gameplay;
		Worker->PlayerState.emplace(std::move(Options));
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		return Worker;
	}

	static void FlushPlayerOptions(FAcNativeSessionWorker& Worker) { Worker.FlushPlayerOptions(); }

	static void ApplyPlayerState(FAcNativeSessionWorker& Worker, const FAcNativePlayerStateCommand& Command)
	{
		Worker.ApplyPlayerState(Command, FPlatformTime::Seconds());
	}

	static const AcCore::FPlayerDescriptionGameplayOptions* GetGameplayOptions(const FAcNativeSessionWorker& Worker)
	{
		return Worker.PlayerState && Worker.PlayerState->GetOptions().GameplayOptions
			? &*Worker.PlayerState->GetOptions().GameplayOptions : nullptr;
	}

	static bool IsDirty(FAcNativeSessionWorker& Worker)
	{
		// A dirty module is due a save 480 s after its first change.
		return Worker.PlayerState && Worker.PlayerState->TickOptions(FPlatformTime::Seconds() + 1000.0).has_value();
	}

	static void Receive(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0,
			FPlatformTime::Seconds());
	}

	static void ReceiveRoster(FAcNativeSessionWorker& Worker)
	{
		// The first and second names are one-byte packed strings A and B.
		Receive(Worker, {0xF658, 0, 2, FirstCharacter, 0x00410001, 0, SecondCharacter, 0x00420001, 0, 0, 2, 0, 0, 1});
	}

	static void Pump(FAcNativeSessionWorker& Worker) { Worker.PumpRequests(FPlatformTime::Seconds()); }
	static bool CoverLogoff(FAcNativeSessionWorker& Worker, uint64 WorldEntrySequence)
	{
		// Advance the visual delay without sleeping; use the presenter's normal acknowledgement.
		Worker.LogoffVisualStart = FPlatformTime::Seconds() - 1.0;
		return Worker.RequestLogoffCovered(WorldEntrySequence);
	}
	static bool IsConnected(const FAcNativeSessionWorker& Worker) { return Worker.State == AcCore::ETransportState::Connected; }
	static uint32 GetPlayerId(const FAcNativeSessionWorker& Worker) { return Worker.WorldState.GetPlayerId(); }
	static FString GetWorldName(const FAcNativeSessionWorker& Worker) { return UTF8_TO_TCHAR(Worker.WorldState.GetWorldName().c_str()); }

	static FString OpenDecal(FAcNativeSessionWorker& Worker)
	{
		Worker.Decal = MakeUnique<FAcNativeDecalChannel>();
		if (Worker.Decal->Open())
		{
			Worker.DecalEndpoint = Worker.Decal->GetEndpoint();
		}
		return Worker.DecalEndpoint;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeKeptWindowVisibilityTest,
	"Mattekar.NativeCore.Gameplay.PlayerState.KeptWindowVisibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeKeptWindowVisibilityTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativePlayerStateTestAccess;
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FUniqueSocket Peer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Native player state peer"),
		FNetworkProtocolTypes::IPv4);
	const TSharedRef<FInternetAddr> Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Address->SetIp(0x7F000001u);
	Address->SetPort(0);
	if (!TestTrue(TEXT("loopback peer binds"), Peer && Peer->Bind(*Address) && Peer->SetNonBlocking(true)))
	{
		return false;
	}
	Peer->GetAddress(*Address);
	const TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	TUniquePtr<FAcNativeSessionWorker> Worker =
		Access::MakeConnectedWorker(*Destination, static_cast<uint16>(Address->GetPort()));
	if (!TestNotNull(TEXT("the transport connects"), Worker.Get()))
	{
		return false;
	}

	// The host: main chat (8) shown, floating chat 1 (2) hidden, the toolbar (10) shown; the radar's bit (14) is not a
	// window that keeps its visibility, so it is ignored even when named.
	FAcNativeWindowVisibility Visibility;
	Visibility.KnownMask = (1u << 0x08) | (1u << 0x02) | (1u << 0x0A) | (1u << 0x0E);
	Visibility.ShownMask = (1u << 0x08) | (1u << 0x0A) | (1u << 0x0E);
	TestTrue(TEXT("the command is queued"),
		Worker->RequestPlayerState({Visibility}) == EAcNativeGameplayResult::Queued);
	TestFalse(TEXT("the command alone does not mark the module dirty"), Access::IsDirty(*Worker));

	Access::FlushPlayerOptions(*Worker);
	const AcCore::FPlayerDescriptionGameplayOptions* Options = Access::GetGameplayOptions(*Worker);
	if (!TestNotNull(TEXT("the module keeps its options"), Options))
	{
		return false;
	}
	TestTrue(TEXT("the main chat is stored shown"), AcCore::FindUiWindowOptions(*Options, 0x08).Visibility == uint8{1});
	TestTrue(TEXT("floating chat 1 is stored hidden"), AcCore::FindUiWindowOptions(*Options, 0x02).Visibility == uint8{0});
	TestTrue(TEXT("the toolbar is stored shown"), AcCore::FindUiWindowOptions(*Options, 0x0A).Visibility == uint8{1});
	TestFalse(TEXT("the radar keeps no visibility"), AcCore::FindUiWindowOptions(*Options, 0x0E).Visibility.has_value());
	TestFalse(TEXT("a window the host did not name is left alone"),
		AcCore::FindUiWindowOptions(*Options, 0x03).Visibility.has_value());
	TestTrue(TEXT("the radar's saved position survives"), AcCore::FindUiWindowOptions(*Options, 0x0E).X == 904);
	TestFalse(TEXT("the logoff save took the module"), Access::IsDirty(*Worker));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeUiLockToggleTest,
	"Mattekar.NativeCore.Gameplay.PlayerState.QueuedUiLockToggles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeUiLockToggleTest::RunTest(const FString&)
{
	using Access = FAcNativePlayerStateTestAccess;
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FUniqueSocket Peer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Native UI lock peer"),
		FNetworkProtocolTypes::IPv4);
	const TSharedRef<FInternetAddr> Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Address->SetIp(0x7F000001u);
	Address->SetPort(0);
	if (!TestTrue(TEXT("loopback peer binds"), Peer && Peer->Bind(*Address) && Peer->SetNonBlocking(true)))
	{
		return false;
	}
	Peer->GetAddress(*Address);
	const TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	TUniquePtr<FAcNativeSessionWorker> Worker =
		Access::MakeConnectedWorker(*Destination, static_cast<uint16>(Address->GetPort()));
	if (!TestNotNull(TEXT("the transport connects"), Worker.Get()))
	{
		return false;
	}
	uint32 Revision = 0;
	FAcNativePlayerState Before;
	Worker->CopyPlayerState(Revision, Before);
	for (int32 Press = 0; Press < 2; ++Press)
	{
		TestTrue(TEXT("each lock toggle queues before any new UI snapshot"),
			Worker->RequestPlayerState({FAcNativeToggleUiLock{}}) == EAcNativeGameplayResult::Queued);
	}
	// The worker takes one gameplay command per pump; consume both without taking a UI snapshot between them.
	Access::Pump(*Worker);
	Access::Pump(*Worker);
	FAcNativePlayerState AfterPair;
	TestTrue(TEXT("both queued toggles are published"), Worker->CopyPlayerState(Revision, AfterPair));
	TestEqual(TEXT("both option changes were processed"), AfterPair.OptionRevision, Before.OptionRevision + 2u);
	TestEqual(TEXT("a quick pair restores the initial lock"), AfterPair.bUiLocked, Before.bUiLocked);
	Worker->RequestPlayerState({FAcNativeToggleUiLock{}});
	Access::Pump(*Worker);
	FAcNativePlayerState AfterSingle;
	Worker->CopyPlayerState(Revision, AfterSingle);
	TestEqual(TEXT("an ordinary click still toggles"), AfterSingle.bUiLocked, !Before.bUiLocked);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLayoutImportTest,
	"Mattekar.NativeCore.Gameplay.PlayerState.LayoutImport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLayoutImportTest::RunTest(const FString&)
{
	using Access = FAcNativePlayerStateTestAccess;
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FUniqueSocket Peer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Native layout import peer"),
		FNetworkProtocolTypes::IPv4);
	const TSharedRef<FInternetAddr> Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Address->SetIp(0x7F000001u);
	Address->SetPort(0);
	if (!TestTrue(TEXT("loopback peer binds"), Peer && Peer->Bind(*Address) && Peer->SetNonBlocking(true)))
	{
		return false;
	}
	Peer->GetAddress(*Address);
	const TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	TUniquePtr<FAcNativeSessionWorker> Worker =
		Access::MakeConnectedWorker(*Destination, static_cast<uint16>(Address->GetPort()));
	if (!TestNotNull(TEXT("the transport connects"), Worker.Get()))
	{
		return false;
	}
	// Edits arriving after the UI's snapshot must survive the import. The UI sends boxes, never its old module copy.
	Access::ApplyPlayerState(*Worker, {FAcNativeChatTitleEdit{0x02u, TEXT("Recent title")}});
	Access::ApplyPlayerState(*Worker, {FAcNativeWindowMove{0x0Au, 30, 40, 310, 100}});
	FAcNativeWindowLayout Import;
	Import.Windows = {{0x08u, 201, 437, 562, 151}, {0x0Eu, 720, 48, 120, 140}};
	TestTrue(TEXT("one layout batch is admitted"),
		Worker->RequestPlayerState({Import}) == EAcNativeGameplayResult::Queued);
	// Normal logoff drains the queued batch before serializing the module.
	Access::FlushPlayerOptions(*Worker);
	const AcCore::FPlayerDescriptionGameplayOptions* Options = Access::GetGameplayOptions(*Worker);
	if (!TestNotNull(TEXT("the module keeps its options"), Options))
	{
		return false;
	}
	const AcCore::FUiWindowOptions Chat = AcCore::FindUiWindowOptions(*Options, 0x08u);
	TestTrue(TEXT("the loaded chat box is saved"),
		Chat.X == 201 && Chat.Y == 437 && Chat.Width == 562 && Chat.Height == 151);
	TestTrue(TEXT("loading boxes does not change saved visibility"), Chat.Visibility == uint8{0});
	const AcCore::FUiWindowOptions Radar = AcCore::FindUiWindowOptions(*Options, 0x0Eu);
	TestTrue(TEXT("the second loaded window is saved too"),
		Radar.X == 720 && Radar.Y == 48 && Radar.Width == 120 && Radar.Height == 140);
	TestTrue(TEXT("a newer edit outside the imported windows survives"),
		AcCore::FindUiWindowOptions(*Options, 0x0Au).X == 30);
	TestTrue(TEXT("other window properties survive"),
		AcCore::FindUiWindowOptions(*Options, 0x02u).ChatTitle == u"Recent title");
	TestFalse(TEXT("logoff saved the imported boxes"), Access::IsDirty(*Worker));
	Access::ApplyPlayerState(*Worker, {Import});
	TestFalse(TEXT("an unchanged import does not schedule another save"), Access::IsDirty(*Worker));
	Import.Windows[0].X = 202;
	Access::ApplyPlayerState(*Worker, {Import});
	TestTrue(TEXT("a changed imported box marks the module dirty"), Access::IsDirty(*Worker));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeChatOptionsTest,
	"Mattekar.NativeCore.Gameplay.PlayerState.ChatOptions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeChatOptionsTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativePlayerStateTestAccess;
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FUniqueSocket Peer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Native chat options peer"),
		FNetworkProtocolTypes::IPv4);
	const TSharedRef<FInternetAddr> Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Address->SetIp(0x7F000001u);
	Address->SetPort(0);
	if (!TestTrue(TEXT("loopback peer binds"), Peer && Peer->Bind(*Address) && Peer->SetNonBlocking(true)))
	{
		return false;
	}
	Peer->GetAddress(*Address);
	const TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	TUniquePtr<FAcNativeSessionWorker> Worker =
		Access::MakeConnectedWorker(*Destination, static_cast<uint16>(Address->GetPort()));
	if (!TestNotNull(TEXT("the transport connects"), Worker.Get()))
	{
		return false;
	}

	// The Chat page writes at once: floating chat 2's filter, then the two global opacities.
	FAcNativePlayerState Before;
	uint32 Revision = 0;
	Worker->CopyPlayerState(Revision, Before);
	Access::ApplyPlayerState(*Worker, {FAcNativeChatFilterEdit{0x03, 0x40C18u}});
	Access::ApplyPlayerState(*Worker, {FAcNativeChatOpacityEdit{0.3f, 0.9f}});
	Access::ApplyPlayerState(*Worker, {FAcNativeChatTitleEdit{0x02, TEXT("Loot window")}});
	const AcCore::FPlayerDescriptionGameplayOptions* Options = Access::GetGameplayOptions(*Worker);
	if (!TestNotNull(TEXT("the module keeps its options"), Options))
	{
		return false;
	}
	TestTrue(TEXT("the filter is stored in the window's struct"),
		AcCore::FindUiWindowOptions(*Options, 0x03).ChatTextFilter == uint64{0x40C18u});
	const AcCore::FUiSavedChatOpacity Opacity = AcCore::FindUiChatOpacity(*Options);
	TestTrue(TEXT("the opacities are stored as the global options"),
		Opacity.Resting == 0.3f && Opacity.Active == 0.9f);
	TestTrue(TEXT("the radar's saved position survives"), AcCore::FindUiWindowOptions(*Options, 0x0E).X == 904);
	TestTrue(TEXT("the popup title is stored in its own window"),
		AcCore::FindUiWindowOptions(*Options, 0x02).ChatTitle == u"Loot window");
	TestTrue(TEXT("the edits mark the module dirty"), Access::IsDirty(*Worker));
	FAcNativePlayerState After;
	TestTrue(TEXT("the UI sees a new player state"), Worker->CopyPlayerState(Revision, After) &&
		After.GameplayOptions && AcCore::FindUiWindowOptions(*After.GameplayOptions, 0x03).ChatTextFilter);

	// The page's Reset restores the values from before its first edit: none saved for the window, no opacities.
	const FAcNativeOptionEdits ChatReset{{}, false, EAcNativeOptionPreview::Reset, EAcNativeOptionPage::Chat};
	const FAcNativeOptionEdits ChatApply{{}, true, EAcNativeOptionPreview::Apply, EAcNativeOptionPage::Chat};
	Access::ApplyPlayerState(*Worker, {ChatReset});
	TestTrue(TEXT("Reset restores the filter"), !AcCore::FindUiWindowOptions(*Options, 0x03).ChatTextFilter);
	TestTrue(TEXT("Reset restores the opacities"), !AcCore::FindUiChatOpacity(*Options).Resting);

	// Apply commits and sends the module now; the same values again change nothing.
	Access::ApplyPlayerState(*Worker, {FAcNativeChatFilterEdit{0x03, 0x40C18u}});
	Access::ApplyPlayerState(*Worker, {FAcNativeChatOpacityEdit{0.3f, 0.9f}});
	Access::ApplyPlayerState(*Worker, {ChatApply});
	TestFalse(TEXT("Apply saved the module"), Access::IsDirty(*Worker));
	Access::ApplyPlayerState(*Worker, {ChatReset});
	TestTrue(TEXT("Apply made the edit the page's baseline"),
		AcCore::FindUiWindowOptions(*Options, 0x03).ChatTextFilter == uint64{0x40C18u});
	Access::ApplyPlayerState(*Worker, {FAcNativeChatFilterEdit{0x03, 0x40C18u}});
	Access::ApplyPlayerState(*Worker, {FAcNativeChatOpacityEdit{0.3f, 0.9f}});
	Access::ApplyPlayerState(*Worker, {FAcNativeChatTitleEdit{0x02, TEXT("Loot window")}});
	TestFalse(TEXT("an unchanged value does not mark the module dirty"), Access::IsDirty(*Worker));

	// An edit never applied does not outlive the session: the logoff restores it before its save.
	Access::ApplyPlayerState(*Worker, {FAcNativeChatFilterEdit{0x03, 0x18u}});
	Access::FlushPlayerOptions(*Worker);
	TestTrue(TEXT("the logoff drops an unapplied edit"),
		AcCore::FindUiWindowOptions(*Options, 0x03).ChatTextFilter == uint64{0x40C18u});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCharacterLogoffTest,
	"Mattekar.NativeCore.Session.CharacterLogoff", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCharacterLogoffTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativePlayerStateTestAccess;
	using EPhase = EAcNativeSessionPhase;
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FUniqueSocket Peer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Native character logoff peer"),
		FNetworkProtocolTypes::IPv4);
	const TSharedRef<FInternetAddr> Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Address->SetIp(0x7F000001u);
	Address->SetPort(0);
	if (!TestTrue(TEXT("loopback peer binds"), Peer && Peer->Bind(*Address)))
	{
		return false;
	}
	Peer->GetAddress(*Address);
	const TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeConnectedWorker(*Destination, static_cast<uint16>(Address->GetPort()));
	if (!TestNotNull(TEXT("the transport connects"), Worker.Get()))
	{
		return false;
	}
	Access::Receive(*Worker, {0xF7E1, 0, 0, 0x00570001}); // World name W.
#if PLATFORM_WINDOWS
	const FString Endpoint = Access::OpenDecal(*Worker);
	TestFalse(TEXT("Decal endpoint is open"), Endpoint.IsEmpty());
#endif
	FAcNativeSessionUpdate Update;
	Worker->Poll(Update);
	TestTrue(TEXT("initial world entry has a sequence"), Update.WorldEntrySequence != 0);
	uint32 PreviousCharacter = Access::FirstCharacter;
	for (const uint32 Character : {Access::FirstCharacter, Access::SecondCharacter})
	{
		const uint64 PreviousWorldEntry = Update.WorldEntrySequence;
		TestTrue(TEXT("in-world logoff is admitted"), Worker->RequestCharacterLogoff());
		TestFalse(TEXT("duplicate logoff is refused"), Worker->RequestCharacterLogoff());
		TestEqual(TEXT("a spell request is refused once logoff is pending"),
			Worker->RequestSpellCast(6u), EAcNativeGameplayResult::Unavailable);
		Access::Pump(*Worker);
		FAcNativeSessionUpdate RosterUpdate;
		Worker->Poll(RosterUpdate);
		TestTrue(TEXT("the world remains active while the server's logoff motion plays"),
			RosterUpdate.Phase == EPhase::InWorld && RosterUpdate.ActiveCharacterId == PreviousCharacter);
		TestTrue(TEXT("the presenter can still read the current world"), Worker->IsCurrentWorldEntry(PreviousWorldEntry));
		TestTrue(TEXT("the presenter acknowledges covering that world"), Access::CoverLogoff(*Worker, PreviousWorldEntry));
		TestFalse(TEXT("entry is refused before the new roster"), Worker->RequestEnter(Character));
		if (Character == Access::FirstCharacter)
		{
			Access::Receive(*Worker, {0xF653});
			TestFalse(TEXT("confirmation alone does not publish the roster"), Worker->RequestEnter(Character));
			Access::Pump(*Worker);
			Worker->Poll(RosterUpdate);
			TestTrue(TEXT("covered and confirmed logoff waits for the refreshed roster"),
				RosterUpdate.Phase == EPhase::ReturningToCharacterList && !RosterUpdate.ActiveCharacterId);
			Access::ReceiveRoster(*Worker);
		}
		else
		{
			Access::ReceiveRoster(*Worker);
			TestFalse(TEXT("an early roster waits for confirmation"), Worker->RequestEnter(Character));
			Access::Receive(*Worker, {0xF653});
			Access::Pump(*Worker);
		}
		Worker->Poll(RosterUpdate);
		TestTrue(TEXT("return clears the old character"), !RosterUpdate.ActiveCharacterId &&
			RosterUpdate.LastPlayedCharacterId == PreviousCharacter && !Access::GetPlayerId(*Worker));
		TestFalse(TEXT("the old world is inaccessible during return"), Worker->IsCurrentWorldEntry(PreviousWorldEntry));
		TestTrue(TEXT("confirmed roster retains the connection and world name"),
			RosterUpdate.Phase == EPhase::CharacterList && RosterUpdate.bLogoffConfirmed &&
			RosterUpdate.Characters.Num() == 2 &&
			Access::IsConnected(*Worker) && Access::GetWorldName(*Worker) == TEXT("W"));
#if PLATFORM_WINDOWS
		TestEqual(TEXT("Decal endpoint survives the return"), Worker->GetDecalEndpoint(), Endpoint);
#endif
		if (!TestTrue(TEXT("entry is admitted from the returned roster"), Worker->RequestEnter(Character)))
		{
			return false;
		}
		Access::Pump(*Worker);
		Access::Receive(*Worker, {0xF7DF});
		Access::Receive(*Worker, {0xF7B0, Character, 1, 0x13, 0, 1, 0, Character, 0, 0, 0, 0, 0});
		Access::Receive(*Worker, {0xF745, Character, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0});
		// The lobby may miss both intermediate phases when Decal enters directly from the roster.
		TestFalse(TEXT("re-entry invalidates the last observed world"), Worker->IsCurrentWorldEntry(PreviousWorldEntry));
		Worker->Poll(Update);
		TestTrue(TEXT("fresh LoginComplete opens gameplay for the selected character"),
			Update.Phase == EPhase::InWorld && Update.ActiveCharacterId == Character &&
			Access::GetPlayerId(*Worker) == Character && Worker->GetGameplayStatus().LastActionSequence == 1);
		TestEqual(TEXT("a snapshot that skips the roster still identifies re-entry"),
			Update.WorldEntrySequence, PreviousWorldEntry + 1);
		TestTrue(TEXT("the observed world is current"), Worker->IsCurrentWorldEntry(Update.WorldEntrySequence));
		TestEqual(TEXT("the new world accepts a spell request"),
			Worker->RequestSpellCast(6u), EAcNativeGameplayResult::Queued);
		PreviousCharacter = Character;
	}
	Worker->Stop();
	Access::Pump(*Worker);
	Access::Receive(*Worker, {0xF653});
	Access::ReceiveRoster(*Worker);
	Worker->Poll(Update);
	TestTrue(TEXT("terminal close disconnects even if the server also sends a roster"),
		Update.Phase == EPhase::Closing && !Access::IsConnected(*Worker) && Worker->GetDecalEndpoint().IsEmpty());
	return true;
}
#endif
