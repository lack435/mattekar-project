#include "AcFireBurstComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcParticles.h"
#include "AcStaticParticles.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFireBurstTest,
	"Mattekar.Rendering.Fire.Burst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFireBurstTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto PlaceProgram = [World](uint32 SetupId) -> UAcStaticParticleComponent*
	{
		AActor* Actor = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(Actor);
		Actor->SetRootComponent(Root);
		Root->RegisterComponent();
		UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Actor);
		Actor->AddInstanceComponent(Program);
		Program->SetupAttachment(Root);
		Program->RegisterComponent();
		UAcFireBurstComponent::Attach(*Program, SetupId);
		return Program;
	};
	// An emitter with Alive puffs, each Age (0..1) through its two-second life.
	auto AddEmitter = [](UAcStaticParticleComponent& Program, uint32 Id, uint8 Role, int32 Alive, float Age = .2f,
		bool bVent = false)
	{
		UAcParticleComponent* Emitter = NewObject<UAcParticleComponent>(Program.GetOwner());
		Emitter->SetupAttachment(&Program);
		Emitter->RegisterComponent();
		Emitter->GeyserRole = Role;
		Emitter->bVentBurst = bVent;
		Emitter->Clock = 10.;
		for (int32 Index = 0; Index < Alive; ++Index)
		{
			UAcParticleComponent::FParticle& Puff = Emitter->Particles.AddDefaulted_GetRef();
			Puff.bAlive = true;
			Puff.Lifespan = 2.;
			Puff.Birth = Emitter->Clock - Age * Puff.Lifespan;
		}
		Emitter->NumAlive = Alive;
		Program.Emitters.Add(Id).Component = Emitter;
		return Emitter;
	};

	UAcStaticParticleComponent* Other = PlaceProgram(0x02000485);
	TestNull(TEXT("Another setup's program takes no burst light"),
		Other->GetOwner()->FindComponentByClass<UAcFireBurstComponent>());

	// Every fire geyser setup (the same burst emitter on its own timing) takes the burst, not only the chimney's.
	for (const uint32 Setup : {0x020006A4u, 0x020006A5u, 0x020006A8u, 0x020006A9u, 0x020006AAu})
	{
		UAcStaticParticleComponent* Vent = PlaceProgram(Setup);
		TestNotNull(*FString::Printf(TEXT("Fire geyser 0x%08X takes the burst"), Setup),
			Vent->GetOwner()->FindComponentByClass<UAcFireBurstComponent>());
	}

	// A server geyser's program rebuilt (a new cell): the companion of the program that went gives way to the new one's.
	{
		UAcStaticParticleComponent* Old = PlaceProgram(0x020006A9);
		AActor* Mirror = Old->GetOwner();
		UAcFireBurstComponent* OldBurst = Mirror->FindComponentByClass<UAcFireBurstComponent>();
		UAcStaticParticleComponent* Again = NewObject<UAcStaticParticleComponent>(Mirror);
		Mirror->AddInstanceComponent(Again);
		Again->SetupAttachment(Mirror->GetRootComponent());
		Again->RegisterComponent();
		UAcFireBurstComponent::Attach(*Again, 0x020006A9);
		TestTrue(TEXT("A live program keeps its one burst"), Mirror->FindComponentByClass<UAcFireBurstComponent>() == OldBurst);
		Old->DestroyComponent();
		UAcFireBurstComponent::Attach(*Again, 0x020006A9);
		UAcFireBurstComponent* NewBurst = nullptr;
		TInlineComponentArray<UAcFireBurstComponent*> Bursts(Mirror);
		for (UAcFireBurstComponent* Candidate : Bursts) { if (IsValid(Candidate)) { NewBurst = Candidate; } }
		TestTrue(TEXT("Once its program goes, the replacement takes its own burst"), NewBurst && NewBurst != OldBurst &&
			NewBurst->Source == Again);
	}

	UAcStaticParticleComponent* Geyser = PlaceProgram(0x020006A7);
	UAcFireBurstComponent* Burst = Geyser->GetOwner()->FindComponentByClass<UAcFireBurstComponent>();
	if (!TestNotNull(TEXT("The fire geyser's program takes one"), Burst)) { return false; }
	TestEqual(TEXT("Between bursts it is dark"), Burst->BurstStrength(), 0.f);
	TestNull(TEXT("And has made no light"), Burst->Light.Get());
	// Only the burst's puffs count: an ordinary emitter of the same program does not.
	AddEmitter(*Geyser, 1, 0, 30);
	AddEmitter(*Geyser, 2, UAcParticleComponent::FireBurstRole, 20);
	TestEqual(TEXT("Half a burst's puffs alight burns at half strength"), Burst->BurstStrength(), .5f, 1e-4f);
	UAcParticleComponent* Full = AddEmitter(*Geyser, 3, UAcParticleComponent::FireBurstRole, 60);
	TestEqual(TEXT("A full burst burns no harder than full"), Burst->BurstStrength(), 1.f, 1e-4f);
	Geyser->Emitters.Remove(3);
	Full->DestroyComponent();
	// The light follows the fire, not the puffs: one whose fire has burnt out (it only rolls on as smoke, or a
	// vent's as a faint shimmer) lights nothing, and one burning out lights less.
	AddEmitter(*Geyser, 4, UAcParticleComponent::FireBurstRole, 40, .95f);
	TestEqual(TEXT("Puffs past their fire add no light"), Burst->BurstStrength(), .5f, 1e-4f);
	AddEmitter(*Geyser, 5, UAcParticleComponent::FireBurstRole, 20, .75f, /*bVent*/ true);
	const float Dying = Burst->BurstStrength() - .5f;
	TestTrue(TEXT("Puffs burning out add some, not all"), Dying > 0.f && Dying < .5f);
	Burst->UpdateLight(.5f);
	if (TestNotNull(TEXT("Burning, it lights"), Burst->Light.Get()))
	{
		TestTrue(TEXT("Shown"), Burst->Light->IsVisible());
		TestTrue(TEXT("In the column over the vent"), Burst->Light->GetRelativeLocation().Z > 0.);
		Burst->UpdateLight(.002f);
		TestTrue(TEXT("Dying, it fades down to nothing rather than cutting off at a threshold"), Burst->Light->IsVisible());
		Burst->UpdateLight(0.f);
		TestFalse(TEXT("Out, it goes dark"), Burst->Light->IsVisible());
	}

	// A dungeon vent hung over its floor (retail sets them up to a metre over the rock) is seated on it under
	// Remastered, and put back where retail had it under Classic. The floor search itself needs a streamed cell.
	const FVector Retail = Geyser->GetRelativeLocation();
	const double RetailZ = Geyser->GetComponentLocation().Z;
	Burst->FloorDropCm = 100.;
	Burst->SeatSearchCooldown = 1000.f;
	Burst->UpdateSeat(/*bRemastered*/ true, 0.f);
	TestEqual(TEXT("Remastered seats it on its floor"), Geyser->GetComponentLocation().Z, RetailZ - 100., .01);
	Burst->UpdateSeat(true, 0.f);
	TestEqual(TEXT("Once"), Geyser->GetComponentLocation().Z, RetailZ - 100., .01);
	Burst->UpdateSeat(/*bRemastered*/ false, 0.f);
	TestTrue(TEXT("Classic puts it back where retail had it"), Geyser->GetRelativeLocation().Equals(Retail, .01));
	Burst->FloorDropCm = 2.;
	Burst->UpdateSeat(true, 0.f);
	TestTrue(TEXT("One already on its floor stays"), Geyser->GetRelativeLocation().Equals(Retail, .01));
	Burst->FloorDropCm = 100.;
	Burst->UpdateSeat(true, 0.f);
	Burst->DestroyComponent();
	TestTrue(TEXT("Going, it puts the vent back"), Geyser->GetRelativeLocation().Equals(Retail, .01));

	// The object mirror marks only the game's magma floor, whose surface a vent opens through.
	AActor* Magma = World->SpawnActor<AActor>();
	UStaticMeshComponent* Sheet = NewObject<UStaticMeshComponent>(Magma);
	Magma->SetRootComponent(Sheet);
	Sheet->RegisterComponent();
	UAcFireBurstComponent::TagMagmaFloor(*Sheet, 0x02000354);
	TestFalse(TEXT("Another setup is no magma floor"), Sheet->ComponentHasTag(UAcFireBurstComponent::MagmaFloorTag));
	UAcFireBurstComponent::TagMagmaFloor(*Sheet, UAcFireBurstComponent::MagmaFloorSetup);
	TestTrue(TEXT("The magma floor is marked"), Sheet->ComponentHasTag(UAcFireBurstComponent::MagmaFloorTag));
	return !HasAnyErrors();
}
#endif
