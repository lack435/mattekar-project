#include "AcAuthoredPropPolicy.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEstateSignTest,
	"Mattekar.Rendering.AuthoredProps.EstateSign", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEstateSignTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Estate setup and scenery share the replacement"),
		AcAuthoredProp::Role(0x02000B8E) == AcAuthoredProp::ERole::EstateSign &&
		AcAuthoredProp::Role(0x01002800) == AcAuthoredProp::ERole::EstateSign);
	TestTrue(TEXT("Other signs keep their own artwork"), AcAuthoredProp::Role(0x02000B8F) == AcAuthoredProp::ERole::None);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	UStaticMesh* Original = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Source->SetStaticMesh(Original);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->SetWorldTransform(FTransform(FRotator(0, 37, 0), FVector(4000, -18000, 600)));
	Source->RegisterComponent();
	UAcAuthoredPropComponent::Attach(*Source, 0x02000B8E);
	UAcAuthoredPropComponent::Attach(*Source, 0x02000B8E);
	TestEqual(TEXT("Repeated attach uses one owner"), TInlineComponentArray<UAcAuthoredPropComponent*>(Actor).Num(), 1);
	UAcAuthoredPropComponent* Owner = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (TestNotNull(TEXT("Global authored owner"), Owner))
	{
		Owner->PrepareAssets();
		FlushAsyncLoading();
		TestTrue(TEXT("Saved sign bundle prepared"), Owner->PrepareAssets() && Owner->LoadParts());
		TestEqual(TEXT("Three shared finish batches"), Owner->Parts.Num(), 3);
		for (UStaticMeshComponent* Part : Owner->Parts)
		{
			TestTrue(TEXT("Rotated stamp retains placement"), Part->GetComponentTransform().Equals(Source->GetComponentTransform()));
			TestEqual(TEXT("Four distance LODs"), Part->GetStaticMesh()->GetNumLODs(), 4);
			TestEqual(TEXT("Sign overlay adds no collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		}
		Owner->bApplied = true;
		Source->SetVisibility(false);
		Owner->Restore();
		TestTrue(TEXT("Classic restores the sign"), Source->IsVisible());
		TestTrue(TEXT("Source geometry retained"), Source->GetStaticMesh() == Original);
		TestEqual(TEXT("Source collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		const auto Parts = Owner->Parts;
		Owner->DestroyComponent();
		for (UStaticMeshComponent* Part : Parts) { TestFalse(TEXT("Unloading retires sign parts"), Part->IsRegistered()); }
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
