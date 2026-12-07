#include "AcFlameFixtureComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAssetLibrary.h"
#include "AcDefaultAnimatedSceneryComponent.h"
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "AcPropFireProfiles.h"
#include "AcParticleTestWorld.h"
#include "AcParticles.h"
#include "AcStaticParticles.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFlameFixtureTest,
	"Mattekar.Rendering.FlameFixture.RoutingAndLifetime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFlameFixtureTest::RunTest(const FString& Parameters)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	UWorld* World = Fixture.GetWorld();
	if (!TestNotNull(TEXT("Isolated world"), World)) { return false; }
	for (const FSoftObjectPath& Path : UAcFireComponent::AssetPaths()) { Path.TryLoad(); }
	if (!TestTrue(TEXT("The fire kit loads"), UAcFireComponent::AreAssetsReady())) { return false; }
	UAcAssetLibrary* Library = NewObject<UAcAssetLibrary>();
	// A fixture placement: its retail mesh at the root and its particle program with one retail flame emitter.
	auto MakeFixture = [World](UAcAssetLibrary& Assets, uint32 SetupId, UAcParticleComponent*& OutRetail)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Mesh);
		Actor->AddInstanceComponent(Mesh);
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->RegisterComponent();
		UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Actor);
		Actor->AddInstanceComponent(Program);
		Program->SetupAttachment(Mesh);
		Program->RegisterComponent();
		Program->bExamination = true; // Cell eligibility without a live effects domain.
		Program->SetupId = SetupId;
		Program->Assets = &Assets;
		OutRetail = NewObject<UAcParticleComponent>(Actor);
		Actor->AddInstanceComponent(OutRetail);
		OutRetail->SetupAttachment(Program);
		OutRetail->RegisterComponent();
		Program->Emitters.Add(1).Component = OutRetail;
		return Program;
	};
	FAcLight Blue;
	Blue.Color = FLinearColor(.3f, .5f, 1.f);
	Library->SetupLightDefs.Add(0x020011F8, {Blue});

	// Routing: the families #4566 names; not the game's fire or a sconce, which have their own owners.
	UAcParticleComponent* Retail = nullptr;
	for (const uint32 Other : {0x02000485u, 0x020001F6u})
	{
		UAcStaticParticleComponent* Program = MakeFixture(*Library, Other, Retail);
		UAcFlameFixtureComponent::Attach(*Program, Other);
		TestNull(TEXT("Another owner's fixture takes no flame fixture"), Program->GetOwner()->FindComponentByClass<UAcFlameFixtureComponent>());
	}
	// The magma ball and the fire altar carry a corrupted red of their own; they have no light to take one from.
	for (const uint32 Corrupted : {0x02001659u, 0x020010E2u})
	{
		const AcFire::FFlameFixture Red = AcFire::FindFlameFixture(Corrupted);
		TestTrue(FString::Printf(TEXT("0x%08X burns a red kit fire"), Corrupted), Red.Profile && Red.Tint.Equals(AcFire::CorruptedFireTint));
	}
	for (const uint32 Setup : {0x020011FBu, 0x02000DB4u, 0x02000DB5u, 0x02000DB6u, 0x02000DB7u, 0x02000DB8u, 0x02000DB9u,
		0x02000DBAu, 0x020017CAu, 0x020017CFu})
	{
		TestNotNull(FString::Printf(TEXT("0x%08X burns a kit fire"), Setup), AcFire::FindFlameFixture(Setup).Profile);
	}

	// The mossy fire block burns the kit's flame on its top in its own light's blue; retail's sprite gives way.
	UAcStaticParticleComponent* Block = MakeFixture(*Library, 0x020011F8, Retail);
	UAcFlameFixtureComponent::Attach(*Block, 0x020011F8);
	UAcFlameFixtureComponent::Attach(*Block, 0x020011F8);
	TInlineComponentArray<UAcFlameFixtureComponent*> Owners(Block->GetOwner());
	TestEqual(TEXT("Repeated attach has one owner"), Owners.Num(), 1);
	UAcFlameFixtureComponent* Owner = Block->GetOwner()->FindComponentByClass<UAcFlameFixtureComponent>();
	if (!TestNotNull(TEXT("The fire block takes the owner"), Owner) || !TestTrue(TEXT("Its fire loads"), Owner->LoadPresentation()))
	{
		return false;
	}
	TInlineComponentArray<UAcFireComponent*> Fires(Block->GetOwner());
	if (TestEqual(TEXT("It burns one kit fire"), Fires.Num(), 1))
	{
		TestTrue(TEXT("On the stand-in"), Fires[0]->GetAttachParent() == Owner->Flame);
		TestTrue(TEXT("On the block's top"), Fires[0]->GetRelativeLocation().Equals(AcFire::FlameBlock().Base, .01));
		const FLinearColor ExpectedTint = AcFire::Tinted(AcFire::FlameBlock(), Blue.Color).Tint;
		TArray<USceneComponent*> Children;
		Fires[0]->GetChildrenComponents(true, Children);
		int32 Tinted = 0;
		for (USceneComponent* Child : Children)
		{
			const UStaticMeshComponent* Piece = Cast<UStaticMeshComponent>(Child);
			FLinearColor Tint{FLinearColor::Transparent};
			if (Piece && Piece->GetMaterial(0) && Piece->GetMaterial(0)->GetVectorParameterValue(FName(TEXT("Tint")), Tint) &&
				Tint.Equals(ExpectedTint, .01f))
			{
				++Tinted;
			}
		}
		TestTrue(TEXT("In its light's blue"), Tinted > 0);
	}
	Owner->UpdatePresentation(true);
	TestTrue(TEXT("Retail's sprite gives way under Remastered Effects"), Retail->bPresentationReplaced);
	Owner->UpdatePresentation(false);
	TestFalse(TEXT("Classic Effects hands retail's flame back"), Retail->bPresentationReplaced);
	TestFalse(TEXT("And puts the kit's fire out"), Owner->Flame->IsVisible());
	Owner->UpdatePresentation(true);
	UStaticMeshComponent* Flame = Owner->Flame;
	Owner->DestroyComponent();
	TestFalse(TEXT("Destruction hands retail's flame back"), Retail->bPresentationReplaced);
	TestFalse(TEXT("Destruction retires the fire's stand-in"), Flame->IsRegistered());

	// A wax pillar candle bobs on its default animation's rig, drawn in place of its hidden static mesh: the fire rides
	// the rig, or the candle burns nothing while its retail flame is replaced.
	UAcStaticParticleComponent* Candle = MakeFixture(*Library, 0x02000DB6, Retail);
	UStaticMeshComponent* CandleMesh = CastChecked<UStaticMeshComponent>(Candle->GetOwner()->GetRootComponent());
	UAcDefaultAnimatedSceneryComponent* Rig = NewObject<UAcDefaultAnimatedSceneryComponent>(Candle->GetOwner());
	Candle->GetOwner()->AddInstanceComponent(Rig);
	Rig->PresentOver(*CandleMesh);
	Rig->RegisterComponent();
	UAcFlameFixtureComponent::Attach(*Candle, 0x02000DB6);
	UAcFlameFixtureComponent* CandleOwner = Candle->GetOwner()->FindComponentByClass<UAcFlameFixtureComponent>();
	if (TestNotNull(TEXT("The candle takes the owner"), CandleOwner) && TestTrue(TEXT("Its fire loads"), CandleOwner->LoadPresentation()))
	{
		CandleOwner->UpdatePresentation(true);
		TestFalse(TEXT("The rig hides the candle's static mesh"), CandleMesh->GetVisibleFlag());
		TestTrue(TEXT("The fire rides the rig that draws the candle"), CandleOwner->Flame->GetAttachParent() == Rig);
		TestTrue(TEXT("Retail's flame gives way"), Retail->bPresentationReplaced);
	}
	return true;
}
#endif
