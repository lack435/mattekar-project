// Issue #4568: a town owns about a thousand presentation owners, and most only reconcile state that
// changes on discrete events. An owner settles to a slow tick once nothing it reconciles has changed for
// a second, wakes on any change it finds or on a new mesh, and never settles while it animates a lantern.

#include "AcHoltburgPresentationComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPresentationSettleTest,
	"Mattekar.Rendering.Presentation.SettleAndSleep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPresentationSettleTest::RunTest(const FString&)
{
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Engine cube"), Cube)) { return false; }
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	AActor* Actor = World->SpawnActor<AActor>();
	auto* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->SetStaticMesh(Cube);
	Source->RegisterComponent();
	UAcHoltburgPresentationComponent::AddMesh(*Source, *Source, Cube, EAcPresentationLighting::RetainSource);
	UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("Presentation owner"), Owner)) { World->DestroyWorld(false); return false; }
	const auto Tick = [Owner](float Seconds) { Owner->TickComponent(Seconds, LEVELTICK_All, nullptr); };

	TestEqual(TEXT("A new mesh ticks every frame"), Owner->GetComponentTickInterval(), 0.0f);
	Tick(.1f);
	Tick(.5f);
	TestFalse(TEXT("Half a second of quiet is not settled"), Owner->bSettled);
	Tick(.6f);
	TestTrue(TEXT("A second of quiet settles"), Owner->bSettled);
	TestEqual(TEXT("A settled owner ticks every quarter second"), Owner->GetComponentTickInterval(), .25f);

	Source->SetVisibility(false);
	Tick(.25f);
	TestFalse(TEXT("A change it finds wakes it"), Owner->bSettled);
	TestEqual(TEXT("Awake, it ticks every frame"), Owner->GetComponentTickInterval(), 0.0f);
	Tick(.6f);
	Tick(.6f);
	TestTrue(TEXT("It settles again once quiet"), Owner->bSettled);

	UAcHoltburgPresentationComponent::AddMesh(*Source, *Source, Cube, EAcPresentationLighting::RetainSource);
	TestFalse(TEXT("A new mesh wakes it"), Owner->bSettled);
	TestEqual(TEXT("Woken by a new mesh, it ticks every frame"), Owner->GetComponentTickInterval(), 0.0f);

	// A lantern's glow follows its light every frame: an animating owner never settles.
	Owner->LanternLight = NewObject<UPointLightComponent>(Actor);
	for (int32 Step = 0; Step < 5; ++Step) { Tick(.6f); }
	TestFalse(TEXT("An owner with a lantern never settles"), Owner->bSettled);
	TestEqual(TEXT("An owner with a lantern ticks every frame"), Owner->GetComponentTickInterval(), 0.0f);

	World->DestroyWorld(false);
	return true;
}

#endif
