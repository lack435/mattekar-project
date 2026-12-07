#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AcShoTower.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoTowerReturnTest,
	"Mattekar.Rendering.ShoTower.ReturnRoomOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoTowerReturnTest::RunTest(const FString& Parameters)
{
	TArray<FSoftObjectPath> Paths = AcShoTower::InteriorAssetPaths();
	Paths.Append(AcShoTower::PagodaInteriorAssetPaths());
	for (const FSoftObjectPath& Path : Paths)
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad()))
		{
			return false;
		}
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	for (const uint32 Shape : {0x03630008u, 0x0363000Au, 0x05620005u, 0x05620007u})
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->AddInstanceComponent(Source);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Native);
		Source->RegisterComponent();
		const FTransform Frame(FRotator(0, 37, 0), FVector(7100, -6500, 1500), FVector(1.2));
		Source->SetWorldTransform(Frame);
		AcShoTower::AttachRoom(*Source, Shape, Frame);
		UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		TArray<UStaticMeshComponent*> Details;
		Actor->GetComponents(Details);
		Details.RemoveAll([](const UStaticMeshComponent* Component) { return !Component->ComponentHasTag(TEXT("ShoTowerAuthored")); });
		if (!TestNotNull(TEXT("Each doorway owner receives its saved return"), Owner) ||
			!TestEqual(TEXT("Each doorway owns one return"), Details.Num(), 1))
		{
			return false;
		}
		UStaticMeshComponent* Detail = Details[0];
		TestTrue(TEXT("Rotated scaled native frame is retained"), Detail->GetComponentTransform().Equals(Frame));
		const FStaticMeshRenderData* Data = Detail->GetStaticMesh()->GetRenderData();
		if (!TestNotNull(TEXT("The return has render data"), Data))
		{
			return false;
		}
		TestTrue(TEXT("The return retains three or four LODs"), Data->LODResources.Num() >= 3 && Data->LODResources.Num() <= 4);
		const float Side = Shape == 0x03630008u || Shape == 0x05620005u ? -1.f : 1.f;
		for (int32 Index = 0; Index < Data->LODResources.Num(); ++Index)
		{
			const FPositionVertexBuffer& Positions = Data->LODResources[Index].VertexBuffers.PositionVertexBuffer;
			bool bFitsNativeDoorway = Positions.GetNumVertices() > 0;
			for (uint32 Vertex = 0; Vertex < Positions.GetNumVertices(); ++Vertex)
			{
				const FVector3f Position = Positions.VertexPosition(Vertex);
				bFitsNativeDoorway &= FMath::Abs(Position.X) <= 110.f && Position.Z >= 490.f && Position.Z <= 760.f &&
					Position.Y * Side >= 690.f && Position.Y * Side <= 760.f;
			}
			const FString Context = FString::Printf(TEXT("%08X LOD%d fits its native doorway footprint"), Shape, Index);
			TestTrue(*Context, bFitsNativeDoorway);
		}
	}
	return !HasAnyErrors();
}
#endif
