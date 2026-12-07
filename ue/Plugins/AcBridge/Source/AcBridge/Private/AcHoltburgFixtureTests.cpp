#include "AcHoltburgFixtureComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcDungeonAmbientChannels.h"
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "AcParticleTestWorld.h"
#include "AcStaticParticles.h"
#include "Components/StaticMeshComponent.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHoltburgFixtureRoutingTest,
	"Mattekar.Rendering.HoltburgFixtures.GlobalLampRouting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHoltburgFixtureRoutingTest::RunTest(const FString& Parameters)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	UWorld* World = Fixture.GetWorld();
	if (!TestNotNull(TEXT("Isolated world"), World)) { return false; }
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Mesh);
	Actor->AddInstanceComponent(Mesh);
	Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	Mesh->RegisterComponent();
	UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Actor);
	Actor->AddInstanceComponent(Program);
	Program->SetupAttachment(Mesh);
	Program->RegisterComponent();
	UAcHoltburgFixtureComponent::AttachIfSupported(*Program, 0x020005D9, 0x64D5001C);
	TestNull(TEXT("Separate standing candle keeps its own owner"),
		Actor->FindComponentByClass<UAcHoltburgFixtureComponent>());
	UAcHoltburgFixtureComponent::AttachIfSupported(*Program, 0x0200043B, 0x64D5001C);
	TestNull(TEXT("Chimney is not a street lamp"),
		Actor->FindComponentByClass<UAcHoltburgFixtureComponent>());
	UAcHoltburgFixtureComponent::AttachIfSupported(*Program, 0x020005D8, 0x64D5001C);
	UAcHoltburgFixtureComponent* Lamp = Actor->FindComponentByClass<UAcHoltburgFixtureComponent>();
	if (!TestNotNull(TEXT("Stonehold outdoor lamp attaches"), Lamp)) { return false; }
	UAcHoltburgFixtureComponent::AttachIfSupported(*Program, 0x020005D8, 0x64D5001C);
	TInlineComponentArray<UAcHoltburgFixtureComponent*> Owners(Actor);
	TestEqual(TEXT("Repeated attachment has one owner"), Owners.Num(), 1);
	TestEqual(TEXT("Native collision retained"), Mesh->GetCollisionEnabled(), ECollisionEnabled::QueryAndPhysics);
	// The kit's fire burns in place of the lamp's flame, standing on its burner.
	for (const TCHAR* Name : {TEXT("SM_iron"), TEXT("SM_glass"), TEXT("SM_flame")})
	{
		TestNotNull(Name, LoadObject<UObject>(nullptr, *(FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/")) + Name)));
	}
	for (const FSoftObjectPath& Path : UAcFireComponent::AssetPaths())
	{
		TestNotNull(*Path.ToString(), Path.TryLoad());
	}
	TArray<UAcFireComponent*> LampFires;
	if (TestTrue(TEXT("Lamp kit loads"), Lamp->LoadPresentation()) && TestEqual(TEXT("Three lamp parts"), Lamp->Parts.Num(), 3))
	{
		TestTrue(TEXT("The lamp takes the props' ambient"), AcDungeonAmbientChannels::ReceiverFor(GetLightingChannelMaskForStruct(Lamp->Parts[0]->LightingChannels)) == AcDungeonAmbientChannels::EReceiver::Prop);
		TInlineComponentArray<UAcFireComponent*> Fires(Actor);
		LampFires = Fires;
		if (TestEqual(TEXT("One kit fire in the lamp"), Fires.Num(), 1))
		{
			TestTrue(TEXT("It stands on the flame part"), Fires[0]->GetAttachParent() == Lamp->Parts[2]);
			TestTrue(TEXT("It stands on the burner"), Fires[0]->GetComponentLocation().Equals(
				Program->GetComponentTransform().TransformPosition(AcFire::StreetLamp().Base), 0.01));
			float Width = 0.f;
			for (USceneComponent* Child : Fires[0]->GetAttachChildren())
			{
				const UPrimitiveComponent* Piece = Cast<UPrimitiveComponent>(Child);
				const UMaterialInstanceDynamic* Material = Piece ? Cast<UMaterialInstanceDynamic>(Piece->GetMaterial(0)) : nullptr;
				if (Material && Material->GetScalarParameterValue(FName(TEXT("Width")), Width)) { break; }
			}
			TestTrue(TEXT("Its flame is the lamp profile's"), FMath::IsNearlyEqual(Width, AcFire::StreetLamp().Footprint.X, .01f));
		}
	}
	Lamp->DestroyComponent();
	for (const UAcFireComponent* Fire : LampFires)
	{
		TestFalse(TEXT("Destroying the lamp retires its fire"), IsValid(Fire) && Fire->IsRegistered());
	}
	UAcHoltburgFixtureComponent::AttachIfSupported(*Program, 0x020005D8, 0x64D5012C);
	TestNull(TEXT("Indoors the tall stand is a candlestick, not the street lamp"),
		Actor->FindComponentByClass<UAcHoltburgFixtureComponent>());
	// The same model placed lit elsewhere (0x020016B3) is the lamp too; placed without a light
	// (0x02001AAE, #3727) it stays a standing candle.
	UAcHoltburgFixtureComponent::AttachIfSupported(*Program, 0x020016B3, 0x64D5001C);
	Lamp = Actor->FindComponentByClass<UAcHoltburgFixtureComponent>();
	if (TestNotNull(TEXT("The lit twin takes the lamp"), Lamp))
	{
		Lamp->DestroyComponent();
	}
	// A replaced program on the same actor takes a fresh lamp; the old one goes with its program.
	UAcHoltburgFixtureComponent::AttachIfSupported(*Program, 0x020005D8, 0x64D5001C);
	UAcStaticParticleComponent* Replacement = NewObject<UAcStaticParticleComponent>(Actor);
	Actor->AddInstanceComponent(Replacement);
	Replacement->SetupAttachment(Mesh);
	Replacement->RegisterComponent();
	UAcHoltburgFixtureComponent::AttachIfSupported(*Replacement, 0x020005D8, 0x64D5001C);
	TInlineComponentArray<UAcHoltburgFixtureComponent*> Lamps(Actor);
	TArray<UAcHoltburgFixtureComponent*> LiveLamps = Lamps.FilterByPredicate(
		[](const UAcHoltburgFixtureComponent* Each) { return IsValid(Each) && Each->IsRegistered(); });
	if (TestEqual(TEXT("A replaced program keeps one lamp"), LiveLamps.Num(), 1))
	{
		TestTrue(TEXT("Following the new program"), LiveLamps[0]->Source == Replacement);
		LiveLamps[0]->DestroyComponent();
	}
	UAcHoltburgFixtureComponent::AttachIfSupported(*Program, 0x02001AAE, 0x5756015C);
	TestNull(TEXT("The unlit candle on a pole is no lamp"), Actor->FindComponentByClass<UAcHoltburgFixtureComponent>());
	return true;
}
#endif
