#include "AcUiWindowManager.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcHudPanel.h"
#include "AcLocalSettingsScope.h"
#include "AcPresentationFrame.h"
#include "AcUiCommand.h"
#include "AcUiPanelRegistry.h"
#include "AcWorldTooltipDomain.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"

// ADR 0046 section 5: the window manager owns the per-character layout profiles. It activates
// the profile of the character in the world, pushes each presented panel's placement when the
// profile generation moves, and routes drag commits and the profile actions to the store.

namespace
{
	const TCHAR* const GAcLayoutOutOfWorldReset = TEXT("Enter the world to reset this character's layout.");
	const TCHAR* const GAcLayoutOutOfWorld = TEXT("Enter the world to change this character's layout.");

	void AcRunHudLayoutResetCommand(UWorld* World)
	{
		UAcUiWindowManager* WindowManager = UAcUiWindowManager::Get(World);
		FString Message = GAcLayoutOutOfWorldReset;
		const bool bReset = WindowManager != nullptr &&
			WindowManager->RunLayoutProfileAction(EAcLayoutProfileAction::ResetToGameDefault, 0u, Message);
		UE_LOG(LogAcUi, Display, TEXT("ac.HudLayoutReset: %s%s"), bReset ? TEXT("") : TEXT("refused: "), *Message);
	}

	FAutoConsoleCommandWithWorld GAcHudLayoutResetCommand(
		TEXT("ac.HudLayoutReset"),
		TEXT("Reset the in-world character's HUD and window layout to the game default (ADR 0046 layout profiles)."),
		FConsoleCommandWithWorldDelegate::CreateStatic(&AcRunHudLayoutResetCommand));

	/** How many FAcUiToolingLayoutScope are alive (game thread). */
	int32 GAcUiToolingLayoutDepth = 0;

#if !UE_BUILD_SHIPPING
	/**
	 * ADR 0046 tooling: armed by a capture run before it starts PIE, so the layout profile is
	 * read-only from its very first activation (which could otherwise seed the account default)
	 * and for the rest of that play session. The first activation consumes it, so a run that dies
	 * never leaves a later session read-only.
	 */
	TAutoConsoleVariable<int32> CVarAcUiLayoutProfileReadOnly(
		TEXT("ac.Ui.LayoutProfileReadOnly"), 0,
		TEXT("Tooling (ADR 0046): 1 makes the next play session's layout profile read-only from its first "
			"activation (nothing is written; the end of play ends it). Consumed by that activation."),
		ECVF_Default);
#endif
}

FAcUiToolingLayoutScope::FAcUiToolingLayoutScope()
{
	++GAcUiToolingLayoutDepth;
}

FAcUiToolingLayoutScope::~FAcUiToolingLayoutScope()
{
	--GAcUiToolingLayoutDepth;
}

bool FAcUiToolingLayoutScope::IsActive()
{
	return GAcUiToolingLayoutDepth > 0;
}

void UAcUiWindowManager::ActivateLayoutProfile(const FAcLocalAccountScope& Scope, uint32 Gid)
{
#if !UE_BUILD_SHIPPING
	if (CVarAcUiLayoutProfileReadOnly.GetValueOnGameThread() != 0)
	{
		// Before Activate reads (and could seed) anything; the scope outlives deactivation, so a
		// character switch in this session stays read-only too. Reset with the arm's own priority.
		IConsoleVariable* Arm = CVarAcUiLayoutProfileReadOnly.AsVariable();
		Arm->Set(0, static_cast<EConsoleVariableFlags>(Arm->GetFlags() & ECVF_SetByMask));
		const bool bHeld = LayoutProfiles.SetSessionReadOnly(true);
		UE_LOG(LogAcUi, Log, TEXT("Layout profile read-only for this play session (tooling armed it)%s"),
			bHeld ? TEXT("") : TEXT(": refused, a player's change is waiting to retry"));
	}
#endif
	LayoutProfiles.Activate(Scope, Gid);
	if (LayoutProfiles.IsActive() && LayoutProfiles.GetGeneration() != PushedLayoutGeneration)
	{
		PushLayoutProfile();
	}
}

int32 UAcUiWindowManager::PushLayoutProfile()
{
	PushedLayoutGeneration = LayoutProfiles.GetGeneration();
	int32 Pushed = 0;
	PresentedPanels.RemoveAll([](const TWeakObjectPtr<UAcHudPanel>& Entry) { return !Entry.IsValid(); });
	// An open window the profile does not place keeps to the window zone rather than jumping to
	// its authored place: one already at a default placement keeps its step (so a reset or
	// revert moves nothing the profile does not name), and the rest take the free steps after.
	TArray<UAcHudPanel*> NeedsStep;
	TArray<UAcHudPanel*> Group;
	for (const TWeakObjectPtr<UAcHudPanel>& Entry : PresentedPanels)
	{
		UAcHudPanel* Panel = Entry.Get();
		const int32 PriorStep = Panel->GetDefaultPlacementStep();
		Panel->ApplyLayoutEntry(LayoutProfiles.Find(Panel->GetHudPanelId()));
		// A docked group is placed by docking again on its next tick (ADR 0046 P3): around its host's
		// saved place when the profile names one, else where the group was.
		if (GetStackIndex(Panel) != INDEX_NONE && !FindDockGroup(*Panel, Group))
		{
			if (PriorStep != INDEX_NONE)
			{
				PlaceWindowIfUnplaced(*Panel, PriorStep);
			}
			else
			{
				NeedsStep.Add(Panel);
			}
		}
		++Pushed;
	}
	for (UAcHudPanel* Panel : NeedsStep)
	{
		PlaceWindowIfUnplaced(*Panel, FindFreeCascadeStep(Panel));
	}
	UE_LOG(LogAcUi, Log, TEXT("Layout profile generation %d pushed to %d panels"), PushedLayoutGeneration, Pushed);
	LayoutProfilePushed.Broadcast();
	return Pushed;
}

void UAcUiWindowManager::TickLayoutProfile(const FAcFrameContextV2& Ctx)
{
	if (Ctx.bInWorld && Ctx.PlayerGuid != 0u)
	{
		// Synchronous on the first in-world frame with a GID, and on every GID change: the
		// previous character's pending change is flushed to its own file first.
		if (!LayoutProfiles.IsActive() || LayoutProfiles.GetGid() != Ctx.PlayerGuid)
		{
			ActivateLayoutProfile(AcLocalSettingsScope::ResolveAccountScope(), Ctx.PlayerGuid);
		}
		// ADR 0046 P5-4: the profile names its character (the file's `character` field), once the name is known.
		const double Now = FPlatformTime::Seconds();
		const UAcBridgeSubsystem* Owner = Bridge.Get();
		if (const UAcWorldTooltipDomain* Names = Owner != nullptr ? Owner->GetDomain<UAcWorldTooltipDomain>() : nullptr)
		{
			// Every frame: a no-op while the file already names it, and it names again a document an Edit HUD
			// Cancel put back.
			const FString Name = Names->FindOwnName(Ctx.PlayerGuid);
			if (!Name.IsEmpty())
			{
				LayoutProfiles.SetCharacterName(Name, Now);
			}
		}
		LayoutProfiles.Tick(Now);
	}
	else if (LayoutProfiles.HasPendingWrite())
	{
		// Leaving the world writes now. The bridge then calls OnBridgeLost on this same
		// out-of-world frame, which deactivates the profile: re-entering (even the same
		// character) activates it again, bumps the generation and pushes every panel.
		LayoutProfiles.Flush();
	}
}

void UAcUiWindowManager::OnBridgeLost()
{
	// Out of world or disconnected: flush and forget the profile. Deactivation places no panel,
	// so a panel that outlives it keeps the last character's placement until the next
	// activation pushes. Accepted: re-entering the same character (the common case) then never
	// flashes a default placement, and a panel shown on an in-world frame before the GID
	// arrives is re-placed on the first frame that has one.
	LayoutProfiles.Deactivate();
	PushedLayoutGeneration = INDEX_NONE;
}

void UAcUiWindowManager::RecordPanelPlacement(FName Id, const FVector2D& Anchor, const FVector2D* Size, bool bDetached)
{
	// Tooling never writes the player's layout: the window moved for this session only.
	if (FAcUiToolingLayoutScope::IsActive())
	{
		UE_LOG(LogAcUi, Log, TEXT("Panel %s placement not recorded: a tooling op placed it for this session only"),
			*Id.ToString());
		return;
	}
	if (!LayoutProfiles.SetPanelPlacement(Id, Anchor, Size, FPlatformTime::Seconds(), bDetached))
	{
		UE_LOG(LogAcUi, Verbose, TEXT("Panel %s placement not recorded: no active layout profile"), *Id.ToString());
	}
}

void UAcUiWindowManager::RecordPanelHome(FName Id)
{
	if (FAcUiToolingLayoutScope::IsActive())
	{
		UE_LOG(LogAcUi, Log, TEXT("Panel %s return home not recorded: a tooling op placed it for this session only"),
			*Id.ToString());
		return;
	}
	if (!LayoutProfiles.ReturnPanelHome(Id, FPlatformTime::Seconds()))
	{
		UE_LOG(LogAcUi, Verbose, TEXT("Panel %s return home not recorded: no saved place to drop"), *Id.ToString());
	}
}

void UAcUiWindowManager::RecordPanelSize(FName Id, const FVector2D& Size)
{
	if (FAcUiToolingLayoutScope::IsActive())
	{
		UE_LOG(LogAcUi, Log, TEXT("Panel %s size not recorded: a tooling op resized it for this session only"),
			*Id.ToString());
		return;
	}
	if (!LayoutProfiles.SetPanelSize(Id, Size, FPlatformTime::Seconds()))
	{
		UE_LOG(LogAcUi, Verbose, TEXT("Panel %s size not recorded: no active layout profile"), *Id.ToString());
	}
}

bool UAcUiWindowManager::IsPanelDetached(FName Id) const
{
	const FAcLayoutEntry* Entry = LayoutProfiles.Find(Id);
	return Entry != nullptr && Entry->bHasDetached && Entry->bDetached;
}

void UAcUiWindowManager::RecordPanelDetached(FName Id, bool bDetached)
{
	if (FAcUiToolingLayoutScope::IsActive())
	{
		UE_LOG(LogAcUi, Log, TEXT("Panel %s %s not recorded: a tooling op did it for this session only"),
			*Id.ToString(), bDetached ? TEXT("tear-off") : TEXT("reattach"));
		return;
	}
	LayoutProfiles.SetPanelDetached(Id, bDetached, FPlatformTime::Seconds());
}

bool UAcUiWindowManager::GetChatTabs(TArray<FAcLayoutChatTab>& OutTabs) const
{
	OutTabs.Reset();
	const FAcLayoutEntry* Entry = LayoutProfiles.Find(AcLayoutProfileFormat::ChatPanelKey);
	if (Entry == nullptr || !Entry->bHasChatTabs)
	{
		return false;
	}
	for (const FAcLayoutChatTab& Tab : Entry->ChatTabs)
	{
		OutTabs.Add(Tab.Clone());
	}
	return true;
}

void UAcUiWindowManager::RecordChatTabs(TConstArrayView<FAcLayoutChatTab> Tabs)
{
	if (FAcUiToolingLayoutScope::IsActive())
	{
		UE_LOG(LogAcUi, Log, TEXT("Chat tab edit not recorded: a tooling op made it for this session only"));
		return;
	}
	if (!LayoutProfiles.SetChatTabs(Tabs, FPlatformTime::Seconds()))
	{
		UE_LOG(LogAcUi, Verbose, TEXT("Chat tab edit not recorded: no active layout profile, or an invalid list"));
	}
}

bool UAcUiWindowManager::GetEffectPins(TArray<FAcLayoutEffectPin>& OutPins) const
{
	OutPins.Reset();
	const FAcLayoutEntry* Entry = LayoutProfiles.Find(AcLayoutProfileFormat::EffectPinsPanelKey);
	if (!Entry || !Entry->bHasEffectPins)
	{
		return false;
	}
	for (const FAcLayoutEffectPin& Pin : Entry->EffectPins)
	{
		OutPins.Add(Pin.Clone());
	}
	return true;
}

void UAcUiWindowManager::RecordEffectPins(TConstArrayView<FAcLayoutEffectPin> Pins)
{
	if (FAcUiToolingLayoutScope::IsActive())
	{
		UE_LOG(LogAcUi, Log, TEXT("Effect pin edit not recorded: a tooling op made it for this session only"));
		return;
	}
	if (!LayoutProfiles.SetEffectPins(Pins, FPlatformTime::Seconds()))
	{
		UE_LOG(LogAcUi, Verbose, TEXT("Effect pin edit not recorded: no active layout profile, or an invalid list"));
	}
}

bool UAcUiWindowManager::GetSpellFilters(TArray<int32>& OutHiddenSchools, TArray<int32>& OutHiddenLevels) const
{
	const FAcLayoutEntry* Entry = LayoutProfiles.Find(AcLayoutProfileFormat::MagicPanelKey);
	if (!Entry)
	{
		OutHiddenSchools.Reset();
		OutHiddenLevels.Reset();
		return false;
	}
	return Entry->FindSpellFilters(OutHiddenSchools, OutHiddenLevels);
}

void UAcUiWindowManager::RecordSpellFilters(TConstArrayView<int32> HiddenSchools, TConstArrayView<int32> HiddenLevels)
{
	if (FAcUiToolingLayoutScope::IsActive())
	{
		UE_LOG(LogAcUi, Log, TEXT("Spellbook filter change not recorded: a tooling op made it for this session only"));
		return;
	}
	if (!LayoutProfiles.SetSpellFilters(HiddenSchools, HiddenLevels, FPlatformTime::Seconds()))
	{
		UE_LOG(LogAcUi, Verbose, TEXT("Spellbook filter change not recorded: no active layout profile"));
	}
}

EAcSpellTargetFilter UAcUiWindowManager::GetSpellTargetFilter() const
{
	const FAcLayoutEntry* Entry = LayoutProfiles.Find(AcLayoutProfileFormat::MagicPanelKey);
	return Entry ? Entry->GetSpellTargetFilter() : EAcSpellTargetFilter::All;
}

void UAcUiWindowManager::RecordSpellTargetFilter(EAcSpellTargetFilter Filter)
{
	if (FAcUiToolingLayoutScope::IsActive())
	{
		UE_LOG(LogAcUi, Log, TEXT("Spellbook target filter change not recorded: a tooling op made it for this session only"));
		return;
	}
	if (!LayoutProfiles.SetSpellTargetFilter(Filter, FPlatformTime::Seconds()))
	{
		UE_LOG(LogAcUi, Verbose, TEXT("Spellbook target filter change not recorded: no active layout profile"));
	}
}

bool UAcUiWindowManager::GetPanelOption(FName Id, const FString& Key, FString& OutValue) const
{
	OutValue.Reset();
	const FAcLayoutEntry* Entry = LayoutProfiles.Find(Id);
	if (!Entry)
	{
		return false;
	}
	OutValue = Entry->FindOption(Key);
	return !OutValue.IsEmpty();
}

void UAcUiWindowManager::RecordPanelOption(FName Id, const FString& Key, const FString& Value)
{
	if (FAcUiToolingLayoutScope::IsActive())
	{
		UE_LOG(LogAcUi, Log, TEXT("Panel %s option %s not recorded: a tooling op made it for this session only"),
			*Id.ToString(), *Key);
		return;
	}
	if (!LayoutProfiles.SetPanelOption(Id, Key, Value, FPlatformTime::Seconds()))
	{
		UE_LOG(LogAcUi, Verbose, TEXT("Panel %s option %s not recorded: no active layout profile or invalid option"),
			*Id.ToString(), *Key);
	}
}

EAcSpellBarMode UAcUiWindowManager::GetSpellBarMode() const
{
	const FAcLayoutEntry* Entry = LayoutProfiles.Find(AcLayoutProfileFormat::SpellBarPanelKey);
	return Entry ? Entry->GetSpellBarMode() : EAcSpellBarMode::Single;
}

bool UAcUiWindowManager::RecordSpellBarMode(EAcSpellBarMode Mode)
{
	// A Settings action like the layout profile's (RunLayoutProfileAction): tooling reaches it only through a press
	// that needs allow_destructive (UAcSettingsWidget::IsDestructiveControl), and a read-only session writes nothing.
	if (!CanRunLayoutProfileAction() || !LayoutProfiles.SetSpellBarMode(Mode, FPlatformTime::Seconds()))
	{
		UE_LOG(LogAcUi, Verbose, TEXT("Spell bar mode not recorded: no active layout profile in the world"));
		return false;
	}
	UE_LOG(LogAcUi, Log, TEXT("Spell bar mode: %s"), Mode == EAcSpellBarMode::Split ? TEXT("split") : TEXT("single"));
	return true;
}

TArray<FName> UAcUiWindowManager::GetSpellBarWindowIds() const
{
	TArray<FName> Ids;
	const FAcLayoutEntry* Entry = LayoutProfiles.Find(AcLayoutProfileFormat::SpellBarPanelKey);
	TArray<FAcLayoutSpellTab> Tabs;
	if (!Entry || Entry->GetSpellBarMode() != EAcSpellBarMode::Split || !Entry->FindSpellTabs(Tabs))
	{
		return Ids;
	}
	for (const FAcLayoutSpellTab& Tab : Tabs)
	{
		const FName Id(*AcLayoutProfileFormat::SpellBarWindowKey(Tab.Tab));
		if (Tab.Window == 0 && IsPanelDetached(Id))
		{
			Ids.Add(Id);
		}
	}
	return Ids;
}

void UAcUiWindowManager::RecordSpellTabs(TConstArrayView<FAcLayoutSpellTab> Tabs)
{
	if (FAcUiToolingLayoutScope::IsActive())
	{
		UE_LOG(LogAcUi, Log, TEXT("Spell tab arrangement not recorded: a tooling op made it for this session only"));
		return;
	}
	if (!LayoutProfiles.SetSpellTabs(Tabs, FPlatformTime::Seconds()))
	{
		UE_LOG(LogAcUi, Verbose, TEXT("Spell tab arrangement not recorded: no active layout profile, or an invalid list"));
	}
}

void UAcUiWindowManager::RecordPanelRemoved(FName Id)
{
	if (FAcUiToolingLayoutScope::IsActive())
	{
		UE_LOG(LogAcUi, Log, TEXT("Panel %s removal not recorded: a tooling op did it for this session only"),
			*Id.ToString());
		return;
	}
	LayoutProfiles.RemovePanelEntry(Id, FPlatformTime::Seconds());
}

bool UAcUiWindowManager::CanRunLayoutProfileAction() const
{
	const UAcBridgeSubsystem* Owner = Bridge.Get();
	return LayoutProfiles.IsActive() && (Owner == nullptr || Owner->WasLastFrameInWorld());
}

bool UAcUiWindowManager::RunLayoutProfileAction(EAcLayoutProfileAction Action, uint32 SourceGid, FString& OutMessage,
	const FString& SourceAccountToken)
{
	if (!CanRunLayoutProfileAction())
	{
		OutMessage = Action == EAcLayoutProfileAction::ResetToGameDefault ? GAcLayoutOutOfWorldReset : GAcLayoutOutOfWorld;
		return false;
	}
	FString Error;
	bool bDone = false;
	switch (Action)
	{
	case EAcLayoutProfileAction::ResetToGameDefault:
		bDone = LayoutProfiles.ResetToGameDefault(Error);
		OutMessage = TEXT("This character's layout is reset to the game default.");
		break;
	case EAcLayoutProfileAction::RevertToAccountDefault:
		bDone = LayoutProfiles.RevertToAccountDefault(Error);
		OutMessage = TEXT("This character's layout follows the account default again.");
		break;
	case EAcLayoutProfileAction::SaveAsAccountDefault:
		bDone = LayoutProfiles.SaveAsAccountDefault(Error);
		OutMessage = TEXT("This character's layout is now the account default.");
		break;
	case EAcLayoutProfileAction::CopyFromCharacter:
	{
		// By name, never a hex id (ADR 0046 section 9): the source's file names it (P5-4).
		FString SourceName;
		const bool bThisAccount = SourceAccountToken.IsEmpty() || SourceAccountToken == LayoutProfiles.GetAccountToken();
		for (const FAcLayoutCharacterProfile& Profile : bThisAccount ? LayoutProfiles.ListCharacterProfiles()
			: LayoutProfiles.ListOtherAccountProfiles(TMap<FString, FString>()))
		{
			SourceName = Profile.Gid == SourceGid && (bThisAccount || Profile.AccountToken == SourceAccountToken)
				? Profile.Name : SourceName;
		}
		bDone = LayoutProfiles.CopyFromCharacter(SourceGid, Error, SourceAccountToken);
		OutMessage = SourceName.IsEmpty() ? FString(TEXT("This character's layout is copied from another character."))
			: FString::Printf(TEXT("This character's layout is copied from %s."), *SourceName);
		break;
	}
	case EAcLayoutProfileAction::SaveAsNewAccountDefault:
		bDone = LayoutProfiles.SaveAsNewAccountDefault(Error);
		OutMessage = TEXT("New accounts on this computer start with this character's layout.");
		break;
	case EAcLayoutProfileAction::ClearNewAccountDefault:
		bDone = LayoutProfiles.ClearNewAccountDefault(Error);
		OutMessage = TEXT("New accounts on this computer start with the game's default layout.");
		break;
	}
	// A reset, revert or copy moved the generation even when its write failed: the panels
	// follow what the store now holds.
	if (LayoutProfiles.GetGeneration() != PushedLayoutGeneration)
	{
		PushLayoutProfile();
	}
	if (!bDone)
	{
		OutMessage = FString::Printf(TEXT("The layout could not be saved: %s"), *Error);
	}
	else if (!Error.IsEmpty())
	{
		OutMessage += FString::Printf(TEXT(" (%s)"), *Error);
	}
	return bDone;
}

bool UAcUiWindowManager::SetLayoutSessionReadOnly(bool bReadOnly)
{
	const bool bSet = LayoutProfiles.SetSessionReadOnly(bReadOnly);
	if (LayoutProfiles.IsActive() && LayoutProfiles.GetGeneration() != PushedLayoutGeneration)
	{
		PushLayoutProfile();
	}
	return bSet;
}

//~ ac_ui profile / ac.Ui profile

bool AcUiCommand::ParseProfileGid(const FJsonObject& Params, uint32& OutGid, FString& OutError)
{
	const TSharedPtr<FJsonValue> Value = Params.TryGetField(TEXT("gid"));
	FString Text;
	if (Value.IsValid() && Value->Type == EJson::Number)
	{
		// Every other surface names a GID in hex: an all-digit number is its digits in hex.
		const double Number = Value->AsNumber();
		if (FMath::IsFinite(Number) && Number >= 0.0 && Number < 1e8 && Number == FMath::FloorToDouble(Number))
		{
			Text = FString::Printf(TEXT("%.0f"), Number);
		}
	}
	else if (Value.IsValid() && Value->TryGetString(Text))
	{
		Text.RemoveFromStart(TEXT("0x"), ESearchCase::IgnoreCase);
	}
	bool bHex = !Text.IsEmpty() && Text.Len() <= 8;
	for (const TCHAR Char : Text)
	{
		bHex = bHex && FChar::IsHexDigit(Char);
	}
	const uint64 Gid = bHex ? FCString::Strtoui64(*Text, nullptr, 16) : 0u;
	if (Gid == 0u || Gid > MAX_uint32)
	{
		OutError = TEXT("copy needs the source character's GID in hex, e.g. ac.Ui profile copy 50000002");
		return false;
	}
	OutGid = static_cast<uint32>(Gid);
	return true;
}

namespace
{
	TSharedRef<FJsonValue> AcProfilePair(const FVector2D& Pair)
	{
		TArray<TSharedPtr<FJsonValue>> Items;
		// As the profile file writes them: at most four places, no float noise.
		for (const double Value : {Pair.X, Pair.Y})
		{
			FString Text = FString::SanitizeFloat(FMath::RoundToDouble(Value * 10000.0) / 10000.0, 0);
			Items.Add(MakeShared<FJsonValueNumberString>(Text));
		}
		return MakeShared<FJsonValueArray>(Items);
	}

	/** profile readonly's value: on or off (or a bool); false with the reason for anything else. */
	bool AcParseProfileReadOnlyValue(const FJsonObject& Params, bool& bOutOn, FString& OutError)
	{
		const TSharedPtr<FJsonValue> Value = Params.TryGetField(TEXT("value"));
		FString Text;
		if (Value.IsValid() && Value->Type == EJson::Boolean)
		{
			bOutOn = Value->AsBool();
			return true;
		}
		if (Value.IsValid() && Value->TryGetString(Text) && (Text == TEXT("on") || Text == TEXT("off")))
		{
			bOutOn = Text == TEXT("on");
			return true;
		}
		OutError = TEXT("profile readonly needs value=on or off");
		return false;
	}
}

bool AcUiCommand::ExecuteProfile(UWorld& World, const FJsonObject& Params, FUiActionResult& OutResult,
	FString& OutError)
{
	FString Op;
	Params.TryGetStringField(TEXT("op"), Op);
	static const TPair<const TCHAR*, EAcLayoutProfileAction> Actions[] = {
		{TEXT("reset"), EAcLayoutProfileAction::ResetToGameDefault},
		{TEXT("revert"), EAcLayoutProfileAction::RevertToAccountDefault},
		{TEXT("save_default"), EAcLayoutProfileAction::SaveAsAccountDefault},
		{TEXT("copy"), EAcLayoutProfileAction::CopyFromCharacter},
	};
	const TPair<const TCHAR*, EAcLayoutProfileAction>* Action = nullptr;
	for (const TPair<const TCHAR*, EAcLayoutProfileAction>& Candidate : Actions)
	{
		Action = Op == Candidate.Key ? &Candidate : Action;
	}
	// ADR 0046 tooling: a session read-only scope, so a capture run's reset writes no file.
#if UE_BUILD_SHIPPING
	const bool bReadOnlyOp = false;
	const TCHAR* const OpList = TEXT("profile needs op=status, reset, revert, save_default or copy");
#else
	const bool bReadOnlyOp = Op == TEXT("readonly");
	const TCHAR* const OpList = TEXT("profile needs op=status, reset, revert, save_default, copy or readonly");
#endif
	if (Action == nullptr && Op != TEXT("status") && !bReadOnlyOp)
	{
		OutError = OpList;
		return false;
	}
	if (Params.HasField(TEXT("gid")) && (Action == nullptr || Action->Value != EAcLayoutProfileAction::CopyFromCharacter))
	{
		OutError = TEXT("gid is a parameter of profile copy only");
		return false;
	}
	bool bReadOnlyOn = false;
	if (bReadOnlyOp && !AcParseProfileReadOnlyValue(Params, bReadOnlyOn, OutError))
	{
		return false;
	}
	if (!bReadOnlyOp && Params.HasField(TEXT("value")))
	{
		OutError = TEXT("value is a parameter of profile readonly only");
		return false;
	}
	UAcUiWindowManager* WindowManager = UAcUiWindowManager::Get(&World);
	if (WindowManager == nullptr)
	{
		OutError = TEXT("the game world has no window manager");
		return false;
	}
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("op"), TEXT("profile"));
	Json->SetStringField(TEXT("profile_op"), Op);
	if (bReadOnlyOp)
	{
		// In or out of world: it lasts the play session, until turned off.
		if (!WindowManager->SetLayoutSessionReadOnly(bReadOnlyOn))
		{
			OutError = TEXT("the layout profile cannot go read-only yet: the player's waiting layout change "
				"could not be written and is queued for a retry; try again in a few seconds");
			return false;
		}
		Json->SetStringField(TEXT("message"), bReadOnlyOn
			? TEXT("The layout profile writes nothing until readonly is turned off or play ends.")
			: TEXT("The layout profile writes again; its files were read again."));
	}
	if (Action != nullptr)
	{
		uint32 SourceGid = 0u;
		if (Action->Value == EAcLayoutProfileAction::CopyFromCharacter && !ParseProfileGid(Params, SourceGid, OutError))
		{
			return false;
		}
		FString Message;
		if (!WindowManager->RunLayoutProfileAction(Action->Value, SourceGid, Message))
		{
			OutError = Message;
			return false;
		}
		Json->SetStringField(TEXT("message"), Message);
	}
	WriteProfileStatus(WindowManager->GetLayoutProfiles(), *Json);
	OutResult.Json = Json;
	return true;
}

void AcUiCommand::WriteProfileStatus(const FAcLayoutProfileStore& Profiles, FJsonObject& OutJson)
{
	OutJson.SetBoolField(TEXT("active"), Profiles.IsActive());
	OutJson.SetStringField(TEXT("gid"), Profiles.IsActive() ? FString::Printf(TEXT("%08X"), Profiles.GetGid()) : FString());
	OutJson.SetNumberField(TEXT("generation"), Profiles.GetGeneration());
	OutJson.SetBoolField(TEXT("writable"), Profiles.IsWritable());
	OutJson.SetBoolField(TEXT("session_read_only"), Profiles.IsSessionReadOnly());
	OutJson.SetBoolField(TEXT("pending_write"), Profiles.HasPendingWrite());
	OutJson.SetStringField(TEXT("diagnostic"), Profiles.GetDiagnostic());
	if (!Profiles.IsActive())
	{
		return;
	}
	const EAcLayoutSource Source = Profiles.GetProfileSource();
	OutJson.SetStringField(TEXT("source"), Source == EAcLayoutSource::Character ? TEXT("character")
		: Source == EAcLayoutSource::Account ? TEXT("account") : TEXT("game"));
	OutJson.SetStringField(TEXT("directory"), Profiles.GetAccountToken().IsEmpty()
		? FString() : Profiles.GetLayoutDirectory());
	// The character file's top-level `character` (ADR 0046 P5-4): empty while it follows the account default.
	OutJson.SetStringField(TEXT("character"), Profiles.GetCharacterFileName());
	// Every registered panel's resolved entry: where it comes from, its place and its look; Chat's tabs, each
	// chat tab's own window, and the effect pins.
	TArray<TSharedPtr<FJsonValue>> Panels;
	TArray<FName> Ids;
	for (const FAcUiPanelDescriptor& Descriptor : AcUiPanels::GetDescriptors())
	{
		Ids.Add(Descriptor.Id);
	}
	if (const FAcLayoutEntry* Chat = Profiles.Find(AcLayoutProfileFormat::ChatPanelKey))
	{
		for (const FAcLayoutChatTab& Tab : Chat->ChatTabs)
		{
			Ids.AddUnique(FName(*(FString(AcLayoutProfileFormat::ChatPanelKey) + TEXT(".") + Tab.Id)));
		}
	}
	for (const FName Id : Ids)
	{
		const FAcLayoutEntry* Entry = Profiles.Find(Id);
		if (!Entry)
		{
			continue;
		}
		const TSharedRef<FJsonObject> Panel = MakeShared<FJsonObject>();
		Panel->SetStringField(TEXT("id"), Id.ToString());
		Panel->SetStringField(TEXT("source"),
			Profiles.FindSource(Id) == EAcLayoutSource::Character ? TEXT("character") : TEXT("account"));
		if (Entry->bHasChatTabs)
		{
			TArray<TSharedPtr<FJsonValue>> Tabs;
			for (const FAcLayoutChatTab& Tab : Entry->ChatTabs)
			{
				const TSharedRef<FJsonObject> TabJson = MakeShared<FJsonObject>();
				TabJson->SetStringField(TEXT("id"), Tab.Id);
				TabJson->SetStringField(TEXT("name"), Tab.Name);
				TArray<TSharedPtr<FJsonValue>> Filters;
				for (const FString& Filter : Tab.Filters)
				{
					Filters.Add(MakeShared<FJsonValueString>(Filter));
				}
				TabJson->SetArrayField(TEXT("filters"), Filters);
				Tabs.Add(MakeShared<FJsonValueObject>(TabJson));
			}
			Panel->SetArrayField(TEXT("tabs"), Tabs);
		}
		if (Entry->bHasEffectPins)
		{
			// As the file writes them: category, spell, name and icon per pin, in pin order.
			Panel->SetField(TEXT("pins"), AcLayoutProfileFormat::EffectPinsToJson(Entry->EffectPins));
		}
		if (Entry->bHasAnchor)
		{
			Panel->SetField(TEXT("anchor"), AcProfilePair(Entry->Anchor));
		}
		if (Entry->bHasSize)
		{
			Panel->SetField(TEXT("size"), AcProfilePair(Entry->Size));
		}
		if (Entry->bHasDetached)
		{
			Panel->SetBoolField(TEXT("detached"), Entry->bDetached);
		}
		// ADR 0046 P5-3 and #2402: a HUD element's look and options, exactly as held (the panel clamps what it applies).
		if (Entry->bHasVisible)
		{
			Panel->SetBoolField(TEXT("visible"), Entry->bVisible);
		}
		if (Entry->bHasScale)
		{
			Panel->SetNumberField(TEXT("scale"), Entry->Scale);
		}
		if (Entry->bHasOpacity)
		{
			Panel->SetNumberField(TEXT("opacity"), Entry->Opacity);
		}
		if (Entry->Options->Values.Num() > 0)
		{
			const TSharedRef<FJsonObject> Options = MakeShared<FJsonObject>();
			Options->Values = Entry->Options->Values;
			Panel->SetObjectField(TEXT("options"), Options);
		}
		Panels.Add(MakeShared<FJsonValueObject>(Panel));
	}
	OutJson.SetArrayField(TEXT("panels"), Panels);
}
