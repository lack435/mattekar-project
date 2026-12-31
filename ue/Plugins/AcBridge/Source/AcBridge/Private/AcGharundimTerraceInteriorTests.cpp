#include "AcGharundimTerraceInterior.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGharundimTerraceInteriorTest,
	"Mattekar.Rendering.GharundimTerrace.InteriorSavedBundleAndContext",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGharundimTerraceInteriorTest::RunTest(const FString& Parameters)
{
	const TArray<uint32> Surfaces = {0x0800071D, 0x08000719, 0x0800071B, 0x080004BB};
	TestTrue(TEXT("Terrace tileset matches"), AcGharundimTerraceInterior::Matches(0x03AD0003, Surfaces));
	TestFalse(TEXT("Other tileset stays native"), AcGharundimTerraceInterior::Matches(0x03AD0003, {0x08000144}));
	TestFalse(TEXT("Bazaar stays with its owner"), AcGharundimTerraceInterior::Matches(0x03B10019, Surfaces));
	TestFalse(TEXT("Unsupported adjacent shape stays native"), AcGharundimTerraceInterior::IsRoom(0x03AD000E));
	TestTrue(TEXT("Any placement preloads the family"), AcTownDecorationAssets::RequiredSets(0xFFFF, 0x03AD0003)
		.Contains(AcTownDecorationAssets::ESet::GharundimTerraceInterior));
	for (const FSoftObjectPath& Path : AcGharundimTerraceInterior::AssetPaths())
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset)) { return false; }
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render)) { return false; }
			TestEqual(TEXT("Four distance LODs"), Render->LODResources.Num(), 4);
			for (const FStaticMaterial& Slot : Mesh->GetStaticMaterials())
			{
				TestNotNull(TEXT("Saved material dependency"), Slot.MaterialInterface.Get());
			}
			if (Path.ToString().StartsWith(AcGharundimTerraceInterior::AssetRoot))
			{
				// Regression: weighted-normal imports produced zero tangent frames on
				// valid, thin ornament and floor edges. Check the actual saved buffers.
				for (const FStaticMeshLODResources& Level : Render->LODResources)
				{
					const FStaticMeshVertexBuffer& Vertices = Level.VertexBuffers.StaticMeshVertexBuffer;
					int32 InvalidFrames = 0;
					for (uint32 Index = 0; Index < Vertices.GetNumVertices(); ++Index)
					{
						const FVector3f Tangent = Vertices.VertexTangentX(Index);
						const FVector3f Normal = Vertices.VertexTangentZ(Index);
						if (Tangent.ContainsNaN() || Normal.ContainsNaN() ||
							Tangent.SizeSquared() < .5f || Normal.SizeSquared() < .5f)
						{
							++InvalidFrames;
						}
					}
					TestEqual(*FString::Printf(TEXT("%s has valid tangent frames"), *Mesh->GetName()), InvalidFrames, 0);
				}
			}
		}
	}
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
	AcGharundimTerraceInterior::AttachProp(*Source, 0x03B10019, 0x0200035B, Surfaces);
	TestNull(TEXT("Unrelated basket retains native owner"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	AcGharundimTerraceInterior::AttachRoom(*Source, 0x03AD0003, {}, Surfaces);
	AcGharundimTerraceInterior::AttachRoom(*Source, 0x03AD0003, {}, Surfaces);
	if (UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
	{
		TestEqual(TEXT("Repeated binding adds only the owning room"), Owner->Additions.Num(), 1);
		Owner->Present(true);
		if (!Owner->Additions.IsEmpty())
		{
			TestTrue(TEXT("Rotated native cell frame retained"), Owner->Additions[0]->GetComponentTransform().Equals(Pose));
			TestEqual(TEXT("Overlay ignores pawn collision"), Owner->Additions[0]->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
			// The native cell stays the room's Lumen proxy (#4127).
			TestTrue(TEXT("Overlay adds no distance field or Lumen cards"),
				!Owner->Additions[0]->bAffectDistanceFieldLighting && !Owner->Additions[0]->bAffectDynamicIndirectLighting);
		}
		Owner->Present(false);
		TestTrue(TEXT("Classic restores the native room"), Source->IsVisible());
		TestTrue(TEXT("Native mesh is retained"), Source->GetStaticMesh() == Native);
		TestEqual(TEXT("Native collision is retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	}
	else { AddError(TEXT("Matching room did not bind")); }
	AActor* BasinActor = World->SpawnActor<AActor>();
	UStaticMeshComponent* BasinSource = NewObject<UStaticMeshComponent>(BasinActor);
	BasinActor->SetRootComponent(BasinSource);
	UStaticMesh* NativeBasin = NewObject<UStaticMesh>(GetTransientPackage());
	UMaterialInterface* Water = Native->GetMaterial(0);
	NativeBasin->GetStaticMaterials().Add(FStaticMaterial(Water, TEXT("surface_0x080001A1")));
	BasinSource->SetStaticMesh(NativeBasin);
	BasinSource->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	BasinSource->RegisterComponent();
	AcGharundimTerraceInterior::AttachProp(*BasinSource, 0x03AD0003, 0x02000116, Surfaces);
	AcGharundimTerraceInterior::AttachProp(*BasinSource, 0x03AD0003, 0x02000116, Surfaces);
	if (UAcHoltburgPresentationComponent* Owner = BasinActor->FindComponentByClass<UAcHoltburgPresentationComponent>())
	{
		TestEqual(TEXT("Repeated binding adds one basin"), Owner->Additions.Num(), 1);
		Owner->Present(true);
		TestFalse(TEXT("Remastered replaces the native basin visual"), BasinSource->IsVisible());
		if (!Owner->Additions.IsEmpty())
		{
			UStaticMeshComponent* Detail = Owner->Additions[0];
			const int32 WaterSlot = Detail->GetMaterialIndex(TEXT("GH_water"));
			TestTrue(TEXT("Authored basin has its water slot"), WaterSlot != INDEX_NONE);
			UMaterialInterface* AuthoredWater = LoadObject<UMaterialInterface>(nullptr,
				TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/TerraceInterior/M_water.M_water"));
			TestNotNull(TEXT("Saved shallow-water material"), AuthoredWater);
			TestTrue(TEXT("Authored basin uses its saved water"), Detail->GetMaterial(WaterSlot) == AuthoredWater);
			TestTrue(TEXT("Native water binding stays untouched"), BasinSource->GetMaterial(0) == Water);
		}
		Owner->Present(false);
		TestTrue(TEXT("Classic restores the native basin visual"), BasinSource->IsVisible());
		TestTrue(TEXT("Native basin mesh is retained"), BasinSource->GetStaticMesh() == NativeBasin);
		TestEqual(TEXT("Native basin collision is retained"), BasinSource->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	}
	else { AddError(TEXT("Matching basin did not bind")); }
	AActor* StairActor = World->SpawnActor<AActor>();
	UStaticMeshComponent* StairSource = NewObject<UStaticMeshComponent>(StairActor);
	StairActor->SetRootComponent(StairSource);
	StairSource->SetStaticMesh(Native);
	StairSource->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	StairSource->RegisterComponent();
	StairSource->SetWorldTransform(Pose);
	AcGharundimTerraceInterior::AttachProp(*StairSource, 0x03AD0002, 0x02000332, Surfaces);
	if (UAcHoltburgPresentationComponent* Owner = StairActor->FindComponentByClass<UAcHoltburgPresentationComponent>())
	{
		TestEqual(TEXT("One fitted stair visual"), Owner->Additions.Num(), 1);
		Owner->Present(true);
		TestTrue(TEXT("Native stair transform untouched"), StairSource->GetComponentTransform().Equals(Pose));
		TestEqual(TEXT("Native stair collision retained"), StairSource->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		if (!Owner->Additions.IsEmpty())
		{
			TestTrue(TEXT("Fitted stair follows its rotated parent"), Owner->Additions[0]->GetComponentLocation().Equals(
				Pose.TransformPosition(FVector(0, 9.5, 0))));
		}
		Owner->Present(false);
		TestTrue(TEXT("Classic restores native stair visual"), StairSource->IsVisible());
	}
	else { AddError(TEXT("Matching lower stair did not bind")); }
	World->DestroyWorld(false);
	return true;
}
#endif
