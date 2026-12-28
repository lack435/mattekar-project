#include "AcGamepadSight.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadSightTest, "Mattekar.Input.Gamepad.Sight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadSightTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("a world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	const auto AddBox = [World](const FVector& At, const FVector& Extent)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UBoxComponent* Box = NewObject<UBoxComponent>(Actor);
		Actor->SetRootComponent(Box);
		Box->SetBoxExtent(Extent);
		Box->SetWorldLocation(At);
		Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Box->SetCollisionResponseToAllChannels(ECR_Ignore);
		Box->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
		Box->RegisterComponent();
		return Actor;
	};
	const FVector Body(20.0, 20.0, 10.0);
	const AActor* Player = AddBox(FVector::ZeroVector, Body);
	TMap<uint32, TWeakObjectPtr<AActor>> Things;
	Things.Add(1, AddBox(FVector(400.0, 0.0, 0.0), Body));
	Things.Add(2, AddBox(FVector(-400.0, 0.0, 0.0), Body));
	Things.Add(3, AddBox(FVector(0.0, 400.0, 0.0), Body));
	Things.Add(4, AddBox(FVector(-2000.0, 0.0, 0.0), Body));
	AddBox(FVector(-200.0, 0.0, 150.0), FVector(10.0, 200.0, 150.0));
	AddBox(FVector(0.0, 200.0, 30.0), FVector(200.0, 10.0, 30.0));
	const TArray<uint32> Hidden = AcGamepadSight::FindBehindWalls(*World, *Player, Things);
	TestTrue(TEXT("only the near one behind the wall is hidden, not one behind a low ledge"),
		Hidden.Num() == 1 && Hidden[0] == 2);

	const auto Look = [&](TFunctionRef<bool(const FVector&)> IsOnScreen)
	{
		TArray<uint32> Seen = AcGamepadSight::FindInSight(*World, *Player, Things, IsOnScreen);
		Seen.Sort();
		return Seen;
	};
	TestEqual(TEXT("looking everywhere: all but those behind the wall"), Look([](const FVector&) { return true; }),
		TArray<uint32>{1, 3});
	TestEqual(TEXT("looking one way: only who is on screen"), Look([](const FVector& Point) { return Point.X > 100.0; }),
		TArray<uint32>{1});
	Things[1]->SetActorHiddenInGame(true);
	TestEqual(TEXT("who is not drawn is not seen"), Look([](const FVector&) { return true; }), TArray<uint32>{3});

	// A crowd in the open, and one farther off than all of it.
	Things.Reset();
	for (uint32 Id = 1; Id <= 70; ++Id)
	{
		Things.Add(Id, AddBox(FVector(400.0 + Id * 60.0, 0.0, 0.0), FVector(2.0, 2.0, 1.0)));
	}
	TestTrue(TEXT("the farthest of a crowd is seen too"), Look([](const FVector&) { return true; }).Contains(70u));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
