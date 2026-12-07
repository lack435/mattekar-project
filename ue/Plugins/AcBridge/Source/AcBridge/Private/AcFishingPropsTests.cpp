#include "AcAuthoredPropPolicy.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFishingPropsTest,
	"Mattekar.Rendering.AuthoredProps.Fishing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFishingPropsTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Room glow is outside the prop replacement set"),
		AcAuthoredProp::Role(0x020005B2) == AcAuthoredProp::ERole::None);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	for (const uint32 Identity : {0x01002E29u, 0x01002DE6u, 0x02000602u, 0x02000603u, 0x02000CB0u})
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		UStaticMesh* Original = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		Source->SetStaticMesh(Original);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetWorldTransform(FTransform(FRotator(12, 37, 0), FVector(4000, -18000, 600), FVector(.7, 1.2, .9)));
		Source->RegisterComponent();
		UAcAuthoredPropComponent::Attach(*Source, Identity);
		UAcAuthoredPropComponent::Attach(*Source, Identity);
		TestEqual(TEXT("Repeated attach uses one owner"), TInlineComponentArray<UAcAuthoredPropComponent*>(Actor).Num(), 1);
		UAcAuthoredPropComponent* Owner = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
		if (TestNotNull(TEXT("Identity replacement owner"), Owner))
		{
			Owner->PrepareAssets();
			FlushAsyncLoading();
			TestTrue(TEXT("Saved fishing prop prepared"), Owner->PrepareAssets() && Owner->LoadParts());
			TestEqual(TEXT("Complete finish set"), Owner->Parts.Num(), Identity == 0x02000602u ? 2 : 1);
			for (UStaticMeshComponent* Part : Owner->Parts)
			{
				TestTrue(TEXT("Mounted prop retains rotation and scale"), Part->GetComponentTransform().Equals(Source->GetComponentTransform()));
				TestEqual(TEXT("Three authored LODs"), Part->GetStaticMesh()->GetNumLODs(), 3);
				TestEqual(TEXT("Replacement adds no collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
			}
			Owner->bApplied = true;
			Source->SetVisibility(false);
			Owner->Restore();
			TestTrue(TEXT("Classic restores original visibility"), Source->IsVisible());
			TestTrue(TEXT("Source geometry retained"), Source->GetStaticMesh() == Original);
			TestEqual(TEXT("Source collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
			const TArray<TObjectPtr<UStaticMeshComponent>> Parts = Owner->Parts;
			Owner->DestroyComponent();
			for (UStaticMeshComponent* Part : Parts) { TestFalse(TEXT("Unload retires fishing prop"), Part->IsRegistered()); }
		}
		Actor->Destroy();
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
