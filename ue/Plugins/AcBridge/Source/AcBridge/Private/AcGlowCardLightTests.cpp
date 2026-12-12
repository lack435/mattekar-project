#include "AcGlowCardLightComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcParticleGlowCard.h"
#include "AcSetupLightService.h"
#include "AcStaticParticles.h"
#include "AcWorldStreamerTypes.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGlowCardLightTest,
	"Mattekar.Particles.GlowCardLight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A slab of the engine cube that blocks camera traces, its top (or bottom) face at Z.
static void AddSlab(UWorld& World, UStaticMesh& Cube, float Z, bool bTopFace)
{
	AActor* Actor = World.SpawnActor<AActor>();
	UStaticMeshComponent* Slab = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Slab);
	Slab->SetStaticMesh(&Cube);
	Slab->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	Slab->RegisterComponent();
	// The engine cube is a metre across, centred on its origin.
	Slab->SetWorldTransform(FTransform(FQuat::Identity, FVector(0, 0, bTopFace ? Z - 50.f : Z + 50.f), FVector(20, 20, 1)));
}

// A metre-thick wall of the engine cube, its face at X toward -X (or +X), standing from the floor to
// well over the lights.
static void AddGlowCardWall(UWorld& World, UStaticMesh& Cube, float X, bool bFacesPositiveX = false)
{
	AActor* Actor = World.SpawnActor<AActor>();
	UStaticMeshComponent* Wall = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Wall);
	Wall->SetStaticMesh(&Cube);
	Wall->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	Wall->RegisterComponent();
	Wall->SetWorldTransform(FTransform(FQuat::Identity, FVector(bFacesPositiveX ? X - 50.f : X + 50.f, 0, 0), FVector(1, 20, 20)));
}

bool FAcGlowCardLightTest::RunTest(const FString& Parameters)
{
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Engine cube"), Cube)) { return false; }
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AddSlab(*World, *Cube, 0.f, /*bTopFace*/ true);

	// A four-metre card's light stands two metres (half its size) over the floor, wherever the card is.
	AActor* CardActor = World->SpawnActor<AActor>();
	UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(CardActor);
	CardActor->SetRootComponent(Program);
	Program->RegisterComponent();
	UAcGlowCardLightComponent* Card = NewObject<UAcGlowCardLightComponent>(CardActor);
	Card->Source = Program;
	Card->SizeCm = 400.f;
	for (const float CardZ : {10.f, 100.f})
	{
		Card->OffsetCm = FVector(0, 0, CardZ);
		TestNearlyEqual(*FString::Printf(TEXT("Light two metres over the floor, card at %.0f cm"), CardZ),
			CardZ + Card->LightRaiseCm(), 200.f, 1.f);
	}
	// A card already set up past that (retail hangs a candle's card over it) keeps the light where it is.
	Card->OffsetCm = FVector(0, 0, 250.f);
	TestNearlyEqual(TEXT("A raised card raises its light no further"), Card->LightRaiseCm(), 0.f, KINDA_SMALL_NUMBER);
	// Under a low ceiling the light stays well below it.
	AddSlab(*World, *Cube, 120.f, /*bTopFace*/ false);
	Card->OffsetCm = FVector(0, 0, 10.f);
	const float UnderCeiling = 10.f + Card->LightRaiseCm();
	TestTrue(TEXT("Below a low ceiling"), UnderCeiling < 120.f);
	TestTrue(TEXT("Still off the floor"), UnderCeiling > 40.f);

	// A light against a wall stands its source's radius off it, at the same height, and one in the open
	// stays put: a light on the wall burned a hot spot into it (#4410). The floor and ceiling under and
	// over it do not push it about.
	AddGlowCardWall(*World, *Cube, 300.f);
	float ClearCm = 0.f;
	const FVector OffWall = Card->ClearOfWalls(FVector(260, 0, 60), 120.f, ClearCm);
	TestTrue(TEXT("Moved off the wall"), 300.f - OffWall.X >= 119.f);
	TestNearlyEqual(TEXT("Straight away from it"), OffWall.Y, 0., 1.);
	TestNearlyEqual(TEXT("At its height"), OffWall.Z, 60., .01);
	TestTrue(TEXT("Reported clear"), ClearCm >= 119.f);
	const FVector Open = Card->ClearOfWalls(FVector(-500, 0, 60), 120.f, ClearCm);
	TestTrue(TEXT("A light in the open stays put"), Open.Equals(FVector(-500, 0, 60)));
	TestNearlyEqual(TEXT("Clear all round"), ClearCm, 120.f, KINDA_SMALL_NUMBER);
	// In a passage a metre wide, narrower than that clearance both ways, it settles midway across
	// instead of stepping through the far wall, and reports only the clearance it has there.
	AddGlowCardWall(*World, *Cube, 200.f, /*bFacesPositiveX*/ true);
	const FVector Passage = Card->ClearOfWalls(FVector(280, 0, 60), 120.f, ClearCm);
	TestTrue(TEXT("Still in the passage"), Passage.X > 200. && Passage.X < 300.);
	TestNearlyEqual(TEXT("Midway across it"), Passage.X, 250., 5.);
	TestTrue(TEXT("Reporting the half-width it has"), ClearCm <= 51.f && ClearCm >= 45.f);

	// The light grows with the card's area up to a 6 m card; a larger card keeps that card's strength.
	Card->SizeCm = 400.f;
	const float FourMetre = Card->TunedLumens();
	Card->SizeCm = 600.f;
	const float SixMetre = Card->TunedLumens();
	Card->SizeCm = 1000.f;
	TestNearlyEqual(TEXT("A 6 m card's light has its area's share"), SixMetre, FourMetre * 2.25f, 1.f);
	TestNearlyEqual(TEXT("A 10 m card's light no stronger than a 6 m card's"), Card->TunedLumens(), SixMetre, 1.f);

	// Every tint is as bright as magenta: the vault's pale green keeps under half; no tint's share
	// runs away (#4410).
	TestNearlyEqual(TEXT("Magenta keeps all"), UAcGlowCardLightComponent::EvenTintShare(FLinearColor(1.f, .1f, .75f)), 1.f, .001f);
	const float Green = UAcGlowCardLightComponent::EvenTintShare(FLinearColor(.46f, 1.f, .59f));
	TestTrue(TEXT("Green keeps under half"), Green > .35f && Green < .45f);
	TestNearlyEqual(TEXT("A black tint keeps all"), UAcGlowCardLightComponent::EvenTintShare(FLinearColor::Black), 1.f, .001f);

	// One stand-in per card, following the actor's program when it is replaced; outdoors its air alone.
	AActor* Placed = World->SpawnActor<AActor>();
	auto Make = [Placed](uint32 Cell)
	{
		UAcStaticParticleComponent* Made = NewObject<UAcStaticParticleComponent>(Placed);
		Made->bGlowCard = true;
		Made->ParentCellId = Cell;
		return Made;
	};
	UAcStaticParticleComponent* First = Make(0x02DF0192);
	UAcGlowCardLightComponent::Attach(*First);
	UAcGlowCardLightComponent::Attach(*First);
	TInlineComponentArray<UAcGlowCardLightComponent*> StandIns(Placed);
	if (TestEqual(TEXT("One stand-in for an indoor card"), StandIns.Num(), 1))
	{
		TestTrue(TEXT("For that card"), StandIns[0]->Source == First);
		TestFalse(TEXT("An indoor card keeps its light"), StandIns[0]->bAirOnly);
		TestFalse(TEXT("Drawn as far as indoors"), StandIns[0]->bOutdoor);
	}
	UAcStaticParticleComponent* Second = Make(0x02DF0192);
	UAcGlowCardLightComponent::Attach(*Second);
	StandIns.Reset();
	Placed->GetComponents(StandIns);
	TArray<UAcGlowCardLightComponent*> Live = StandIns.FilterByPredicate([](const UAcGlowCardLightComponent* StandIn) { return IsValid(StandIn); });
	if (TestEqual(TEXT("A replaced program keeps one stand-in"), Live.Num(), 1))
	{
		TestTrue(TEXT("Following the new program"), Live[0]->Source == Second);
	}
	UAcStaticParticleComponent* Outdoor = Make(0xA9B4003C);
	UAcGlowCardLightComponent::Attach(*Outdoor);
	StandIns.Reset();
	Placed->GetComponents(StandIns);
	Live = StandIns.FilterByPredicate([](const UAcGlowCardLightComponent* StandIn) { return IsValid(StandIn); });
	if (TestEqual(TEXT("An outdoor card gets a stand-in"), Live.Num(), 1))
	{
		TestTrue(TEXT("For the outdoor card"), Live[0]->Source == Outdoor);
		TestTrue(TEXT("Its air alone, no light"), Live[0]->bAirOnly);
		TestTrue(TEXT("Drawn as far as retail drew it"), Live[0]->bOutdoor);
	}
	// On a volcano's rim (a landblock the world streamer has a volcanic site for; a bare world has
	// none, so the test supplies one) it keeps its light, made larger than an indoor card's and
	// standing toward the crater.
	FAcVolcanicGroundEnvelope Crater;
	Crater.CenterXcm = 1200000.f;
	Crater.CenterYcm = -3400000.f;
	const auto VolcanoAt = [&Crater](uint32 SiteLandblock)
	{
		return [&Crater, SiteLandblock](uint32 LandblockWord) -> const FAcVolcanicGroundEnvelope*
		{
			return LandblockWord == SiteLandblock ? &Crater : nullptr;
		};
	};
	UAcStaticParticleComponent* Rim = Make(0x15540005);
	UAcGlowCardLightComponent::AttachWithSites(*Rim, VolcanoAt(0x1554));
	StandIns.Reset();
	Placed->GetComponents(StandIns);
	Live = StandIns.FilterByPredicate([](const UAcGlowCardLightComponent* StandIn) { return IsValid(StandIn); });
	if (TestEqual(TEXT("A volcano rim card gets a stand-in"), Live.Num(), 1))
	{
		TestTrue(TEXT("For the rim card"), Live[0]->Source == Rim);
		TestTrue(TEXT("Larger than an indoor card's"), Live[0]->Scale > 1.f);
		TestFalse(TEXT("Keeping its light over the crater"), Live[0]->bAirOnly);
		TestTrue(TEXT("Standing toward the crater"), Live[0]->bTowardCrater);
		TestTrue(TEXT("At the crater's middle, in AC metres"), Live[0]->CraterAcM.Equals(FVector2D(12000., 34000.), .01));
	}
	// On the Aerlinthe island study its cards stay air alone, even with a site there.
	UAcStaticParticleComponent* Island = Make(0xB5E80005);
	UAcGlowCardLightComponent::AttachWithSites(*Island, VolcanoAt(0xB5E8));
	StandIns.Reset();
	Placed->GetComponents(StandIns);
	Live = StandIns.FilterByPredicate([](const UAcGlowCardLightComponent* StandIn) { return IsValid(StandIn); });
	if (TestEqual(TEXT("An island card gets a stand-in"), Live.Num(), 1))
	{
		TestTrue(TEXT("For the island card"), Live[0]->Source == Island);
		TestTrue(TEXT("The island's card is its air alone"), Live[0]->bAirOnly);
	}

	// Outdoors a card is drawn as far as retail drew it: its mesh's last drawn level's ideal distance,
	// counted in the card's scale; a mesh with no levels gives no reach of its own.
	FAcParticleDrawPolicy Policy;
	Policy.DegradeLevels.Add({0x0100192Cu, 1, 64.f, 92.f, 128.f});
	Policy.DegradeLevels.Add({0u, 1, TNumericLimits<float>::Max(), TNumericLimits<float>::Max(), TNumericLimits<float>::Max()});
	TestNearlyEqual(TEXT("A 10 m card reaches 920 m"), UAcGlowCardLightComponent::RetailReachCm(Policy, 10.f), 92000.f, 1.f);
	TestNearlyEqual(TEXT("A mesh with no levels gives none"), UAcGlowCardLightComponent::RetailReachCm(FAcParticleDrawPolicy{}, 10.f), 0.f, .001f);

	// A lightless fixture's own halo (a torch with no light, #3727) gets one indoors, as a fixture; none outdoors.
	AActor* Torch = World->SpawnActor<AActor>();
	UAcStaticParticleComponent* TorchProgram = NewObject<UAcStaticParticleComponent>(Torch);
	TorchProgram->bGlowFixture = true;
	TorchProgram->ParentCellId = 0x00DC010E;
	UAcGlowCardLightComponent::Attach(*TorchProgram);
	UAcGlowCardLightComponent* TorchStandIn = Torch->FindComponentByClass<UAcGlowCardLightComponent>();
	if (TestNotNull(TEXT("A lightless torch's halo gets a stand-in indoors"), TorchStandIn))
	{
		TestTrue(TEXT("As a fixture's"), TorchStandIn->bFixture);
	}
	AActor* OutdoorTorch = World->SpawnActor<AActor>();
	UAcStaticParticleComponent* OutdoorProgram = NewObject<UAcStaticParticleComponent>(OutdoorTorch);
	OutdoorProgram->bGlowFixture = true;
	OutdoorProgram->ParentCellId = 0x15540005;
	UAcGlowCardLightComponent::Attach(*OutdoorProgram);
	TestNull(TEXT("Outdoors, even on the volcano, a halo is left to its fixture's own remaster"),
		OutdoorTorch->FindComponentByClass<UAcGlowCardLightComponent>());

	// A fixture's own light marks the card beside it as that fixture's glow.
	UAcSetupLightService* Lights = NewObject<UAcSetupLightService>();
	AActor* Fixture = World->SpawnActor<AActor>();
	UPointLightComponent* Candle = NewObject<UPointLightComponent>(Fixture);
	Fixture->SetRootComponent(Candle);
	Candle->RegisterComponent();
	Candle->SetWorldLocation(FVector(300, 0, 160));
	TestFalse(TEXT("No fixture lights yet"), Lights->HasFixtureLightNear(FVector(300, 0, 200), 250.f));
	Lights->RegisterAuthoredLight(*Candle, FLinearColor(1.f, .7f, .4f), /*bOutdoor*/ false);
	TestTrue(TEXT("A candle's card hanging over it"), Lights->HasFixtureLightNear(FVector(300, 50, 360), 250.f));
	TestFalse(TEXT("A card across the room"), Lights->HasFixtureLightNear(FVector(-200, 0, 100), 250.f));
	Candle->DestroyComponent();
	TestFalse(TEXT("A fixture that has gone"), Lights->HasFixtureLightNear(FVector(300, 0, 200), 250.f));

	// A card's tint is its texture's colour at full value, its bright texels counting most and its
	// clear ones not at all (MATTEKAR-11: a warm card read from a custom DAT came out green).
	FLinearColor Tint = FLinearColor::White;
	TestFalse(TEXT("No texels, no tint"), AcGlowCard::MeasureTint({}, Tint));
	const TArray<FColor> Warm{FColor(57, 50, 29, 255), FColor(57, 50, 29, 255), FColor(0, 0, 0, 255), FColor(0, 255, 0, 0)};
	if (TestTrue(TEXT("A warm card measures"), AcGlowCard::MeasureTint(Warm, Tint)))
	{
		TestTrue(TEXT("Warm at full value, the clear green texel ignored"), Tint.Equals(FLinearColor(1.f, 50.f / 57.f, 29.f / 57.f), .001f));
	}
	const TArray<FColor> Darkness{FColor(0, 0, 0, 59), FColor(0, 0, 0, 30)};
	if (TestTrue(TEXT("A darkness card measures"), AcGlowCard::MeasureTint(Darkness, Tint)))
	{
		TestTrue(TEXT("Black, as retail's darkness card"), Tint == FLinearColor::Black);
	}

	// A darkness card's volume counts only within its cell's box (#4635): a card in a shaft's mouth on
	// the box's floor keeps the box; one standing outside its cell's box, or whose cell is not known,
	// keeps its whole volume.
	const FBox Shaft(FVector(-450, -450, -9600), FVector(450, 450, -9300));
	TestTrue(TEXT("A card on its cell's floor keeps the cell"),
		UAcGlowCardLightComponent::DarkClip(FVector(0, 0, -9600), &Shaft).Equals(Shaft));
	const FBox Outside = UAcGlowCardLightComponent::DarkClip(FVector(0, 0, -9000), &Shaft);
	TestTrue(TEXT("A card outside its cell is not cut to it"), Outside.IsInside(FVector(0, 0, -20000)) && Outside.IsInside(FVector(0, 0, 20000)));
	const FBox Unknown = UAcGlowCardLightComponent::DarkClip(FVector(0, 0, -9600), nullptr);
	TestTrue(TEXT("A card whose cell is not known is not cut"), Unknown.IsInside(FVector(0, 0, -20000)) && Unknown.IsInside(FVector(0, 0, 20000)));
	// In a bare world no cell's shell is streamed, so it waits for one (or for its room to settle).
	FBox Cell(ForceInit);
	TestFalse(TEXT("No cell in a bare world"), Card->FindDarkCell(Cell));
	return !HasAnyErrors();
}
#endif
