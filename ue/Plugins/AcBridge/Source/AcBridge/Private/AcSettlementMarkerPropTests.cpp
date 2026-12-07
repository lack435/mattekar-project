#include "AcAuthoredPropComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropPolicy.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettlementMarkerPropTest,
	"Mattekar.Rendering.AuthoredProps.SettlementMarker",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettlementMarkerPropTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Only the complete marker setup selects the two-part overlay"),
		AcAuthoredProp::Role(0x02000BA5) == AcAuthoredProp::ERole::SettlementMarker &&
		AcAuthoredProp::Role(0x0100280D) == AcAuthoredProp::ERole::None);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	UStaticMesh* Original = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Source->SetStaticMesh(Original);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->SetWorldTransform(FTransform(FRotator(0, 37, 0), FVector(4000, -18000, 600)));
	Source->RegisterComponent();
	UAcAuthoredPropComponent::Attach(*Source, 0x02000BA5);
	UAcAuthoredPropComponent::Attach(*Source, 0x02000BA5);
	TestEqual(TEXT("Repeated attachment retains one owner"), TInlineComponentArray<UAcAuthoredPropComponent*>(Actor).Num(), 1);
	UAcAuthoredPropComponent* Overlay = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("Marker owner"), Overlay)) { return false; }
	Overlay->PrepareAssets();
	FlushAsyncLoading();
	if (!TestTrue(TEXT("Saved marker bundle loads"), Overlay->LoadParts())) { return false; }
	if (!TestEqual(TEXT("Fixed column and moving figure"), Overlay->Parts.Num(), 2)) { return false; }
	for (UStaticMeshComponent* Part : Overlay->Parts)
	{
		TestEqual(TEXT("Four authored distance levels"), Part->GetStaticMesh()->GetNumLODs(), 4);
		TestEqual(TEXT("Replacement adds no gameplay collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		TestTrue(TEXT("Replacement retains native placement"), Part->GetComponentTransform().Equals(Source->GetComponentTransform()));
	}
	TestTrue(TEXT("Both pieces share the saved bronze finish"),
		Overlay->Parts[0]->GetMaterial(0) == Overlay->Parts[1]->GetMaterial(0));
	Overlay->bApplied = true;
	Source->SetVisibility(false);
	Overlay->Restore();
	TestTrue(TEXT("Classic restores the original shell"), Source->IsVisible());
	TestTrue(TEXT("Native geometry is retained"), Source->GetStaticMesh() == Original);
	TestEqual(TEXT("Native collision is retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	const TArray<TObjectPtr<UStaticMeshComponent>> Parts = Overlay->Parts;
	Overlay->DestroyComponent();
	for (const UStaticMeshComponent* Part : Parts)
	{
		TestFalse(TEXT("Owner cleanup removes both draws"), Part->IsRegistered());
	}
	return true;
}
#endif
