#include "AcPreWorldDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcLobbyDomain.h"
#include "AcNativeSessionTypes.h"
#include "AcRetailRosterScreen.h"
#include "AcRetailCreationScreen.h"
#include "AcCharacterPreviewStage.h"
#include "AcTeleportGate.h"
#include "AcUiZBands.h"
#include "Engine/World.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"

bool UAcPreWorldDomain::HandleNativeRosterViewKey(const FKeyEvent& Event)
{
	const FKey Key = Event.GetKey();
	if ((Key != EKeys::G && Key != EKeys::F7) || Event.IsAltDown() || Event.IsControlDown() ||
		Event.IsShiftDown() || Event.IsCommandDown() || !Lobby || !Model || !Model->IsValid() || Model->IsStale() ||
		(Model->GetMode() != EAcPreWorldPresentationMode::CharacterList &&
		 Model->GetMode() != EAcPreWorldPresentationMode::Creating))
	{
		return false;
	}
	const FAcNativeSessionUpdate* Update = Lobby->GetNativeUpdate();
	const UAcTeleportGate* Portal = Subsystem ? Subsystem->GetDomain<UAcTeleportGate>() : nullptr;
	if (!Update || Update->Phase != EAcNativeSessionPhase::CharacterList ||
		(Portal && Portal->IsPreWorldPresentationPending()))
	{
		return false;
	}
	if (Event.IsRepeat())
	{
		return true;
	}
	if (RetailRosterScreen || RetailCreationScreen)
	{
		bPreferRetailRoster = false;
		TeardownRetailRosterScreen();
		EnsureScreen();
		RestoreScreenFocusAfterModal();
	}
	else
	{
		bPreferRetailRoster = Model->GetMode() == EAcPreWorldPresentationMode::Creating
			? EnsureRetailCreationScreen() : EnsureRetailRosterScreen();
	}
	return true;
}

bool UAcPreWorldDomain::EnsureRetailRosterScreen()
{
	if (RetailRosterScreen)
	{
		return true;
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	UAcRetailRosterScreen* Candidate = CreateWidget<UAcRetailRosterScreen>(World, UAcRetailRosterScreen::StaticClass());
	const FAcNativeSessionUpdate* Update = Lobby->GetNativeUpdate();
	if (!Candidate || !Update || !Candidate->Prepare(*this, Update->WorldName))
	{
		return false;
	}
	Candidate->AddToViewport(AcUiZBands::PreWorld);
	if (!Candidate->IsInViewport())
	{
		return false;
	}
	TeardownRetailRosterScreen();
	RetailRosterScreen = Candidate;
	TeardownScreen();
	CoveredWorldRendering.SetViewport(World->GetGameViewport());
	RetailRosterScreen->SetKeyboardFocus();
	return true;
}

void UAcPreWorldDomain::TeardownRetailRosterScreen()
{
	if (RetailCreationScreen)
	{
		RetailCreationScreen->RemoveFromParent();
		RetailCreationScreen = nullptr;
		CoveredWorldRendering.SetViewport(nullptr);
	}
	if (RetailRosterScreen)
	{
		RetailRosterScreen->RemoveFromParent();
		RetailRosterScreen = nullptr;
		CoveredWorldRendering.SetViewport(nullptr);
	}
}

bool UAcPreWorldDomain::EnsureRetailCreationScreen()
{
	if (RetailCreationScreen) { return true; }
	UWorld* World = GetWorld();
	if (!World || !NativeCreation) { return false; }
	UAcRetailCreationScreen* Candidate = CreateWidget<UAcRetailCreationScreen>(World, UAcRetailCreationScreen::StaticClass());
	if (!Candidate || !Candidate->Prepare(*this)) { return false; }
	Candidate->AddToViewport(AcUiZBands::PreWorld);
	if (!Candidate->IsInViewport()) { return false; }
	TeardownRetailRosterScreen();
	RetailCreationScreen = Candidate;
	RetailCreationScreen->SetPreviewFigure(PreviewStage ? PreviewStage->GetFigureMaterial() : nullptr);
	TeardownScreen();
	CoveredWorldRendering.SetViewport(World->GetGameViewport());
	RetailCreationScreen->SetKeyboardFocus();
	return true;
}
