#include "AcAuthoredPropPolicy.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHelpMarkerTest,
	"Mattekar.Rendering.AuthoredProps.HelpMarker", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHelpMarkerTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Help setup is routed"), AcAuthoredProp::Role(0x0200062E) == AcAuthoredProp::ERole::HelpMarker);
	// The mirror spawns the marker on its runtime rig (its setup has a parent and extra placements).
	TestTrue(TEXT("Skeletal marker takes the kit"), AcAuthoredProp::HasSkeletalSource(0x0200062E));
	TestFalse(TEXT("The road arrow is not a skeletal fixture"), AcAuthoredProp::HasSkeletalSource(0x02000610));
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
	// Shared decorative ink requires no server-class lookup or text variant.
	UAcAuthoredPropComponent::Attach(*Source, 0x0200062E);
	UAcAuthoredPropComponent* Owner = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (TestNotNull(TEXT("Authored owner"), Owner))
	{
		Owner->PrepareAssets();
		FlushAsyncLoading();
		if (TestTrue(TEXT("Permanent help-marker bundle loads"), Owner->PrepareAssets() && Owner->LoadParts()))
		{
			if (TestEqual(TEXT("One opaque draw section"), Owner->Parts.Num(), 1))
			{
				UStaticMeshComponent* Part = Owner->Parts[0];
				UStaticMesh* Mesh = Part->GetStaticMesh();
				TestTrue(TEXT("Native placement retained"), Part->GetComponentTransform().Equals(Source->GetComponentTransform()));
				TestEqual(TEXT("No added gameplay collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
				TestTrue(TEXT("Permanent public mesh"), Mesh->GetPathName().StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/HelpMarker/")));
				TestTrue(TEXT("Two to four shipping LODs (#9871)"), Mesh->GetNumLODs() >= 2 && Mesh->GetNumLODs() <= 4);
				if (const FStaticMeshRenderData* Data = Mesh->GetRenderData())
				{
					const int32 Budgets[] = {18000, 6500, 2000, 600};
					TestTrue(TEXT("Coarsest LOD removes over seventy-five percent"),
						Data->LODResources.Last().GetNumTriangles() * 4 < Data->LODResources[0].GetNumTriangles());
					for (int32 Level = 0; Level < Data->LODResources.Num() && Level < 4; ++Level)
					{
						const FStaticMeshLODResources& Lod = Data->LODResources[Level];
						TestTrue(TEXT("Reasonable triangle count"), Lod.GetNumTriangles() > 0 && Lod.GetNumTriangles() <= Budgets[Level]);
						TestEqual(TEXT("One material section per LOD"), Lod.Sections.Num(), 1);
						// The R02 paper layer reads UV1 and the front-paper receiver alpha at every distance:
						// some vertices receive the page, the rest are stone, and the page's UV1 stays on it (edge
						// triangles reach about 5% past it, where the clamped mask has already faded to stone).
						const FStaticMeshVertexBuffer& Uvs = Lod.VertexBuffers.StaticMeshVertexBuffer;
						const FColorVertexBuffer& Colors = Lod.VertexBuffers.ColorVertexBuffer;
						TestEqual(TEXT("Every LOD keeps its paper UVs"), static_cast<int32>(Uvs.GetNumTexCoords()), 2);
						TestEqual(TEXT("Every LOD keeps its paper receiver"), static_cast<int32>(Colors.GetNumVertices()), static_cast<int32>(Lod.GetNumVertices()));
						if (Uvs.GetNumTexCoords() == 2 && Uvs.GetTexCoordData() && Colors.GetNumVertices() == Lod.GetNumVertices() && Colors.GetVertexData())
						{
							int32 PaperVertices = 0;
							bool bPaperUvsOnPage = true;
							for (uint32 Index = 0; Index < Colors.GetNumVertices(); ++Index)
							{
								if (Colors.VertexColor(Index).A < 128) { continue; }
								++PaperVertices;
								const FVector2f Uv = Uvs.GetVertexUV(Index, 1);
								bPaperUvsOnPage &= Uv.X >= -.06f && Uv.X <= 1.06f && Uv.Y >= -.06f && Uv.Y <= 1.06f;
							}
							TestTrue(TEXT("Every LOD has front-paper vertices"), PaperVertices > 0);
							TestTrue(TEXT("Every LOD keeps stone vertices off the paper"), PaperVertices < static_cast<int32>(Colors.GetNumVertices()));
							TestTrue(TEXT("Every LOD maps its paper inside the page"), bPaperUvsOnPage);
						}
						else { AddError(TEXT("Saved help marker has no CPU copy of its paper UVs or receiver")); }
					}
				}
				else { AddError(TEXT("Saved help marker has no render data")); }
				Owner->bApplied = true;
				Source->SetVisibility(false);
				Owner->Restore();
				TestTrue(TEXT("Classic restoration returns native visibility"), Source->IsVisible());
				TestFalse(TEXT("Classic hides authored geometry"), Part->IsVisible());
				TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryAndPhysics);
				TestTrue(TEXT("Native mesh retained"), Source->GetStaticMesh() == Original);
			}
		}
		Owner->DestroyComponent();
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
