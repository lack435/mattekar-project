#include "AcAuthoredPropCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Containers/Set.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLoadTimberCutsTest,
	"Mattekar.Rendering.AuthoredProps.DungeonTimber",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLoadTimberCutsTest::RunTest(const FString& Parameters)
{
	using AcAuthoredPropCatalog::PropParts;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Source->RegisterComponent();
	TSet<FString> Cuts;
	for (int32 Bay = -1; Bay <= 1; ++Bay)
	{
		const FVector Location(400 * Bay, -800, 600);
		Source->SetWorldLocation(Location);
		const TArray<FString> Parts = PropParts(0x010000D6, nullptr, *Source);
		TestEqual(TEXT("One complete ramp per bay"), Parts.Num(), 1);
		Cuts.Append(Parts);
		TestTrue(TEXT("Setup and bare jamb agree"),
			PropParts(0x020006F7, nullptr, *Source) == PropParts(0x01000DED, nullptr, *Source));
		World->OriginLocation = FIntVector(17800, -72100, 0);
		Source->SetWorldLocation(Location - FVector(World->OriginLocation));
		TestTrue(TEXT("Same cut after rebasing"), PropParts(0x010000D6, nullptr, *Source) == Parts);
		World->OriginLocation = FIntVector::ZeroValue;
	}
	TestEqual(TEXT("Adjacent bays span all cuts"), Cuts.Num(), 3);
	World->DestroyWorld(false);
	return true;
}
#endif
