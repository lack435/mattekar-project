#include "AcCupSconceComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAssetLibrary.h"
#include "AcDungeonAmbientChannels.h"
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "AcParticleTestWorld.h"
#include "AcSetupLightService.h"
#include "AcStaticParticles.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCupSconceTest,
	"Mattekar.Rendering.CupSconce.RoutingAndLifetime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCupSconceTest::RunTest(const FString& Parameters)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	UWorld* World = Fixture.GetWorld();
	if (!TestNotNull(TEXT("Isolated world"), World)) { return false; }
	// The fire kit's assets, which a fresh editor has not loaded until something burns: run first, the sconces
	// found none and stayed native.
	for (const FSoftObjectPath& Path : UAcFireComponent::AssetPaths()) { Path.TryLoad(); }
	UAcAssetLibrary* Library = NewObject<UAcAssetLibrary>();
	// A sconce placement: its retail mesh at the root and its particle program, in cell eligibility.
	auto MakeSconce = [World](UAcAssetLibrary& Assets, uint32 SetupId, UStaticMeshComponent*& OutMesh)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		OutMesh = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(OutMesh);
		Actor->AddInstanceComponent(OutMesh);
		OutMesh->SetMobility(EComponentMobility::Movable);
		OutMesh->RegisterComponent();
		OutMesh->SetWorldTransform(FTransform(FRotator(0, 90, 0), FVector(400, -200, 120)));
		UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Actor);
		Actor->AddInstanceComponent(Program);
		Program->SetupAttachment(OutMesh);
		Program->RegisterComponent();
		Program->bExamination = true; // Cell eligibility without a live effects domain.
		Program->SetupId = SetupId;
		Program->Assets = &Assets;
		return Program;
	};
	FAcLight Orange;
	Orange.Color = FLinearColor(1.f, .59f, .31f);
	Orange.FalloffM = 4.f;
	Library->SetupLightDefs.Add(0x020001F6, {Orange});
	Library->SetupLightDefs.Add(0x020005C1, {Orange});
	TestNotNull(TEXT("Saved cup"), LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_cup_sconce_sconce")));

	// Routing: every flame setup on the model; not another fixture.
	UStaticMeshComponent* Mesh = nullptr;
	UAcStaticParticleComponent* Other = MakeSconce(*Library, 0x020001EB, Mesh);
	UAcCupSconceComponent::Attach(*Other, 0x020001EB);
	TestNull(TEXT("A torch is no sconce"), Other->GetOwner()->FindComponentByClass<UAcCupSconceComponent>());

	// An orange lit sconce: the cup replaces the retail mesh, and the kit's fire burns in the bowl.
	UAcStaticParticleComponent* Lit = MakeSconce(*Library, 0x020001F6, Mesh);
	UPointLightComponent* Native = NewObject<UPointLightComponent>(Lit->GetOwner());
	Lit->GetOwner()->AddInstanceComponent(Native);
	Native->SetupAttachment(Mesh);
	Native->RegisterComponent();
	const FVector NativeAt(.2, 1.2, 58.9);
	Native->SetRelativeLocation(NativeAt);
	UAcCupSconceComponent::Attach(*Lit, 0x020001F6);
	UAcCupSconceComponent::Attach(*Lit, 0x020001F6);
	TInlineComponentArray<UAcCupSconceComponent*> Owners(Lit->GetOwner());
	TestEqual(TEXT("Repeated attach has one owner"), Owners.Num(), 1);
	UAcCupSconceComponent* Sconce = Lit->GetOwner()->FindComponentByClass<UAcCupSconceComponent>();
	if (!TestNotNull(TEXT("The orange sconce takes the cup"), Sconce)) { return false; }
	if (!TestTrue(TEXT("Its cup loads"), Sconce->LoadPresentation())) { return false; }
	TestTrue(TEXT("The cup stands in the setup's frame"), Sconce->Cup->GetRelativeTransform().Equals(FTransform::Identity));
	TestEqual(TEXT("The cup adds no collision"), Sconce->Cup->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	TestTrue(TEXT("The cup takes the props' dungeon ambient"), AcDungeonAmbientChannels::ReceiverFor(
		GetLightingChannelMaskForStruct(Sconce->Cup->LightingChannels)) == AcDungeonAmbientChannels::EReceiver::Prop);
	if (TestNotNull(TEXT("An orange sconce burns the kit's fire"), Sconce->Flame.Get()))
	{
		TInlineComponentArray<UAcFireComponent*> Fires(Lit->GetOwner());
		TestTrue(TEXT("Its fire stands on the stand-in"), Fires.Num() > 0 && Fires[0]->GetAttachParent() == Sconce->Flame);
	}
	Sconce->UpdatePresentation(true, true);
	TestTrue(TEXT("The retail sconce is hidden"), Mesh->bHiddenInGame);
	TestTrue(TEXT("The cup is drawn"), Sconce->Cup->IsVisible());
	TestTrue(TEXT("A lit sconce's light stays where retail set it"), Native->GetRelativeLocation().Equals(NativeAt));
	TestNull(TEXT("A lit sconce brings no light of its own"), Sconce->OwnLight.Get());
	Sconce->UpdatePresentation(false, true);
	TestFalse(TEXT("Classic World Art restores the retail sconce"), Mesh->bHiddenInGame);
	TestFalse(TEXT("Classic World Art hides the cup"), Sconce->Cup->IsVisible());
	UStaticMeshComponent* Cup = Sconce->Cup;
	UStaticMeshComponent* Flame = Sconce->Flame;
	Sconce->DestroyComponent();
	TestFalse(TEXT("Destruction retires the cup"), Cup->IsRegistered());
	TestFalse(TEXT("Destruction retires the fire's stand-in"), Flame->IsRegistered());

	// A coloured sconce burns the kit's fire in its own light's colour (#3855).
	UAcStaticParticleComponent* Blue = MakeSconce(*Library, 0x020005C1, Mesh);
	UAcCupSconceComponent::Attach(*Blue, 0x020005C1);
	UAcCupSconceComponent* BlueSconce = Blue->GetOwner()->FindComponentByClass<UAcCupSconceComponent>();
	if (TestNotNull(TEXT("A blue sconce takes the cup"), BlueSconce) && TestTrue(TEXT("Its cup loads"), BlueSconce->LoadPresentation()))
	{
		TestNotNull(TEXT("A coloured sconce burns the kit's fire too"), BlueSconce->Flame.Get());
		const AcFire::FProfile BlueFire = AcFire::Tinted(AcFire::CupSconce(), FLinearColor(.31f, .47f, 1.f));
		TestTrue(TEXT("In its colour, deepened"), BlueFire.Tint.A > 0.f && FMath::IsNearlyEqual(BlueFire.Tint.B, 1.f) &&
			BlueFire.Tint.R < .15f);
		TestTrue(TEXT("Burning clean"), BlueFire.Smoke.IsEmpty());
		TestEqual(TEXT("An orange fire stays warm"), AcFire::CupSconce().Tint.A, 0.f);
	}

	// The unlit sconce brings its lit twin's light where retail's stands.
	UAcStaticParticleComponent* Unlit = MakeSconce(*Library, 0x02001777, Mesh);
	UAcCupSconceComponent::Attach(*Unlit, 0x02001777);
	UAcCupSconceComponent* UnlitSconce = Unlit->GetOwner()->FindComponentByClass<UAcCupSconceComponent>();
	if (!TestNotNull(TEXT("The unlit sconce takes the cup"), UnlitSconce) ||
		!TestTrue(TEXT("Its cup loads"), UnlitSconce->LoadPresentation())) { return false; }
	UnlitSconce->UpdatePresentation(true, true);
	if (TestTrue(TEXT("Lit while the cup draws"), UnlitSconce->OwnLight.IsLit()))
	{
		TestTrue(TEXT("In its lit twin's colour"), UnlitSconce->OwnLight.Get()->GetLightColor().Equals(Orange.Color, .02f));
		TestTrue(TEXT("In the flame, where a lit sconce's burns"),
			UnlitSconce->OwnLight.Get()->GetRelativeLocation().Equals(AcFire::CupSconceLightCm));
	}
	UnlitSconce->UpdatePresentation(false, true);
	TestFalse(TEXT("Classic World Art: its light goes out"), UnlitSconce->OwnLight.IsLit());

	// A green sconce on a cottage's outer wall (#4297): retail's light stands about a centimetre off the
	// wall's face. While the kit's fire burns, the light service moves it into the flame, flame-sized,
	// so it lights the wall and its source cannot reach through the wall into the room behind.
	FAcLight Green;
	Green.Color = FLinearColor(.27f, .78f, .39f);
	Green.Intensity = 100.f;
	Green.FalloffM = 4.f;
	Green.AcOffset = FVector(.002, -.0115, .589);
	Library->SetupLightDefs.Add(0x020005C0, {Green});
	UAcStaticParticleComponent* Wall = MakeSconce(*Library, 0x020005C0, Mesh);
	UAcCupSconceComponent::Attach(*Wall, 0x020005C0);
	UAcCupSconceComponent* WallSconce = Wall->GetOwner()->FindComponentByClass<UAcCupSconceComponent>();
	if (!TestNotNull(TEXT("The green sconce takes the cup"), WallSconce) ||
		!TestTrue(TEXT("Its cup loads"), WallSconce->LoadPresentation())) { return false; }
	TInlineComponentArray<UAcFireComponent*> WallFires(Wall->GetOwner());
	if (!TestTrue(TEXT("It burns the kit's fire"), WallFires.Num() > 0)) { return false; }
	UAcSetupLightService* Service = NewObject<UAcSetupLightService>();
	Service->Initialize(Library);
	TArray<TWeakObjectPtr<ULightComponent>> Lights;
	Service->AttachSetupLights(Wall->GetOwner(), 0x020005C0, true, &Lights, /*bOutdoor*/ true, /*bFixtureHousing*/ true);
	if (!TestEqual(TEXT("One setup light"), Lights.Num(), 1)) { return false; }
	UPointLightComponent* WallLight = CastChecked<UPointLightComponent>(Lights[0].Get());
	Service->UpdateSpawnedLights();
	const FVector RetailAt(.2, 1.15, 58.9);
	const float PolicySource = WallLight->SourceRadius;
	TestTrue(TEXT("Out, the light stands where retail set it"), WallLight->GetRelativeLocation().Equals(RetailAt, .01));
	TestTrue(TEXT("The outdoor source is smaller than a wall light's gap to the room behind"), PolicySource <= 50.f);
	WallFires[0]->SetLit(true);
	Service->UpdateSpawnedLights();
	TestTrue(TEXT("Burning, the light stands in the flame"), WallLight->GetRelativeLocation().Equals(AcFire::CupSconceLightCm));
	TestEqual(TEXT("Flame-sized"), WallLight->SourceRadius, AcFire::CupSconceLightSourceCm);
	TestTrue(TEXT("In its own colour"), WallLight->GetLightColor().Equals(Green.Color, .01f));
	WallFires[0]->SetLit(false);
	Service->UpdateSpawnedLights();
	TestTrue(TEXT("Out again, retail's light returns"), WallLight->GetRelativeLocation().Equals(RetailAt, .01));
	TestEqual(TEXT("With the policy's source"), WallLight->SourceRadius, PolicySource);
	return true;
}
#endif
