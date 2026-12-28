#include "AcGharundimArcanum.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"
#include "AcSavedMeshSlotTestHelpers.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGharundimArcanumTest,
	"Mattekar.Rendering.GharundimArcanum.SavedBundleAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGharundimArcanumTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Exterior preloads outside the review location"), AcTownDecorationAssets::RequiredSets(0xFFFF, 0x010025E3)
		.Contains(AcTownDecorationAssets::ESet::GharundimArcanum));
	TestTrue(TEXT("Basement preloads the bundle"), AcTownDecorationAssets::RequiredSets(0xFFFF, 0x04F80005)
		.Contains(AcTownDecorationAssets::ESet::GharundimArcanum));
	TestFalse(TEXT("Adjacent family stays untouched"), AcGharundimArcanum::IsRoom(0x04F80007));
	int32 NearTriangles = 0;
	int32 FarTriangles = 0;
	for (const FSoftObjectPath& Path : AcGharundimArcanum::AssetPaths())
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset)) { return false; }
		const UStaticMesh* Mesh = Cast<UStaticMesh>(Asset);
		if (!Mesh) { continue; }
		const FStaticMeshRenderData* Render = Mesh->GetRenderData();
		if (!TestNotNull(TEXT("Saved mesh render data"), Render)) { return false; }
		if (!TestTrue(TEXT("Two to four authored LODs (lod_chain and the surface guard drop weak or damaged coarse levels)"), Render->LODResources.Num() >= 2 && Render->LODResources.Num() <= 4)) { return false; }
		NearTriangles += Render->LODResources[0].GetNumTriangles();
		FarTriangles += Render->LODResources.Last().GetNumTriangles();
		for (const FStaticMaterial& Slot : Mesh->GetStaticMaterials())
		{
			TestTrue(TEXT("Finish uses public saved content"), Slot.MaterialInterface &&
				Slot.MaterialInterface->GetPathName().StartsWith(TEXT("/Game/Mattekar/")));
		}
		for (const FStaticMeshLODResources& Level : Render->LODResources)
		{
			for (const FStaticMeshSection& Section : Level.Sections)
			{
				if (Mesh->GetStaticMaterials()[Section.MaterialIndex].MaterialSlotName != TEXT("GH_adobe")) { continue; }
				// Sample the exposed front of the south return, away from its mitre.
				// The FBX regression retained valid triangles/tangents but faced them
				// inward, so one-sided rendering showed the backs of hollow bricks.
				double FrontArea = 0;
				double NormalFacing = 0;
				double WindingFacing = 0;
				for (uint32 Triangle = 0; Triangle < Section.NumTriangles; ++Triangle)
				{
					const uint32 Start = Section.FirstIndex + Triangle * 3;
					const uint32 First = Level.IndexBuffer.GetIndex(Start);
					const uint32 Second = Level.IndexBuffer.GetIndex(Start + 1);
					const uint32 Third = Level.IndexBuffer.GetIndex(Start + 2);
					const FPositionVertexBuffer& Positions = Level.VertexBuffers.PositionVertexBuffer;
					const FVector3f A = Positions.VertexPosition(First);
					const FVector3f B = Positions.VertexPosition(Second);
					const FVector3f C = Positions.VertexPosition(Third);
					const FVector3f Center = (A + B + C) / 3.f;
					if (Center.Y >= -337.f || Center.X <= -315.f || Center.X >= -170.f ||
						Center.Z <= 60.f || Center.Z >= 130.f) { continue; }
					const FVector3f Cross = FVector3f::CrossProduct(B - A, C - A);
					const FStaticMeshVertexBuffer& Frames = Level.VertexBuffers.StaticMeshVertexBuffer;
					FrontArea += Cross.Size();
					NormalFacing -= Cross.Size() * (Frames.VertexTangentZ(First).Y +
						Frames.VertexTangentZ(Second).Y + Frames.VertexTangentZ(Third).Y) / 3.;
					// UE's clockwise front-face winding has the opposite cross product.
					WindingFacing += Cross.Y;
				}
				TestTrue(TEXT("Adobe fronts exist at every LOD"), FrontArea > 1000.);
				TestTrue(TEXT("Adobe front normals face out"), NormalFacing > FrontArea * .5);
				TestTrue(TEXT("Adobe front winding faces out"), WindingFacing > FrontArea * .5);
			}
			int32 InvalidFrames = 0;
			const FStaticMeshVertexBuffer& Vertices = Level.VertexBuffers.StaticMeshVertexBuffer;
			for (uint32 Index = 0; Index < Vertices.GetNumVertices(); ++Index)
			{
				const FVector3f Tangent = Vertices.VertexTangentX(Index);
				const FVector3f Normal = Vertices.VertexTangentZ(Index);
				if (InvalidFrames == 0 && (Tangent.SizeSquared() < .5f || Normal.SizeSquared() < .5f))
				{
					AddInfo(FString::Printf(TEXT("First invalid frame in %s at %s; tangent %s normal %s"),
						*Mesh->GetName(), *Level.VertexBuffers.PositionVertexBuffer.VertexPosition(Index).ToString(),
						*Tangent.ToString(), *Normal.ToString()));
				}
				InvalidFrames += Tangent.ContainsNaN() || Normal.ContainsNaN() ||
					Tangent.SizeSquared() < .5f || Normal.SizeSquared() < .5f ? 1 : 0;
			}
			TestEqual(*FString::Printf(TEXT("%s tangent frames"), *Mesh->GetName()), InvalidFrames, 0);
		}
	}
	TestTrue(TEXT("Complete near geometry stays below 250k triangles"), NearTriangles > 0 && NearTriangles < 250000);
	// The far level is LOD2 where LOD3 kept most of it (#4995): about 30% of near.
	TestTrue(TEXT("Far geometry is below one third of near geometry"), FarTriangles < NearTriangles / 3);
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
	UMaterialInterface* Original = Source->GetMaterial(0);
	const TMap<FName, int32> Slots{{Source->GetMaterialSlotNames()[0], 0}};
	const TArray<uint32> Surfaces{0x08000722};
	AcGharundimArcanum::AttachRoom(*Source, 0x04EC0001, Slots, Surfaces);
	TestNull(TEXT("Holtburg room stays untouched"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	// A missing finish must keep the whole native presentation, including doors.
	UStaticMesh* Exterior = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcGharundimArcanum::AssetRoot) + TEXT("SM_exterior"));
	UMaterialInterface* Saved = Exterior->GetMaterial(0);
	SetSavedMeshSlot(*Exterior, 0, nullptr);
	AcGharundimArcanum::AttachRoom(*Source, 0x04F80001, Slots, Surfaces);
	TestNull(TEXT("Incomplete bundle retains native door lining"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	SetSavedMeshSlot(*Exterior, 0, Saved);
	AcGharundimArcanum::AttachRoom(*Source, 0x04F80001, Slots, Surfaces);
	AcGharundimArcanum::AttachRoom(*Source, 0x04F80001, Slots, Surfaces);
	if (UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
	{
		TestEqual(TEXT("One door lining after repeated binding"), Owner->Additions.Num(), 1);
		Owner->Present(true);
		TestTrue(TEXT("Remastered masks the native lining"), Source->GetMaterial(0) != Original);
		if (!Owner->Additions.IsEmpty())
		{
			TestTrue(TEXT("Lining follows native placement"), Owner->Additions[0]->GetComponentTransform().Equals(Pose));
			TestEqual(TEXT("Authored lining ignores pawn collision"), Owner->Additions[0]->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		}
		Owner->Present(false);
		TestTrue(TEXT("Classic restores native finish"), Source->IsVisible() && Source->GetMaterial(0) == Original);
		TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	}
	else { AddError(TEXT("Arcanum door lining did not bind")); }
	World->DestroyWorld(false);
	return true;
}
#endif
