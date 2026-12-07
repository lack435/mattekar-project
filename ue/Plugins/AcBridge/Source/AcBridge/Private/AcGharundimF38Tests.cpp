#include "AcGharundimF38.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGharundimF38Test,
	"Mattekar.Rendering.GharundimF38.SavedBundleAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGharundimF38Test::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Exterior preloads in every copy"), AcTownDecorationAssets::RequiredSets(0xFFFF, 0x01000F38)
		.Contains(AcTownDecorationAssets::ESet::GharundimF38));
	TestFalse(TEXT("Adjacent family stays untouched"), AcGharundimF38::IsRoom(0x03CF001A));
	int32 ClothMeshes = 0;
	for (const FSoftObjectPath& Path : AcGharundimF38::AssetPaths())
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset)) { return false; }
		UStaticMesh* Mesh = Cast<UStaticMesh>(Asset);
		if (!Mesh || !Path.ToString().Contains(TEXT("/BuildingF38/"))) { continue; }
		const FStaticMeshRenderData* Render = Mesh->GetRenderData();
		if (!TestNotNull(TEXT("Saved mesh render data"), Render)) { return false; }
		TestTrue(TEXT("Three or four authored LODs"), Render->LODResources.Num() >= 3 && Render->LODResources.Num() <= 4);
		if (Render->LODResources.Num() < 3) { return false; }
		TestTrue(TEXT("Far LOD reduces geometry"), Render->LODResources.Last().GetNumTriangles() < Render->LODResources[0].GetNumTriangles());
		for (const FStaticMaterial& Slot : Mesh->GetStaticMaterials())
		{
			TestNotNull(TEXT("Saved finish"), Slot.MaterialInterface.Get());
			TestTrue(TEXT("Finish uses public saved content"), Slot.MaterialInterface &&
				Slot.MaterialInterface->GetPathName().StartsWith(TEXT("/Game/Mattekar/")));
		}
		const bool bCloth = Mesh->GetName().Contains(TEXT("_canopy_"));
		ClothMeshes += bCloth ? 1 : 0;
		for (const FStaticMeshLODResources& Level : Render->LODResources)
		{
			int32 InvalidFrames = 0;
			const FStaticMeshVertexBuffer& Vertices = Level.VertexBuffers.StaticMeshVertexBuffer;
			for (uint32 Index = 0; Index < Vertices.GetNumVertices(); ++Index)
			{
				const FVector3f Tangent = Vertices.VertexTangentX(Index);
				const FVector3f Normal = Vertices.VertexTangentZ(Index);
				InvalidFrames += Tangent.ContainsNaN() || Normal.ContainsNaN() ||
					Tangent.SizeSquared() < .5f || Normal.SizeSquared() < .5f ? 1 : 0;
			}
			TestEqual(*FString::Printf(TEXT("%s tangent frames"), *Mesh->GetName()), InvalidFrames, 0);
			if (bCloth)
			{
				const FColorVertexBuffer& Colors = Level.VertexBuffers.ColorVertexBuffer;
				TestTrue(TEXT("Cloth retains motion weights"), Colors.GetNumVertices() > 0);
				bool bPinned = false;
				bool bMoving = false;
				for (uint32 Index = 0; Index < Colors.GetNumVertices(); ++Index)
				{
					bPinned |= Colors.VertexColor(Index).R == 0;
					bMoving |= Colors.VertexColor(Index).R > 0;
				}
				TestTrue(TEXT("Cloth LOD has fixed edges and moving centers"), bPinned && bMoving);
			}
		}
	}
	TestEqual(TEXT("Six fitted cloth meshes"), ClothMeshes, 6);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Source->SetStaticMesh(Native);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->RegisterComponent();
	const FTransform Pose(FRotator(0, 90, 0), FVector(7350, -6100, 1200));
	Source->SetWorldTransform(Pose);
	AcGharundimF38::AttachProp(*Source, 0x03AD0000, 0x0200038C);
	TestNull(TEXT("Unrelated stair placement retains its owner"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	AcGharundimF38::AttachProp(*Source, 0x03CF0000, 0x0200038C);
	AcGharundimF38::AttachProp(*Source, 0x03CF0000, 0x0200038C);
	if (UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
	{
		TestEqual(TEXT("One stair overlay"), Owner->Additions.Num(), 1);
		Owner->Present(true);
		TestFalse(TEXT("Remastered hides old stair"), Source->IsVisible());
		if (!Owner->Additions.IsEmpty())
		{
			const FTransform Expected = FTransform(FRotator(0, 180, 0)) * Pose;
			TestTrue(TEXT("Stair aligns with its native placement"), Owner->Additions[0]->GetComponentTransform().Equals(Expected));
			TestEqual(TEXT("Authored stairs ignore pawn collision"), Owner->Additions[0]->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		}
		Owner->Present(false);
		TestTrue(TEXT("Classic restores native mesh"), Source->IsVisible() && Source->GetStaticMesh() == Native);
		TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	}
	else { AddError(TEXT("F38 stair did not bind")); }
	AActor* BenchActor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Bench = NewObject<UStaticMeshComponent>(BenchActor);
	BenchActor->SetRootComponent(Bench);
	Bench->SetStaticMesh(Native);
	Bench->RegisterComponent();
	FAcScenePlacement Building{};
	Building.ModelId = AcGharundimF38::ExteriorId;
	Building.AcPos = FVector(71, 83, 12);
	Building.AcRot = FQuat(FVector::UpVector, .7);
	Building.Scale = 1;
	FAcScenePlacement Seat{};
	Seat.ModelId = 0x02000120;
	Seat.AcPos = Building.AcPos + Building.AcRot.RotateVector(FVector(-2.104, -9.117, 5.205));
	FAcScenePlacement OtherBuilding = Building;
	OtherBuilding.ModelId = 0x01000F37;
	AcGharundimF38::AttachRoofBench(*Bench, Seat, TArray<FAcScenePlacement>({OtherBuilding}));
	TestNull(TEXT("Same seat next to another building stays native"), BenchActor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	FAcScenePlacement Nearby = Seat;
	Nearby.AcPos.Z += 1;
	AcGharundimF38::AttachRoofBench(*Bench, Nearby, TArray<FAcScenePlacement>({Building}));
	TestNull(TEXT("Nearby unrelated bench stays native"), BenchActor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	AcGharundimF38::AttachRoofBench(*Bench, Seat, TArray<FAcScenePlacement>({Building}));
	TestNotNull(TEXT("Rotated translated F38 roof bench binds"), BenchActor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	AActor* BookActor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Book = NewObject<UStaticMeshComponent>(BookActor);
	BookActor->SetRootComponent(Book);
	Book->SetStaticMesh(Native);
	Book->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Book->RegisterComponent();
	const UBodySetup* NativeBookBody = Book->GetBodySetup();
	AcGharundimF38::AttachProp(*Book, 0x03CF0000, 0x02000154);
	TestNull(TEXT("Discarded book has no F38 replacement owner"), BookActor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	TestTrue(TEXT("Discarded book retains visible retail geometry"), Book->GetStaticMesh() == Native && Book->IsVisible());
	TestTrue(TEXT("Discarded book retains its collision body"), Book->GetBodySetup() == NativeBookBody);
	TestEqual(TEXT("Discarded book retains its collision mode"), Book->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	TInlineComponentArray<UStaticMeshComponent*> BookVisuals(BookActor);
	TestEqual(TEXT("Discarded book has no authored F38 geometry"), BookVisuals.Num(), 1);
	World->DestroyWorld(false);
	return true;
}
#endif
