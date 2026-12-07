#include "AcMenuBarDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterDomain.h"
#include "AcCharacterModel.h"
#include "AcFrameContext.h"
#include "AcLobbyDomain.h"
#include "AcMenuBarWidget.h"
#include "AcRetailUiDomain.h"
#include "AcUiModel.h"
#include "AcUiWindowManager.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"

#define LOCTEXT_NAMESPACE "MattekarMenuBar"

static const FName GAcMenuBarSystemMenuId(TEXT("SystemMenu"));
/** #7432: the stance hotkey's action, whose request and binding the stance button shares. */
static const FName GAcMenuBarStanceAction(TEXT("combat.toggle"));

/** Retail's combat-mode value (1 peace, 2 melee, 4 missile, 8 magic) as a stance; anything else reads as peace. */
static EAcMenuBarStance AcMenuBarStanceFromRetail(uint32 Mode)
{
	switch (Mode)
	{
	case 2u:
		return EAcMenuBarStance::Melee;
	case 4u:
		return EAcMenuBarStance::Missile;
	case 8u:
		return EAcMenuBarStance::Magic;
	default:
		return EAcMenuBarStance::Peace;
	}
}

TConstArrayView<FAcMenuBarEntry> UAcMenuBarDomain::GetEntries()
{
	// The user's Q7(a) on #2187: these seven, in this order, and Edit HUD (ADR 0046 P5-1, #2304 Q1(a)) between
	// the Map and the System Menu, its glyph the user's E1 (a window pane with a four-way move arrow).
	static const FAcMenuBarEntry Entries[] = {
		{TEXT("Inventory"), TEXT("MenuBarInventory"), LOCTEXT("Inventory", "Inventory"), TEXT("Inventory")},
		{TEXT("CharacterSheet"), TEXT("MenuBarCharacter"), LOCTEXT("Character", "Character"), TEXT("Character")},
		{TEXT("Magic"), TEXT("MenuBarMagic"), LOCTEXT("Magic", "Magic"), TEXT("Magic")},
		{TEXT("Social"), TEXT("MenuBarSocial"), LOCTEXT("Social", "Social"), TEXT("Social")},
		{TEXT("Journal"), TEXT("MenuBarJournal"), LOCTEXT("Journal", "Journal"), TEXT("Journal")},
		{TEXT("Map"), TEXT("MenuBarMap"), LOCTEXT("Map", "Map"), TEXT("Map")},
		{AcUiPanels::EditHudPanelId, TEXT("MenuBarEditHud"), LOCTEXT("EditHud", "Edit HUD"), TEXT("EditHud")},
		{GAcMenuBarSystemMenuId, TEXT("MenuBarSystemMenu"), LOCTEXT("SystemMenu", "System Menu"), TEXT("System")},
	};
	return MakeArrayView(Entries);
}

int32 UAcMenuBarDomain::FindEntryIndex(FName PanelId)
{
	const TConstArrayView<FAcMenuBarEntry> Entries = GetEntries();
	for (int32 Index = 0; Index < Entries.Num(); ++Index)
	{
		if (Entries[Index].PanelId == PanelId)
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

TArray<FAcMenuBarButtonState> UAcMenuBarDomain::ResolveButtons(const FAcMenuBarReading& Reading)
{
	TArray<FAcMenuBarButtonState> States;
	for (const FAcMenuBarEntry& Entry : GetEntries())
	{
		FAcMenuBarButtonState& State = States.AddDefaulted_GetRef();
		State.PanelId = Entry.PanelId;
		const FAcMenuBarPanelReading* Panel = Reading.Panels.FindByPredicate(
			[&Entry](const FAcMenuBarPanelReading& Candidate) { return Candidate.PanelId == Entry.PanelId; });
		State.bOpen = Panel && Panel->bOpen;
		// The System Menu's key is Escape, which no binding names; every other hint is the committed binding.
		State.KeyHint = Entry.PanelId == GAcMenuBarSystemMenuId ? LOCTEXT("EscapeHint", "Esc").ToString()
			: (Panel ? Panel->KeyHint : FString());
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(Entry.PanelId);
		if (!Descriptor)
		{
			continue;
		}
		// The one rule Control applies: a toggle that opens is gated, a toggle that closes never is.
		FAcUiGateInputs Gate = Reading.Gate;
		Gate.Tier = Descriptor->Tier;
		Gate.bHasRetailWindow = UAcRetailUiDomain::HostsPanel(Entry.PanelId);
		const FAcUiControlResolution Resolution = AcUiPanels::ResolveGatedOp(EAcUiPanelOp::Toggle,
			Descriptor->Control, State.bOpen, false, Gate);
		State.bEnabled = Resolution.Decision != EAcUiControlDecision::None;
	}
	return States;
}

FAcMenuBarStanceState UAcMenuBarDomain::ResolveStance(const FAcMenuBarStanceReading& Reading)
{
	FAcMenuBarStanceState State;
	State.KeyHint = Reading.KeyHint;
	State.bEnabled = Reading.bKnown;
	if (!Reading.bKnown)
	{
		return State;
	}
	// A change shows where it is going, faded, until the character's own stance arrives there (#7432: the button can
	// never claim a stance the character has not reached).
	State.bPending = Reading.RequestedMode != 0u && Reading.RequestedMode != Reading.Mode;
	State.Shown = AcMenuBarStanceFromRetail(State.bPending ? Reading.RequestedMode : Reading.Mode);
	return State;
}

void UAcMenuBarDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	// Registered after the character domain, so its model exists; a credit change repaints Character's tooltip at once.
	const UAcCharacterDomain* Character = Owner.GetDomain<UAcCharacterDomain>();
	CharacterModel = Character ? Character->GetModel() : nullptr;
	if (CharacterModel)
	{
		CharacterModel->OnCharacterChanged.AddUniqueDynamic(this, &UAcMenuBarDomain::HandleCharacterChanged);
	}
}

void UAcMenuBarDomain::Deinitialize()
{
	if (CharacterModel)
	{
		CharacterModel->OnCharacterChanged.RemoveDynamic(this, &UAcMenuBarDomain::HandleCharacterChanged);
	}
	CharacterModel = nullptr;
	TeardownWidget();
	Subsystem = nullptr;
	Buttons.Reset();
	Stance = FAcMenuBarStanceState();
}

void UAcMenuBarDomain::HandleCharacterChanged()
{
	if (Widget)
	{
		Refresh();
	}
}

void UAcMenuBarDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (!Subsystem)
	{
		return;
	}
	// The bar shows in world only, like the rest of the HUD.
	if (!Ctx.bInWorld)
	{
		TeardownWidget();
		return;
	}
	const bool bCreated = !Widget;
	EnsureWidget();
	SinceRefresh += Dt;
	if (bCreated || SinceRefresh >= RefreshSeconds)
	{
		Refresh();
	}
}

void UAcMenuBarDomain::OnBridgeLost()
{
	TeardownWidget();
}

bool UAcMenuBarDomain::ToggleFromBar(FName PanelId)
{
	// Read the state the click was made against, so a toggle never acts on a stale enable.
	Refresh();
	const FAcMenuBarButtonState* State = Buttons.FindByPredicate(
		[PanelId](const FAcMenuBarButtonState& Candidate) { return Candidate.PanelId == PanelId; });
	if (!State || !State->bEnabled)
	{
		// D4 (#2225): a gated button is disabled and says nothing.
		return false;
	}
	FAcUiControlOutcome Outcome;
	const bool bToggled = ToggleOverride ? ToggleOverride(PanelId, Outcome) : ToggleLive(PanelId, Outcome);
	Refresh();
	return bToggled;
}

bool UAcMenuBarDomain::ToggleStanceFromBar()
{
	Refresh();
	if (!Stance.bEnabled)
	{
		return false;
	}
	// The hotkey's own request: a change already on its way is refused there, in the hotkey's words.
	const bool bTaken = StanceToggleOverride ? StanceToggleOverride() : ToggleStanceLive();
	Refresh();
	return bTaken;
}

void UAcMenuBarDomain::Refresh()
{
	SinceRefresh = 0.0;
	FAcMenuBarReading Reading;
	const bool bRead = ReadOverride ? ReadOverride(Reading) : ReadLive(Reading);
	if (!bRead)
	{
		// Nothing to read (no viewport): every button stays as it was painted.
		return;
	}
	Buttons = ResolveButtons(Reading);
	Stance = ResolveStance(Reading.Stance);
	SkillCredits = FMath::Max(0, Reading.SkillCredits);
	if (Widget)
	{
		Widget->ShowButtons(Buttons, SkillCredits);
		Widget->ShowStance(Stance);
	}
}

bool UAcMenuBarDomain::ReadLive(FAcMenuBarReading& OutReading) const
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	FAcUiSnapshot Snapshot;
	if (!World || !AcUiPanels::Snapshot(*World, Snapshot))
	{
		return false;
	}
	OutReading.Gate = AcUiPanels::ReadGate(*World, Snapshot);
	for (const FAcUiPanelState& State : Snapshot.Panels)
	{
		if (FindEntryIndex(State.Id) != INDEX_NONE)
		{
			OutReading.Panels.Add(FAcMenuBarPanelReading{State.Id, State.bOpen, State.KeyHint});
		}
	}
	OutReading.SkillCredits = CharacterModel && CharacterModel->IsValid() ? CharacterModel->GetAvailableSkillCredits() : 0;
	ReadStanceLive(OutReading.Stance);
	return true;
}

void UAcMenuBarDomain::ReadStanceLive(FAcMenuBarStanceReading& OutReading) const
{
	if (!Subsystem)
	{
		return;
	}
	// The stance the hotkey path reads (UAcActionBarDomain gives the input layer the same value, #3698).
	if (const UAcUiModel* Model = Subsystem->GetUiModel())
	{
		const FAcUiActionBarState& Bar = Model->GetActionBar();
		OutReading.bKnown = Bar.bValid;
		OutReading.Mode = static_cast<uint32>(Bar.CombatMode);
	}
	// A native change on its way (none on the retail backend, which publishes no pending stance).
	if (const UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>())
	{
		OutReading.RequestedMode = Lobby->ReadNativeRequestedCombatMode();
	}
	if (const UAcBridgeInput* Input = Subsystem->GetInputSource())
	{
		OutReading.KeyHint = Input->GetCommittedActionDisplayString(GAcMenuBarStanceAction);
	}
}

bool UAcMenuBarDomain::ToggleStanceLive() const
{
	// The request the stance hotkey and retail's toolbar stance button send (6 button writes for a click, as the
	// retail toolbar's; the native backend takes one toggle either way).
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	return Input && Input->RequestCombatToggle(6);
}

bool UAcMenuBarDomain::ToggleLive(FName PanelId, FAcUiControlOutcome& OutOutcome) const
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	return World && AcUiPanels::Control(*World, PanelId, EAcUiPanelOp::Toggle, INDEX_NONE, OutOutcome) &&
		OutOutcome.Resolution.Decision != EAcUiControlDecision::None;
}

void UAcMenuBarDomain::EnsureWidget()
{
	if (Widget)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World || !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	Widget = CreateWidget<UAcMenuBarWidget>(World, UAcMenuBarWidget::StaticClass());
	if (Widget)
	{
		Widget->SetMenuBarDomain(this);
		UAcUiWindowManager::PresentIn(Subsystem, Widget);
	}
}

void UAcMenuBarDomain::TeardownWidget()
{
	if (Widget)
	{
		Widget->SetMenuBarDomain(nullptr);
		Widget->RemoveFromParent();
		Widget = nullptr;
	}
	SinceRefresh = 0.0;
}

#undef LOCTEXT_NAMESPACE
