#include "AcAuthoredPropComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFlamePillarPropTest,
	"Mattekar.Rendering.AuthoredProps.FlamePillar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFlamePillarPropTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	UStaticMesh* Fixture = DuplicateObject<UStaticMesh>(
		LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")), Actor);
	UStaticMeshSocket* Socket = NewObject<UStaticMeshSocket>(Fixture);
	Socket->SocketName = TEXT("Part00");
	Fixture->AddSocket(Socket);
	Source->SetStaticMesh(Fixture);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->RegisterComponent();
	UAcAuthoredPropComponent::Attach(*Source, 0x02000BBF);
	UAcAuthoredPropComponent::Attach(*Source, 0x02000BBF);
	TestEqual(TEXT("One owner per source"), TInlineComponentArray<UAcAuthoredPropComponent*>(Actor).Num(), 1);
	UAcAuthoredPropComponent* Overlay = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("Flame-pillar owner"), Overlay)) { return false; }
	Overlay->PrepareAssets();
	FlushAsyncLoading();
	if (!TestTrue(TEXT("Saved pillar loads"), Overlay->LoadParts())) { return false; }
	if (!TestEqual(TEXT("One combined draw"), Overlay->Parts.Num(), 1)) { return false; }
	UStaticMeshComponent* Part = Overlay->Parts[0];
	TestEqual(TEXT("Three automatic distance levels"), Part->GetStaticMesh()->GetNumLODs(), 3);
	TestEqual(TEXT("Replacement has no collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	Overlay->UpdateFlamePillar(true);
	Overlay->UpdateFlamePillar(true);
	if (!TestEqual(TEXT("Repeated updates retain one light"), Overlay->Lights.Num(), 1)) { return false; }
	UPointLightComponent* Light = Overlay->Lights[0];
	TestTrue(TEXT("Red illumination is active"), Light->IsVisible() && Light->Intensity > 0.f && Light->GetLightColor().R > Light->GetLightColor().G);
	TestTrue(TEXT("Light follows replacement part"), Light->GetAttachParent() == Part);
	TestTrue(TEXT("Tube runs vertically"), FMath::Abs(Light->GetForwardVector().Z) > .999f);
	Overlay->Restore();
	TestFalse(TEXT("Classic disables red illumination"), Light->IsVisible());
	Overlay->UpdateFlamePillar(true);
	TestTrue(TEXT("Resume reuses light"), Overlay->Lights[0] == Light && Light->IsVisible());
	TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	Overlay->DestroyComponent();
	TestFalse(TEXT("Cleanup unregisters light"), Light->IsRegistered());
	TestFalse(TEXT("Cleanup unregisters replacement"), Part->IsRegistered());
	// Missing default-rig routes use native static scenery, sometimes instanced
	// on one landblock actor. Neither fallback may draw a Part00-space replacement.
	UInstancedStaticMeshComponent* Instances = NewObject<UInstancedStaticMeshComponent>(Actor);
	Instances->SetStaticMesh(Fixture);
	Instances->RegisterComponent();
	Instances->AddInstance(FTransform(FVector(3000, 0, 0)));
	UAcAuthoredPropComponent::Attach(*Instances, 0x02000BBF);
	Overlay = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("Fallback owner"), Overlay)) { return false; }
	TestFalse(TEXT("Instanced fallback stays native even with a socket"), Overlay->LoadParts());
	Overlay->UpdateFlamePillar(true);
	TestTrue(TEXT("Fallback creates neither replacement nor stray light"), Overlay->Parts.IsEmpty() && Overlay->Lights.IsEmpty());
	TestTrue(TEXT("Native fallback remains visible"), Instances->IsVisible());
	Overlay->DestroyComponent();
	Source->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	UAcAuthoredPropComponent::Attach(*Source, 0x02000BBF);
	Overlay = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("Missing-part owner"), Overlay)) { return false; }
	TestFalse(TEXT("Missing Part00 stays native"), Overlay->LoadParts());
	Overlay->DestroyComponent();
	return true;
}
#endif
