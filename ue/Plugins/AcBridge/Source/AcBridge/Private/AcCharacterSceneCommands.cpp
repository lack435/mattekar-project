#include "AcCharacterSceneDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcCharacterSceneSpots.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Parse.h"

// Development's own ways to look at a character scene (#9476).
#if !UE_BUILD_SHIPPING
static FAutoConsoleCommandWithWorldAndArgs GAcCharacterSceneShowCommand(TEXT("ac.CharacterScene.Show"),
	TEXT("Show a heritage's scene behind character select (#9476): ac.CharacterScene.Show <heritage>; no argument hides it.\n")
	TEXT("With <landblock hex> <x> <y> <yaw> <pitch> <height> <distance> <day phase> [turn] [day group] [field of view] [f-stop] it is drawn from there instead."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		UAcCharacterSceneDomain* Scene = Bridge ? Bridge->GetDomain<UAcCharacterSceneDomain>() : nullptr;
		if (Scene && Args.Num() >= 9)
		{
			FAcCharacterSceneSpot Spot;
			Spot.Heritage = static_cast<uint32>(FCString::Atoi(*Args[0]));
			Spot.Landblock = static_cast<uint16>(FParse::HexNumber(*Args[1]));
			Spot.X = FCString::Atod(*Args[2]);
			Spot.Y = FCString::Atod(*Args[3]);
			Spot.CameraYaw = FCString::Atod(*Args[4]);
			Spot.CameraPitch = FCString::Atod(*Args[5]);
			Spot.CameraHeight = FCString::Atod(*Args[6]);
			Spot.CameraDistance = FCString::Atod(*Args[7]);
			Spot.DayPhase = FCString::Atof(*Args[8]);
			Spot.FigureTurn = Args.IsValidIndex(9) ? FCString::Atod(*Args[9]) : Spot.FigureTurn;
			Spot.DayGroup = Args.IsValidIndex(10) ? static_cast<uint32>(FCString::Atoi(*Args[10])) : Spot.DayGroup;
			Spot.FieldOfView = Args.IsValidIndex(11) ? FCString::Atod(*Args[11]) : Spot.FieldOfView;
			Spot.Fstop = Args.IsValidIndex(12) ? FCString::Atof(*Args[12]) : Spot.Fstop;
			Scene->TrySpot(Spot);
		}
		else if (Scene && !Args.IsEmpty())
		{
			Scene->Show(static_cast<uint32>(FCString::Atoi(*Args[0])));
		}
		else if (Scene)
		{
			Scene->Hide();
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GAcCharacterSceneTurnCommand(TEXT("ac.CharacterScene.Turn"),
	TEXT("Turn the character scene's figure: ac.CharacterScene.Turn <degrees>."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		if (UAcCharacterSceneDomain* Scene = Bridge && !Args.IsEmpty() ? Bridge->GetDomain<UAcCharacterSceneDomain>() : nullptr)
		{
			Scene->TurnFigure(FCString::Atof(*Args[0]));
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GAcCharacterSceneGestureCommand(TEXT("ac.CharacterScene.Gesture"),
	TEXT("Have the character scene's figure play a retail motion command: ac.CharacterScene.Gesture <hex, 13000083 a nod>."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		if (UAcCharacterSceneDomain* Scene = Bridge && !Args.IsEmpty() ? Bridge->GetDomain<UAcCharacterSceneDomain>() : nullptr)
		{
			Scene->TryGesture(FParse::HexNumber(*Args[0]));
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GAcCharacterSceneCloseUpCommand(TEXT("ac.CharacterScene.CloseUp"),
	TEXT("How near the character scene's camera stands: ac.CharacterScene.CloseUp <0 whole figure .. 1 face>."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		if (UAcCharacterSceneDomain* Scene = Bridge && !Args.IsEmpty() ? Bridge->GetDomain<UAcCharacterSceneDomain>() : nullptr)
		{
			Scene->SetCloseUp(FCString::Atof(*Args[0]));
		}
	}));
#endif
