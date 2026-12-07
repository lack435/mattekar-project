#include "AcRetailOptionsDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcOptionsRetailLayout.h"
#include "AcOriginalViewKeymap.h"
#include "AcRetailIndicatorsDomain.h"
#include "AcRetailOptionsConfig.h"
#include "AcUiModel.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "MattekarSettingsSubsystem.h"

/**
 * Gameplay Options actions (re/wire/ui-options.md). The exits use the shared session actions and Configure Keyboard
 * opens the hosted retail editor. Use Mouse Turning Settings immediately saves the retail preset.
 */
EAcRetailOptionsCommand UAcRetailOptionsDomain::FindGameplayCommand(uint32 ElementId)
{
	using namespace AcOptionsRetail::Gameplay;
	switch (ElementId)
	{
	case LeaveWorld:
		return EAcRetailOptionsCommand::ReturnToCharacterSelect;
	case Quit:
		return EAcRetailOptionsCommand::QuitGame;
	case Keyboard:
		return EAcRetailOptionsCommand::OpenKeyboard;
	case MouseTurning:
		return EAcRetailOptionsCommand::ApplyMouseTurningPreset;
	default:
		return EAcRetailOptionsCommand::None;
	}
}

void UAcRetailOptionsDomain::RunCommand(EAcRetailOptionsCommand Command)
{
	if (Command == EAcRetailOptionsCommand::OpenKeyboard)
	{
		OpenKeyboard();
		return;
	}
	if (Command == EAcRetailOptionsCommand::ApplyMouseTurningPreset)
	{
		ApplyMouseTurningPreset();
		return;
	}
	if (Command == EAcRetailOptionsCommand::ReturnToCharacterSelect)
	{
		if (UAcRetailIndicatorsDomain* Indicators = Subsystem ? Subsystem->GetDomain<UAcRetailIndicatorsDomain>() : nullptr)
		{
			Indicators->RequestLogoffConfirmation();
		}
		return;
	}
	if (Command != EAcRetailOptionsCommand::QuitGame)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	if (UMattekarSettingsSubsystem* Settings = GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr)
	{
		Settings->RequestQuitDesktop();
	}
}

void UAcRetailOptionsDomain::ApplyMouseTurningPreset()
{
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	FAcOriginalViewKeymap Before;
	if (!Input || !Config || !Input->CopyOriginalViewKeymap(Before))
	{
		return;
	}
	FAcOriginalViewKeymap Keymap = Before;
	Keymap.ApplyMouseTurningPreset();
	const bool bBindingsChanged = !Keymap.Equals(Before);
	FString Error;
	bool bConfigChanged = false;
	const bool bKeymapApplied = Input->ApplyOriginalViewKeymap(Keymap, Error);
	const bool bApplied = bKeymapApplied && Config->ApplyMouseTurningPreset(bConfigChanged);
	if (!bApplied && bKeymapApplied && bBindingsChanged)
	{
		Input->ApplyOriginalViewKeymap(Before, Error);
	}
	if (!bApplied || bConfigChanged || bBindingsChanged)
	{
		if (UAcUiModel* Model = Subsystem->GetUiModel())
		{
			FAcUiSystemMessage Message;
			Message.ChatType = 7;
			Message.Text = bApplied ? TEXT("Mouse turning settings applied.") : TEXT("Could not save mouse turning settings.");
			Model->OnSystemMessage.Broadcast(Message);
		}
	}
}
