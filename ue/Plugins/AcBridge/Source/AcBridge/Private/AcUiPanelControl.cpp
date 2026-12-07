#include "AcUiPanelRegistry.h"

#include "AcBridgeSubsystem.h"
#include "AcLegacyViewDomain.h"
#include "AcRetailUiDomain.h"
#include "AcUiWindowManager.h"
#include "MattekarMapSubsystem.h"
#include "MattekarSettingsSubsystem.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"

/**
 * ADR 0046 panel control. Every request resolves to one of the owner functions the panel's
 * own key or button already calls, so an agent drives the same path a player does: a window
 * through the hooks its domain registered with the window manager (FAcUiWindowHooks), the
 * System Menu through the settings subsystem.
 */

FAcUiControlResolution AcUiPanels::ResolveOp(EAcUiPanelOp Op, EAcUiPanelControl Control,
	bool bOpenNow, bool bHasTab)
{
	using EDecision = EAcUiControlDecision;
	using EResult = EAcUiControlResult;
	auto Resolve = [](EDecision Decision, EResult Result)
	{
		FAcUiControlResolution Resolution;
		Resolution.Decision = Decision;
		Resolution.Result = Result;
		return Resolution;
	};
	auto Refuse = [](EAcUiControlRefusal Refusal)
	{
		FAcUiControlResolution Resolution;
		Resolution.Refusal = Refusal;
		return Resolution;
	};
	if (Control == EAcUiPanelControl::ReadOnly)
	{
		return Refuse(EAcUiControlRefusal::ReadOnly);
	}
	if (Op == EAcUiPanelOp::Toggle && Control != EAcUiPanelControl::CloseOnly)
	{
		// The owner's toggle is what the panel's key calls.
		return Resolve(EDecision::CallToggle, bOpenNow ? EResult::Closed : EResult::Opened);
	}
	// A request that ends with the panel closed is decided by state alone.
	if (Op == EAcUiPanelOp::Close || (Op == EAcUiPanelOp::Toggle && bOpenNow))
	{
		if (!bOpenNow)
		{
			return Resolve(EDecision::None, EResult::AlreadyClosed);
		}
		// A toggle-only owner has no close function; its toggle closes an open window.
		return Resolve(Control == EAcUiPanelControl::ToggleOnly ? EDecision::CallToggle : EDecision::CallClose,
			EResult::Closed);
	}
	if (Control == EAcUiPanelControl::CloseOnly)
	{
		// Opened only by game context (a server-opened container, a crafting session).
		return Refuse(EAcUiControlRefusal::RequiresContext);
	}
	const EResult Opened = bOpenNow ? EResult::AlreadyOpen : EResult::Opened;
	if (Op == EAcUiPanelOp::Open && bHasTab)
	{
		// The tab is honoured even when the window is already open.
		return Resolve(EDecision::CallShowTab, Opened);
	}
	if (bOpenNow)
	{
		return Resolve(EDecision::None, EResult::AlreadyOpen);
	}
	return Resolve(Control == EAcUiPanelControl::ToggleOnly ? EDecision::CallToggle : EDecision::CallOpen,
		Opened);
}

EAcUiControlRefusal AcUiPanels::EvaluateGate(const FAcUiGateInputs& Inputs)
{
	if (Inputs.Tier == EAcUiTier::Shell)
	{
		return EAcUiControlRefusal::None;
	}
	if (!Inputs.bInWorld)
	{
		return EAcUiControlRefusal::NotInWorld;
	}
	if (Inputs.bShellOpen)
	{
		return EAcUiControlRefusal::ShellOpen;
	}
	// Original View exclusive hides every window, not only the map; while it hosts retail's UI only the windows it hosts open.
	// Hosting retail's UI also collapses Mattekar's HUD, so a HUD-tier panel that opens (Edit HUD, #5893) is refused too.
	const bool bWindow = Inputs.Tier == EAcUiTier::Window || Inputs.Tier == EAcUiTier::Contextual;
	const bool bAllowed = Inputs.bRetailUiHosted ? Inputs.bHasRetailWindow : Inputs.bPresentationAllowed;
	if ((bWindow || Inputs.bRetailUiHosted) && !bAllowed)
	{
		return EAcUiControlRefusal::PresentationNotAllowed;
	}
	return EAcUiControlRefusal::None;
}

FAcUiControlResolution AcUiPanels::ResolveGatedOp(EAcUiPanelOp Op, EAcUiPanelControl Control,
	bool bOpenNow, bool bHasTab, const FAcUiGateInputs& Gate)
{
	FAcUiControlResolution Resolution = ResolveOp(Op, Control, bOpenNow, bHasTab);
	const EAcUiControlDecision Decision = Resolution.Decision;
	const bool bOpens = Decision == EAcUiControlDecision::CallOpen ||
		(!bOpenNow && (Decision == EAcUiControlDecision::CallToggle ||
			Decision == EAcUiControlDecision::CallShowTab));
	if (!bOpens)
	{
		return Resolution;
	}
	const EAcUiControlRefusal Refusal = EvaluateGate(Gate);
	if (Refusal != EAcUiControlRefusal::None)
	{
		Resolution = FAcUiControlResolution();
		Resolution.Refusal = Refusal;
	}
	return Resolution;
}

template <typename SubsystemType>
static SubsystemType* FindUiOwnerSubsystem(UWorld& World)
{
	const UGameInstance* GameInstance = World.GetGameInstance();
	return GameInstance ? GameInstance->GetSubsystem<SubsystemType>() : nullptr;
}

FAcUiGateInputs AcUiPanels::ReadGate(UWorld& World, const FAcUiSnapshot& Snapshot)
{
	FAcUiGateInputs Gate;
	Gate.bInWorld = Snapshot.Presentation == EAcUiPresentation::InWorld;
	const UMattekarSettingsSubsystem* Settings = FindUiOwnerSubsystem<UMattekarSettingsSubsystem>(World);
	Gate.bShellOpen = Settings && Settings->IsSystemMenuOpen();
	const UMattekarMapSubsystem* Map = FindUiOwnerSubsystem<UMattekarMapSubsystem>(World);
	Gate.bPresentationAllowed = !Map || Map->IsPresentationAllowed();
	const UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	const UAcLegacyViewDomain* Legacy = Bridge ? Bridge->GetDomain<UAcLegacyViewDomain>() : nullptr;
	Gate.bRetailUiHosted = Legacy && Legacy->IsRetailUiHosted();
	return Gate;
}

static const FName GAcUiControlSystemMenuId(TEXT("SystemMenu"));

/**
 * The System Menu is a shell, not a window: it stays in this facade (the tool is an external
 * consumer), calling the settings subsystem the way the Escape key does.
 */
static bool ControlUiSystemMenu(UWorld& World, EAcUiControlDecision Decision, FAcUiControlOutcome& Outcome)
{
	UMattekarSettingsSubsystem* Settings = FindUiOwnerSubsystem<UMattekarSettingsSubsystem>(World);
	if (!Settings)
	{
		return false;
	}
	const bool bOpen = Decision == EAcUiControlDecision::CallOpen ||
		(Decision == EAcUiControlDecision::CallToggle && !Settings->IsSystemMenuOpen());
	if (bOpen)
	{
		Outcome.Via = TEXT("UMattekarSettingsSubsystem::OpenSystemMenu");
		return Settings->OpenSystemMenu();
	}
	if (Decision == EAcUiControlDecision::CallClose || Decision == EAcUiControlDecision::CallToggle)
	{
		Settings->CloseSystemMenu();
		Outcome.Via = TEXT("UMattekarSettingsSubsystem::CloseSystemMenu");
		return true;
	}
	return false;
}

int32 AcUiPanels::GetTabCount(UWorld& World, FName Id)
{
	const UAcUiWindowManager* WindowManager = UAcUiWindowManager::Get(&World);
	const FAcUiWindowHooks* Hooks = WindowManager != nullptr ? WindowManager->FindWindowHooks(Id) : nullptr;
	return Hooks != nullptr ? Hooks->TabCount : 0;
}

bool AcUiPanels::Control(UWorld& World, FName Id, EAcUiPanelOp Op, int32 Tab,
	FAcUiControlOutcome& OutOutcome)
{
	OutOutcome = FAcUiControlOutcome();
	const FAcUiPanelDescriptor* Descriptor = FindDescriptor(Id);
	if (!Descriptor)
	{
		return false;
	}
	FAcUiSnapshot Before;
	Snapshot(World, Before);
	const FAcUiPanelState* State = Before.Panels.FindByPredicate(
		[Id](const FAcUiPanelState& Candidate) { return Candidate.Id == Id; });
	const bool bOpenNow = State && State->bOpen;
	FAcUiGateInputs Gate = ReadGate(World, Before);
	Gate.Tier = Descriptor->Tier;
	Gate.bHasRetailWindow = UAcRetailUiDomain::HostsPanel(Id);
	OutOutcome.Resolution = ResolveGatedOp(Op, Descriptor->Control, bOpenNow, Tab != INDEX_NONE, Gate);
	FAcUiControlResolution& Resolution = OutOutcome.Resolution;
	if (Resolution.Decision == EAcUiControlDecision::None)
	{
		return true;
	}
	// Windows through the hooks their owning domains registered with the window manager.
	UAcUiWindowManager* WindowManager = UAcUiWindowManager::Get(&World);
	const bool bActed = Id == GAcUiControlSystemMenuId
		? ControlUiSystemMenu(World, Resolution.Decision, OutOutcome)
		: WindowManager != nullptr && WindowManager->RunWindowHook(Id, Resolution.Decision, Tab, OutOutcome);
	if (!bActed)
	{
		Resolution.Result = EAcUiControlResult::Refused;
		Resolution.Refusal = EAcUiControlRefusal::Unavailable;
		return true;
	}
	if (OutOutcome.bHasSubmitted)
	{
		Resolution.Result = EAcUiControlResult::Requested;
		return true;
	}
	// The owner functions act synchronously; one that did nothing (no widget yet) is
	// reported as unavailable rather than assumed to have worked.
	FAcUiPanelState After;
	const bool bOpenAfter = DescribePanel(World, Id, After) && After.bOpen;
	const bool bExpectOpen = Resolution.Result == EAcUiControlResult::Opened ||
		Resolution.Result == EAcUiControlResult::AlreadyOpen;
	if (bOpenAfter != bExpectOpen)
	{
		Resolution.Result = EAcUiControlResult::Refused;
		Resolution.Refusal = EAcUiControlRefusal::Unavailable;
	}
	return true;
}

bool AcUiPanels::FocusGame(UWorld& World)
{
	if (!FSlateApplication::IsInitialized() || !World.GetGameViewport())
	{
		return false;
	}
	FSlateApplication::Get().SetAllUserFocusToGameViewport(EFocusCause::SetDirectly);
	return true;
}

bool AcUiPanels::Escape(UWorld& World, FAcUiEscapeOutcome& OutOutcome)
{
	OutOutcome = FAcUiEscapeOutcome();
	UMattekarSettingsSubsystem* Settings = FindUiOwnerSubsystem<UMattekarSettingsSubsystem>(World);
	FAcUiSnapshot Before;
	if (!Settings || !Snapshot(World, Before))
	{
		return false;
	}
	OutOutcome.StackBefore = Before.EscapeStack;
	OutOutcome.bHandled = Settings->HandleEscape();
	FAcUiSnapshot After;
	Snapshot(World, After);
	OutOutcome.Consumer = After.LastEscapeConsumer;
	OutOutcome.StackAfter = After.EscapeStack;
	return true;
}

const TCHAR* AcUiPanels::ControlResultJsonName(EAcUiControlResult Result)
{
	switch (Result)
	{
	case EAcUiControlResult::Opened: return TEXT("opened");
	case EAcUiControlResult::Closed: return TEXT("closed");
	case EAcUiControlResult::AlreadyOpen: return TEXT("already_open");
	case EAcUiControlResult::AlreadyClosed: return TEXT("already_closed");
	case EAcUiControlResult::Requested: return TEXT("requested");
	case EAcUiControlResult::Refused: return TEXT("refused");
	}
	return TEXT("refused");
}

const TCHAR* AcUiPanels::ControlRefusalJsonName(EAcUiControlRefusal Refusal)
{
	switch (Refusal)
	{
	case EAcUiControlRefusal::None: return TEXT("none");
	case EAcUiControlRefusal::NotInWorld: return TEXT("not_in_world");
	case EAcUiControlRefusal::ShellOpen: return TEXT("shell_open");
	case EAcUiControlRefusal::PresentationNotAllowed: return TEXT("presentation_not_allowed");
	case EAcUiControlRefusal::RequiresContext: return TEXT("requires_context");
	case EAcUiControlRefusal::ReadOnly: return TEXT("read_only");
	case EAcUiControlRefusal::Unavailable: return TEXT("unavailable");
	}
	return TEXT("none");
}
