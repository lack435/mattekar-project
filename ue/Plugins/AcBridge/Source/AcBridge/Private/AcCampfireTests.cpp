#include "AcCampfireComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCampfireTest,
	"Mattekar.Rendering.AuthoredProps.Campfire",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCampfireTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto SpawnMirror = [World](const FVector& Where, const FRotator& Turn)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Mesh);
		Mesh->RegisterComponent();
		Mesh->SetWorldLocationAndRotation(Where, Turn);
		return Mesh;
	};

	// Any other object takes no campfire.
	UStaticMeshComponent* Other = SpawnMirror(FVector(0, 0, 0), FRotator::ZeroRotator);
	UAcCampfireComponent::AttachIfSupported(*Other, 0x02000354, false);
	TestNull(TEXT("Another setup takes no campfire"), Other->GetOwner()->FindComponentByClass<UAcCampfireComponent>());

	UStaticMeshComponent* Bonfire = SpawnMirror(FVector(500, 1200, 80), FRotator(0, 35, 0));
	AActor* Owner = Bonfire->GetOwner();
	// The setup's own light, where retail puts it: low enough that the ring would shadow it.
	const FVector RetailLight(0, 0, 25.8);
	UPointLightComponent* Light = NewObject<UPointLightComponent>(Owner);
	Owner->AddInstanceComponent(Light);
	Light->SetupAttachment(Bonfire);
	Light->SetMobility(EComponentMobility::Movable);
	Light->RegisterComponent();
	Light->SetRelativeLocation(RetailLight);
	UAcCampfireComponent::AttachIfSupported(*Bonfire, AcCampfire::Setup, false);
	UAcCampfireComponent* Campfire = Owner->FindComponentByClass<UAcCampfireComponent>();
	if (!TestNotNull(TEXT("A bonfire takes the campfire"), Campfire)) { return false; }
	UAcCampfireComponent::AttachIfSupported(*Bonfire, AcCampfire::Setup, false);
	TArray<UAcCampfireComponent*> Campfires;
	Owner->GetComponents(Campfires);
	TestEqual(TEXT("Each tick's call keeps the one campfire"), Campfires.Num(), 1);

	// Classic (or nothing loaded yet): retail's sprites stay whole.
	Campfire->Present(false);
	TestFalse(TEXT("Classic keeps the retail sprites"), UAcCampfireComponent::ReplacesRetailSprites(*Owner));
	TestTrue(TEXT("No ring before Remastered asks for one"), Campfire->Ring.IsEmpty());

	Campfire->PresentationLoad.Request(UAcCampfireComponent::AssetPaths());
	FlushAsyncLoading();
	Campfire->Present(true);
	if (!TestEqual(TEXT("The ring's stone, soot, char and embers"), Campfire->Ring.Num(), 4) ||
		!TestNotNull(TEXT("The kit's fire"), Campfire->Fire.Get()))
	{
		return false;
	}
	TestTrue(TEXT("Remastered burns the kit's fire"), Campfire->Fire->IsLit());
	TestTrue(TEXT("The ring shows"), Campfire->Ring[0]->IsVisible());
	TestTrue(TEXT("The native rows give way"), UAcCampfireComponent::ReplacesRetailSprites(*Owner));
	TestFalse(TEXT("The bonfire's own mesh gives way"), Bonfire->IsVisible());
	TestTrue(TEXT("The ring stands where the bonfire stands"),
		Campfire->Ring[0]->GetComponentTransform().Equals(Bonfire->GetComponentTransform(), 1e-3));
	TestTrue(TEXT("The fire burns on the ring's heap"), Campfire->Fire->GetComponentLocation().Equals(
		Bonfire->GetComponentTransform().TransformPosition(AcFire::FireRing().Base), .1));
	TestTrue(TEXT("The light stands in the flames, over the ring's rim"),
		Light->GetRelativeLocation().Z > Campfire->Ring[0]->GetStaticMesh()->GetBoundingBox().Max.Z);

	// Back to Classic: the fire goes out and the bonfire is retail's again.
	Campfire->Present(false);
	TestFalse(TEXT("Classic puts the kit's fire out"), Campfire->Fire->IsLit());
	TestFalse(TEXT("Classic hides the ring"), Campfire->Ring[0]->IsVisible());
	TestFalse(TEXT("Classic hands the sprites back"), UAcCampfireComponent::ReplacesRetailSprites(*Owner));
	TestTrue(TEXT("Classic shows the bonfire's own mesh"), Bonfire->IsVisible());
	TestTrue(TEXT("Classic puts the light back where retail had it"), Light->GetRelativeLocation().Equals(RetailLight, .01));

	// The object turns into something else: the campfire leaves with everything it added.
	Campfire->Present(true);
	const TWeakObjectPtr<UStaticMeshComponent> Stone = Campfire->Ring[0];
	const TWeakObjectPtr<UAcFireComponent> Fire = Campfire->Fire;
	UAcCampfireComponent::AttachIfSupported(*Bonfire, 0x02000354, false);
	TestNull(TEXT("A new setup drops the campfire"), Owner->FindComponentByClass<UAcCampfireComponent>());
	TestFalse(TEXT("Its ring goes"), Stone.IsValid() && !Stone->IsBeingDestroyed());
	TestFalse(TEXT("Its fire goes"), Fire.IsValid() && !Fire->IsBeingDestroyed());
	TestTrue(TEXT("The mesh shows again"), Bonfire->IsVisible());
	TestTrue(TEXT("The light goes back too"), Light->GetRelativeLocation().Equals(RetailLight, .01));

	// A burning bonfire whose setup changes on the frame the client stops drawing it (NODRAW, which the mirror
	// has already applied): the campfire leaves without showing the mesh again.
	UStaticMeshComponent* Hidden = SpawnMirror(FVector(-500, 800, 40), FRotator::ZeroRotator);
	UAcCampfireComponent::AttachIfSupported(*Hidden, AcCampfire::Setup, false);
	UAcCampfireComponent* HiddenFire = Hidden->GetOwner()->FindComponentByClass<UAcCampfireComponent>();
	if (TestNotNull(TEXT("A second bonfire takes the campfire"), HiddenFire))
	{
		HiddenFire->PresentationLoad.Request(UAcCampfireComponent::AssetPaths());
		FlushAsyncLoading();
		HiddenFire->Present(true);
		TestTrue(TEXT("It burns"), UAcCampfireComponent::ReplacesRetailSprites(*Hidden->GetOwner()));
		UAcCampfireComponent::AttachIfSupported(*Hidden, 0x02000354, true);
		TestFalse(TEXT("Torn down under NODRAW, the mesh stays hidden"), Hidden->IsVisible());
	}
	return true;
}
#endif
