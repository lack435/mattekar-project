#if WITH_DEV_AUTOMATION_TESTS
#include "AcDungeonChandelierFit.h"
#include "AcPrefabLightSlotComponent.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonChandelierFitTest, "AcBridge.Dungeon.ChandelierHandoff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonChandelierFitTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	constexpr uint32 Setup = 0x02000081;
	FAcEnvCell Bays[3]{};
	// The open bay has two lamps. A third, even closer, is behind a doorway.
	for (int32 Index = 1; Index <= 2; ++Index)
	{
		FAcEnvCellPortal& Portal = Bays[0].Portals.AddDefaulted_GetRef();
		Portal.bHasBounds = true;
		Portal.OtherCell = static_cast<uint16>(Index);
		const double Width = Index == 1 ? 5.0 : 1.65;
		const double Side = Index == 1 ? 5.0 : -5.0;
		Portal.Min = FVector(Side, -Width, 0);
		Portal.Max = FVector(Side, Width, 6);
		FAcScenePlacement& Lamp = Bays[Index].Statics.AddDefaulted_GetRef();
		Lamp.ModelId = Setup;
		Lamp.AcRot = FQuat::Identity;
		Lamp.AcPos = FVector(Index == 1 ? 6.0 : 0.0, 0, 0);
	}
	FAcScenePlacement Second = Bays[1].Statics[0];
	Second.AcPos.X = 12.0;
	Bays[1].Statics.Add(Second);
	const auto Find = [&Bays](uint16 Index) -> const FAcEnvCell* { return Index < 3 ? &Bays[Index] : nullptr; };
	AActor* Owner = World->SpawnActor<AActor>();
	UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Owner);
	Owner->SetRootComponent(Shell);
	Shell->RegisterComponent();
	Bays[0].AcPos = FVector::ZeroVector;
	Bays[0].AcRot = FQuat::Identity;
	FAcLightSlot Definition;
	Definition.Id = TEXT("first");
	Definition.Kind = EAcLightSlotKind::Fixture;
	Definition.FixtureSetup = Setup;
	// No renderer assets in this fixture. Drive the two readiness transitions explicitly.
	AddExpectedMessage(TEXT("fixture setup 0x02000081 has no mesh"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 2, false);
	UAcPrefabLightSlotComponent* First = UAcPrefabLightSlotComponent::CreateFitted(
		*Shell, 0, Definition, nullptr, nullptr, Bays[0], Find);
	Definition.Id = TEXT("second");
	Definition.Mount.SetLocation(FVector(1200, 0, 0));
	UAcPrefabLightSlotComponent* Other = UAcPrefabLightSlotComponent::CreateFitted(
		*Shell, 0, Definition, nullptr, nullptr, Bays[0], Find);
	AActor* Near = World->SpawnActor<AActor>();
	AActor* Far = World->SpawnActor<AActor>();
	AActor* BeyondDoor = World->SpawnActor<AActor>();
	AcDungeonChandelierFit::RegisterRetail(*Near, 1, 0);
	AcDungeonChandelierFit::RegisterRetail(*BeyondDoor, 2, 0);
	TestFalse(TEXT("retail draws until ready"), Near->IsHidden());
	AcDungeonChandelierFit::SetReady(*First, true);
	AcDungeonChandelierFit::RegisterRetail(*Far, 1, 1);
	TestTrue(TEXT("nearest fixture in the open bay yields"), Near->IsHidden());
	TestFalse(TEXT("one replacement leaves the second lamp visible"), Far->IsHidden());
	AcDungeonChandelierFit::SetReady(*Other, true);
	TestTrue(TEXT("second slot claims its own lamp"), Far->IsHidden());
	TestFalse(TEXT("a doorway stops ownership"), BeyondDoor->IsHidden());
	Other->DestroyComponent();
	TestFalse(TEXT("unloading a slot restores its fixture"), Far->IsHidden());
	AcDungeonChandelierFit::SetReady(*First, false);
	TestFalse(TEXT("leaving Remastered releases retail"), Near->IsHidden());
	return true;
}
#endif
