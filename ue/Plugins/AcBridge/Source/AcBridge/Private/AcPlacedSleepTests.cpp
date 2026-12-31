// Issue #9328: a placed component with nothing to follow stops ticking, and any change to what it reads wakes it by the
// time its tick would have found it. One test per family that sleeps.

#include "AcPlacedSleep.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcItemReplacementComponent.h"
#include "AcPrimitiveDataSlots.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

/** Steps a component and the subsystem that watches it by hand. */
class FAcPlacedSleepTestClock
{
public:
	FAcPlacedSleepTestClock(FAutomationTestBase& InTest, UWorld& InWorld, UActorComponent& InComponent, TFunction<void()> InStep)
		: Test(InTest), World(InWorld), Component(InComponent), Step(MoveTemp(InStep))
	{
		// A test world never begins play, which is when a component's tick turns on.
		Component.SetComponentTickEnabled(true);
	}

	/** Ticks the component until it sleeps. */
	bool Settle(const TCHAR* What)
	{
		for (int32 Count = 0; Count < 60 && Component.IsComponentTickEnabled(); ++Count) { Step(); }
		return Test.TestFalse(FString::Printf(TEXT("%s: it sleeps"), What), Component.IsComponentTickEnabled());
	}

	/** Makes the change, lets one tick interval pass, and expects the component awake; then ticks it once. */
	void ExpectWoken(const TCHAR* What, TFunctionRef<void()> Change)
	{
		if (!Settle(What)) { return; }
		Pass(FMath::Max(Component.GetComponentTickInterval(), .01f) * 1.1f);
		Test.TestFalse(FString::Printf(TEXT("%s: nothing changed, it sleeps on"), What), Component.IsComponentTickEnabled());
		Change();
		Pass(FMath::Max(Component.GetComponentTickInterval(), .01f) * 1.1f);
		Test.TestTrue(FString::Printf(TEXT("%s: it wakes within its tick interval"), What), Component.IsComponentTickEnabled());
		Step();
	}

	/** The graphics settings change for every sleeper at once. */
	void ChangeSettings()
	{
		UAcPlacedSleepSubsystem* Subsystem = World.GetSubsystem<UAcPlacedSleepSubsystem>();
		Subsystem->Settings = Subsystem->GetSettings() + 1u;
	}

	void Pass(float Seconds)
	{
		World.TimeSeconds += Seconds;
		World.GetSubsystem<UAcPlacedSleepSubsystem>()->Tick(Seconds);
	}

private:
	FAutomationTestBase& Test;
	UWorld& World;
	UActorComponent& Component;
	TFunction<void()> Step;
};

static UStaticMeshComponent* SpawnSource(UWorld& World)
{
	AActor* Actor = World.SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Source->RegisterComponent();
	return Source;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPlacedSleepPropTest, "Mattekar.Rendering.PlacedSleep.AuthoredProp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPlacedSleepPropTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UStaticMeshComponent* Source = SpawnSource(*World);
	AActor* Actor = Source->GetOwner();
	constexpr uint32 Mug = 0x020000E9;
	UAcAuthoredPropComponent::Attach(*Source, Mug);
	UAcAuthoredPropComponent* Prop = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("Prop"), Prop)) { World->DestroyWorld(false); return false; }
	// Stand in for the loaded kit and Remastered World Art.
	UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(Actor);
	Part->SetupAttachment(Source);
	Part->RegisterComponent();
	Prop->Parts.Add(Part);
	Prop->bLoadAttempted = true;
	bool bArt = true;
	FAcPlacedSleepTestClock Clock(*this, *World, *Prop, [Prop, &bArt]()
	{
		Prop->bArtInEffect = bArt;
		Prop->Present(.25f, bArt, true);
		Prop->Settle();
	});
	Clock.ExpectWoken(TEXT("The mirror shows the source"), [Source]() { Source->SetVisibility(true); });
	TestFalse(TEXT("The source is hidden again"), Source->IsVisible());
	Clock.ExpectWoken(TEXT("The room's light changes"), [Source]() { Source->SetCustomPrimitiveDataFloat(2, .5f); });
	TestEqual(TEXT("The part takes the source's data"), Part->GetCustomPrimitiveData().Data[2], .5f);
	Clock.ExpectWoken(TEXT("The actor hides"), [Actor]() { Actor->SetActorHiddenInGame(true); });
	Clock.ExpectWoken(TEXT("The actor moves"), [Source]() { Source->SetWorldLocation(FVector(300., 0., 0.)); });
	TestTrue(TEXT("It looks for its support again"), Prop->SupportRetrySeconds > 0.f);
	Clock.ExpectWoken(TEXT("A light joins the actor"), [Actor]() { NewObject<UPointLightComponent>(Actor)->RegisterComponent(); });
	Clock.ExpectWoken(TEXT("Picked up"), [Source]() { UAcAuthoredPropComponent::Attach(*Source, Mug, false); });
	Clock.ExpectWoken(TEXT("Put down"), [Source]() { UAcAuthoredPropComponent::Attach(*Source, Mug, true); });
	Clock.ExpectWoken(TEXT("World Art turns Classic"), [&Clock, &bArt]() { bArt = false; Clock.ChangeSettings(); });
	TestTrue(TEXT("The source draws again"), Source->IsVisible());

	// A lantern follows its light's flicker: it never sleeps.
	for (const uint32 Id : {0x020001BCu, 0x02000104u})
	{
		UStaticMeshComponent* Fixture = SpawnSource(*World);
		UAcAuthoredPropComponent::Attach(*Fixture, Id);
		const UAcAuthoredPropComponent* Lit = Fixture->GetOwner()->FindComponentByClass<UAcAuthoredPropComponent>();
		if (TestNotNull(TEXT("Lit fixture"), Lit)) { TestFalse(FString::Printf(TEXT("0x%08X stays awake"), Id), Lit->IsIdle()); }
	}

	// Lit and settled, a wall lantern's tick only copies the glow: it still follows its light, and anything else that
	// changes brings the whole tick back.
	UStaticMeshComponent* Wall = SpawnSource(*World);
	UAcAuthoredPropComponent::Attach(*Wall, 0x020001BCu);
	UAcAuthoredPropComponent* Lantern = Wall->GetOwner()->FindComponentByClass<UAcAuthoredPropComponent>();
	if (TestNotNull(TEXT("Lantern"), Lantern))
	{
		UStaticMeshComponent* Glass = NewObject<UStaticMeshComponent>(Wall->GetOwner());
		Glass->SetupAttachment(Wall);
		Glass->RegisterComponent();
		Lantern->Parts.Add(Glass);
		Lantern->bLoadAttempted = Lantern->bArtInEffect = true;
		UPointLightComponent* Light = NewObject<UPointLightComponent>(Wall->GetOwner());
		Light->SetupAttachment(Wall);
		Light->RegisterComponent();
		Light->SetIntensity(1000.f);
		for (int32 Tick = 0; Tick < 20 && !Lantern->FollowLampAlone(); ++Tick)
		{
			Lantern->Present(.25f, true, true);
			Lantern->UpdateLamp();
			Lantern->Settle();
		}
		const auto Glow = [Glass]() { return Glass->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::LampGlow]; };
		TestTrue(TEXT("A settled lantern only follows its light"), Lantern->FollowLampAlone());
		TestTrue(TEXT("It glows"), Glow() > 0.f);
		Light->SetVisibility(false);
		TestTrue(TEXT("Putting out its light needs no whole tick"), Lantern->FollowLampAlone());
		TestEqual(TEXT("It goes dark at once"), Glow(), 0.f);
		Wall->GetOwner()->SetActorHiddenInGame(true);
		TestFalse(TEXT("A hidden lantern gets its whole tick"), Lantern->FollowLampAlone());
	}
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPlacedSleepBuildingTest, "Mattekar.Rendering.PlacedSleep.Building",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPlacedSleepBuildingTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UStaticMeshComponent* Source = SpawnSource(*World);
	AActor* Actor = Source->GetOwner();
	UStaticMesh* Cube = Source->GetStaticMesh();
	UStaticMeshComponent* Mesh = UAcHoltburgPresentationComponent::AddMesh(*Source, *Source, Cube, EAcPresentationLighting::RetainSource);
	UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("Owner"), Owner)) { World->DestroyWorld(false); return false; }
	bool bArt = true;
	FAcPlacedSleepTestClock Clock(*this, *World, *Owner, [Owner, &bArt]()
	{
		Owner->Present(bArt);
		Owner->UpdateSettle(.25f);
		Owner->SleepWhenIdle(*Owner, !Owner->IsAnimating() && Owner->bSettled);
	});
	Clock.ExpectWoken(TEXT("The shell hides"), [Source]() { Source->SetVisibility(false); });
	TestFalse(TEXT("Its dressing hides with it"), Mesh->IsVisible());
	Clock.ExpectWoken(TEXT("The shell shows"), [Source]() { Source->SetVisibility(true); });
	TestTrue(TEXT("Its dressing shows again"), Mesh->IsVisible());
	Clock.ExpectWoken(TEXT("The room glow steps at dawn"),
		[Source]() { Source->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::InteriorAmbient, .25f); });
	TestEqual(TEXT("Its dressing takes the glow"), Mesh->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::InteriorAmbient], .25f);
	Clock.ExpectWoken(TEXT("The room streams out of view"), [Actor]() { Actor->SetActorHiddenInGame(true); });
	Actor->SetActorHiddenInGame(false);
	Clock.ExpectWoken(TEXT("The view turns Classic"), [&Clock, &bArt]() { bArt = false; Clock.ChangeSettings(); });
	TestFalse(TEXT("Its dressing goes"), Mesh->IsVisible());
	Clock.Settle(TEXT("Before new dressing"));
	UAcHoltburgPresentationComponent::AddMesh(*Source, *Source, Cube, EAcPresentationLighting::RetainSource);
	TestTrue(TEXT("New dressing wakes it at once"), Owner->IsComponentTickEnabled());
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPlacedSleepItemTest, "Mattekar.Rendering.PlacedSleep.Item",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPlacedSleepItemTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UStaticMeshComponent* Source = SpawnSource(*World);
	constexpr uint32 BattleAxe = 0x02000125;
	UAcItemReplacementComponent::Attach(*Source, BattleAxe, 0, false, false);
	UAcItemReplacementComponent* Item = Source->GetOwner()->FindComponentByClass<UAcItemReplacementComponent>();
	if (!TestNotNull(TEXT("Item"), Item)) { World->DestroyWorld(false); return false; }
	FAcPlacedSleepTestClock Clock(*this, *World, *Item, [Item]() { Item->TickComponent(.1f, LEVELTICK_All, nullptr); });
	Clock.ExpectWoken(TEXT("The mirror hides the item"), [Source]() { Source->SetVisibility(false); });
	Clock.ExpectWoken(TEXT("Wielded in another pose"), [Source]() { UAcItemReplacementComponent::Attach(*Source, BattleAxe, 1, false, true); });
	Clock.ExpectWoken(TEXT("A no-draw spell"), [Source]() { UAcItemReplacementComponent::Attach(*Source, BattleAxe, 1, true, true); });
	Clock.Settle(TEXT("Before new colours"));
	UAcItemReplacementComponent::SetRecolor(*Source, UAcItemReplacementComponent::FindDrawnPayload(*Source->GetOwner()),
		{UMaterial::GetDefaultMaterial(MD_Surface)});
	TestTrue(TEXT("New colours wake it at once, for a fade that holds a slot"), Item->IsComponentTickEnabled());
	Clock.ExpectWoken(TEXT("Its colours change"), [Source]() { UAcItemReplacementComponent::SetRecolor(*Source, FString(), {}); });
	Clock.ExpectWoken(TEXT("Its mesh lands"), [Source]() { Source->SetStaticMesh(nullptr); });
	Clock.ExpectWoken(TEXT("A town remaster takes it"), [Source]() { Source->SetRenderInMainPass(false); });
	Clock.ExpectWoken(TEXT("Creatures and items turn Classic"), [&Clock]() { Clock.ChangeSettings(); });
	World->DestroyWorld(false);
	return true;
}

#endif
