#include "AcAuthoredPropPolicy.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstance.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRoadArrowSignTest,
	"Mattekar.Rendering.AuthoredProps.RoadArrowSign", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRoadArrowSignTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Road-arrow setup is routed"), AcAuthoredProp::Role(0x02000610) == AcAuthoredProp::ERole::RoadArrowSign);
	TestTrue(TEXT("Help marker remains separate"), AcAuthoredProp::Role(0x0200062E) != AcAuthoredProp::ERole::RoadArrowSign);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	UStaticMesh* Original = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Source->SetStaticMesh(Original);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	Source->SetWorldTransform(FTransform(FRotator(0, 78, 0), FVector(4000, -18000, 600)));
	Source->RegisterComponent();
	UAcAuthoredPropComponent::Attach(*Source, 0x02000610, true, false, 4409);
	UAcAuthoredPropComponent* Owner = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (TestNotNull(TEXT("Authored owner"), Owner))
	{
		Owner->PrepareAssets();
		FlushAsyncLoading();
		if (TestTrue(TEXT("Holtburg bundle loads"), Owner->PrepareAssets() && Owner->LoadParts()))
		{
			TestEqual(TEXT("One shared mesh"), Owner->Parts.Num(), 1);
			UStaticMeshComponent* Part = Owner->Parts[0];
			UStaticMesh* SharedMesh = Part->GetStaticMesh();
			TestTrue(TEXT("Native placement retained"), Part->GetComponentTransform().Equals(Source->GetComponentTransform()));
			TestTrue(TEXT("Two to four shipping LODs (#9871)"), SharedMesh->GetNumLODs() >= 2 && SharedMesh->GetNumLODs() <= 4);
			if (const FStaticMeshRenderData* Data = SharedMesh->GetRenderData())
			{
				TestTrue(TEXT("Coarsest LOD reduces sign geometry"),
					Data->LODResources.Last().GetNumTriangles() < Data->LODResources[0].GetNumTriangles());
				FVector2f Lod0MinAtlasUv(FLT_MAX, FLT_MAX);
				FVector2f Lod0MaxAtlasUv(-FLT_MAX, -FLT_MAX);
				FVector2f Lod0MinUv(FLT_MAX, FLT_MAX);
				FVector2f Lod0MaxUv(-FLT_MAX, -FLT_MAX);
				for (int32 LodIndex = 0; LodIndex < Data->LODResources.Num(); ++LodIndex)
				{
					const FStaticMeshLODResources& Level = Data->LODResources[LodIndex];
					const FStaticMeshVertexBuffer& Uvs = Level.VertexBuffers.StaticMeshVertexBuffer;
					const FColorVertexBuffer& Colors = Level.VertexBuffers.ColorVertexBuffer;
					TestEqual(TEXT("Every rendered LOD retains atlas and ink UVs"), static_cast<int32>(Uvs.GetNumTexCoords()), 2);
					TestEqual(TEXT("Every rendered LOD retains its ink receiver"), static_cast<int32>(Colors.GetNumVertices()), static_cast<int32>(Level.GetNumVertices()));
					if (Uvs.GetNumTexCoords() == 2 && Uvs.GetTexCoordData() && Colors.GetNumVertices() == Level.GetNumVertices() && Colors.GetVertexData())
					{
						int32 InkVertices = 0;
						bool bFiniteUvs = true;
						FVector2f MinAtlasUv(FLT_MAX, FLT_MAX);
						FVector2f MaxAtlasUv(-FLT_MAX, -FLT_MAX);
						FVector2f MinUv(FLT_MAX, FLT_MAX);
						FVector2f MaxUv(-FLT_MAX, -FLT_MAX);
						for (uint32 Index = 0; Index < Colors.GetNumVertices(); ++Index)
						{
							const FVector2f AtlasUv = Uvs.GetVertexUV(Index, 0);
							bFiniteUvs &= FMath::IsFinite(AtlasUv.X) && FMath::IsFinite(AtlasUv.Y);
							MinAtlasUv = FVector2f::Min(MinAtlasUv, AtlasUv);
							MaxAtlasUv = FVector2f::Max(MaxAtlasUv, AtlasUv);
							if (Colors.VertexColor(Index).A < 128) { continue; }
							++InkVertices;
							const FVector2f Uv = Uvs.GetVertexUV(Index, 1);
							bFiniteUvs &= FMath::IsFinite(Uv.X) && FMath::IsFinite(Uv.Y);
							MinUv = FVector2f::Min(MinUv, Uv);
							MaxUv = FVector2f::Max(MaxUv, Uv);
						}
						TestTrue(TEXT("Every rendered LOD keeps ink-receiving vertices"), InkVertices > 0);
						TestTrue(TEXT("Every rendered LOD keeps bare wood off the ink receiver"), InkVertices < static_cast<int32>(Colors.GetNumVertices()));
						TestTrue(TEXT("Every rendered LOD keeps finite atlas and ink UVs"), bFiniteUvs);
						TestTrue(TEXT("Every rendered LOD keeps non-collapsed atlas UV span"), (MaxAtlasUv.X - MinAtlasUv.X) > 0.25f && (MaxAtlasUv.Y - MinAtlasUv.Y) > 0.25f);
						TestTrue(TEXT("Every rendered LOD keeps non-collapsed ink UV span"), (MaxUv.X - MinUv.X) > 0.25f && (MaxUv.Y - MinUv.Y) > 0.25f);
						if (LodIndex == 0)
						{
							Lod0MinAtlasUv = MinAtlasUv;
							Lod0MaxAtlasUv = MaxAtlasUv;
							Lod0MinUv = MinUv;
							Lod0MaxUv = MaxUv;
						}
						else
						{
							TestTrue(TEXT("Reduced LOD atlas UVs stay within LOD0 atlas bounds"),
								MinAtlasUv.X >= Lod0MinAtlasUv.X - 0.1f && MaxAtlasUv.X <= Lod0MaxAtlasUv.X + 0.1f &&
								MinAtlasUv.Y >= Lod0MinAtlasUv.Y - 0.1f && MaxAtlasUv.Y <= Lod0MaxAtlasUv.Y + 0.1f);
							TestTrue(TEXT("Reduced LOD ink UVs stay within LOD0 ink bounds"),
								MinUv.X >= Lod0MinUv.X - 0.1f && MaxUv.X <= Lod0MaxUv.X + 0.1f &&
								MinUv.Y >= Lod0MinUv.Y - 0.1f && MaxUv.Y <= Lod0MaxUv.Y + 0.1f);
						}
					}
					else { AddError(TEXT("Saved sign has no CPU copy of its ink UVs or receiver")); }
				}
			}
			else { AddError(TEXT("Saved sign has no render data")); }
			TestEqual(TEXT("No added collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
			FLinearColor HoltburgTile = FLinearColor::Black;
			TestTrue(TEXT("Holtburg ink tile"), Part->GetMaterial(0)->GetVectorParameterValue(
				FMaterialParameterInfo(TEXT("DestinationInkTile")), HoltburgTile));
			Owner->bApplied = true;
			Source->SetVisibility(false);
			// The same native actor changes identity: retire the stale lettering and reload.
			UAcAuthoredPropComponent::Attach(*Source, 0x02000610, true, false, 459);
			TestTrue(TEXT("Class change restores native during load"), Source->IsVisible());
			TestTrue(TEXT("Class change clears stale parts"), Owner->Parts.IsEmpty());
			Owner->PrepareAssets();
			FlushAsyncLoading();
			if (TestTrue(TEXT("Arwic bundle loads"), Owner->PrepareAssets() && Owner->LoadParts()))
			{
				FLinearColor ArwicTile = FLinearColor::Black;
				Owner->Parts[0]->GetMaterial(0)->GetVectorParameterValue(FMaterialParameterInfo(TEXT("DestinationInkTile")), ArwicTile);
				TestTrue(TEXT("Different type selects different lettering"), ArwicTile != HoltburgTile);
				TestTrue(TEXT("Type variants share the geometry"), Owner->Parts[0]->GetStaticMesh() == SharedMesh);
			}
			UAcAuthoredPropComponent::Attach(*Source, 0x02000610, true, false, 0);
			TestFalse(TEXT("Missing server identity cannot replace a sign"), Owner->PrepareAssets());
			TestFalse(TEXT("Unknown sign cannot use the previous label"), Owner->LoadParts());
			TestTrue(TEXT("Missing identity leaves native visible"), Source->IsVisible());
			Owner->SignWeenieClassId = 999999;
			TestFalse(TEXT("Custom type without artwork retains native"), Owner->LoadParts());
			TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryAndPhysics);
			TestTrue(TEXT("Native geometry retained"), Source->GetStaticMesh() == Original);
		}
		Owner->DestroyComponent();
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
