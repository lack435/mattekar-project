#include "AcFreeCameraCommand.h"

#include "AcBridgeEditorLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCinematicCameraDomain.h"

#include "Editor.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/Commands.h"
#include "Framework/Commands/InputBindingManager.h"
#include "Framework/Commands/UICommandList.h"
#include "Kismet2/DebuggerCommands.h"
#include "Misc/AutomationTest.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "AcFreeCameraCommand"

class FAcFreeCameraCommands final : public TCommands<FAcFreeCameraCommands>
{
public:
	FAcFreeCameraCommands()
		: TCommands(TEXT("MattekarPlay"), LOCTEXT("Context", "Mattekar Play"), NAME_None, FAppStyle::GetAppStyleSetName())
	{
	}

	void RegisterCommands() override
	{
		UI_COMMAND(ToggleFreeCamera, "Toggle Free Camera",
			"Fly the camera from the current view during Play, or go back to the character. The same as ac.Cine.Free.",
			EUserInterfaceActionType::Button, FInputChord(EKeys::F8));
	}

	TSharedPtr<FUICommandInfo> ToggleFreeCamera;
};

static UAcCinematicCameraDomain* FindPlayCinematicCamera()
{
	// Ejected (Shift+F8), the editor's own camera has the view and ours would fly unseen.
	const UWorld* World = GEditor && !GEditor->bIsSimulatingInEditor ? GEditor->PlayWorld.Get() : nullptr;
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge ? Bridge->GetDomain<UAcCinematicCameraDomain>() : nullptr;
}

/** Slate offers no public "is this a text input" query, only the type name (as AcUiFocusPolicy::IsTextEntryWidget). */
static bool IsTyping()
{
	const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
	return Focused.IsValid() && Focused->GetTypeAsString().Contains(TEXT("EditableText"));
}

static bool CanToggleFreeCamera()
{
	return FindPlayCinematicCamera() && !IsTyping();
}

static void ToggleFreeCamera()
{
	UAcCinematicCameraDomain* Cinematic = FindPlayCinematicCamera();
	FString Error;
	if (Cinematic && !Cinematic->ToggleFreeCamera(Error))
	{
		UE_LOG(LogAcBridgeEditor, Log, TEXT("free camera not started: %s"), *Error);
	}
}

void AcFreeCameraCommand::Register()
{
	FAcFreeCameraCommands::Register();
	// The one list that sees a key both from the play viewport, before the game does, and from the editor's own
	// panels. The engine's commands come first in it, so an eject the user has put back on F8 keeps the key.
	FPlayWorldCommands::GlobalPlayWorldActions->MapAction(FAcFreeCameraCommands::Get().ToggleFreeCamera,
		FExecuteAction::CreateStatic(&ToggleFreeCamera), FCanExecuteAction::CreateStatic(&CanToggleFreeCamera));
}

void AcFreeCameraCommand::Unregister()
{
	if (!FAcFreeCameraCommands::IsRegistered())
	{
		return;
	}
	if (FPlayWorldCommands::GlobalPlayWorldActions)
	{
		FPlayWorldCommands::GlobalPlayWorldActions->UnmapAction(FAcFreeCameraCommands::Get().ToggleFreeCamera);
	}
	FAcFreeCameraCommands::Unregister();
}

#if WITH_DEV_AUTOMATION_TESTS
// Which command a key press during Play reaches is the project key file, the user's own bindings and this module
// together, so ask the editor's live command list.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFreeCameraKeyTest, "Mattekar.Editor.FreeCameraKey",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFreeCameraKeyTest::RunTest(const FString&)
{
	const FUICommandList& Actions = *FPlayWorldCommands::GlobalPlayWorldActions;
	const TSharedPtr<FUICommandInfo> Toggle = FAcFreeCameraCommands::Get().ToggleFreeCamera;
	const TSharedPtr<FUICommandInfo> Eject = FPlayWorldCommands::Get().PossessEjectPlayer;
	TestTrue(TEXT("the free camera is among the play commands"), Actions.IsActionMapped(Toggle));
	FInputChord Rebound;
	FInputBindingManager& Bindings = FInputBindingManager::Get();
	if (Bindings.GetUserDefinedChord(Toggle->GetBindingContext(), Toggle->GetCommandName(),
		EMultipleKeyBindingIndex::Primary, Rebound))
	{
		AddInfo(TEXT("The free camera's key is changed in Editor Preferences; its default is not checked."));
	}
	else
	{
		TestTrue(TEXT("F8 is the free camera"), Toggle->HasActiveChord(FInputChord(EKeys::F8)));
	}
	// The project's key file counts as a user-defined chord here; without it the engine's F8 would still be active.
	if (TestTrue(TEXT("the project's key file moves eject"), Bindings.GetUserDefinedChord(Eject->GetBindingContext(),
		Eject->GetCommandName(), EMultipleKeyBindingIndex::Primary, Rebound)))
	{
		TestTrue(TEXT("and the engine took the chord it names"), Eject->HasActiveChord(Rebound));
	}
	if (!GEditor->PlayWorld)
	{
		TestFalse(TEXT("outside Play the key does nothing"), Actions.CanExecuteAction(Toggle.ToSharedRef()));
	}
	return true;
}
#endif

#undef LOCTEXT_NAMESPACE
