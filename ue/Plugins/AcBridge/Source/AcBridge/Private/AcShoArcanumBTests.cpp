#include "AcShoArcanumB.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AcCameraBodyTestHelpers.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"
#include "AcSavedMeshSlotTestHelpers.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoArcanumBTest, "Mattekar.Rendering.ShoArcanumB.SavedBundleAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoArcanumBTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Exterior loads in every town"), AcTownDecorationAssets::RequiredSets(0xFFFF,
		AcShoArcanumB::ExteriorId).Contains(AcTownDecorationAssets::ESet::ShoArcanumB));
	TestFalse(TEXT("Adjacent exterior stays native"), AcTownDecorationAssets::RequiredSets(0xFFFF,
		AcShoArcanumB::ExteriorId + 1).Contains(AcTownDecorationAssets::ESet::ShoArcanumB));
	TestFalse(TEXT("Shape below room range stays native"), AcShoArcanumB::IsRoom(0x04C4FFFF));
	TestFalse(TEXT("Shape above room range stays native"), AcShoArcanumB::IsRoom(0x04C50007));
	TArray<FSoftObjectPath> Paths = AcShoArcanumB::AssetPaths();
	Paths.Append(AcShoArcanumB::InteriorAssetPaths());
	int32 NearTriangles = 0;
	int32 FarTriangles = 0;
	for (const FSoftObjectPath& Path : Paths)
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset)) { return false; }
		if (const UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render) ||
				!TestTrue(TEXT("Three or four saved LODs, a room two or more (#5005)"), Render->LODResources.Num() >= (Mesh->GetName().StartsWith(TEXT("SM_room_")) ? 2 : 3) && Render->LODResources.Num() <= 4)) { return false; }
			NearTriangles += Render->LODResources[0].GetNumTriangles();
			FarTriangles += Render->LODResources.Last().GetNumTriangles();
			int32 Previous = Render->LODResources[0].GetNumTriangles();
			// #5005: a baked far proxy is the last level, one section drawn by its SHO_Distant_ slot.
			const FStaticMeshLODResources& LastLevel = Render->LODResources.Last();
			const bool bFarProxy = LastLevel.Sections.Num() == 1 &&
				Mesh->GetStaticMaterials().IsValidIndex(LastLevel.Sections[0].MaterialIndex) &&
				Mesh->GetStaticMaterials()[LastLevel.Sections[0].MaterialIndex].MaterialSlotName.ToString().StartsWith(TEXT("SHO_Distant_"));
			for (const FStaticMeshLODResources& Level : Render->LODResources)
			{
				TestTrue(TEXT("LOD cost never increases"), Level.GetNumTriangles() <= Previous);
				Previous = Level.GetNumTriangles();
				if (!(bFarProxy && &Level == &LastLevel))
				{
					TestEqual(TEXT("Material sections remain stable"), Level.Sections.Num(), Render->LODResources[0].Sections.Num());
				}
				int32 InvalidFrames = 0;
				const FStaticMeshVertexBuffer& Frames = Level.VertexBuffers.StaticMeshVertexBuffer;
				for (uint32 Index = 0; Index < Frames.GetNumVertices(); ++Index)
				{
					const FVector3f Tangent = Frames.VertexTangentX(Index);
					const FVector3f Normal = Frames.VertexTangentZ(Index);
					if (Tangent.ContainsNaN() || Normal.ContainsNaN() || Tangent.SizeSquared() < .5f || Normal.SizeSquared() < .5f)
					{
						++InvalidFrames;
					}
				}
				TestEqual(TEXT("Imported tangent frames remain valid"), InvalidFrames, 0);
			}
		}
	}
	TestTrue(TEXT("Complete building near LOD stays below 200k triangles"), NearTriangles < 200000);
	TestTrue(TEXT("Complete building far LOD costs less than two fifths"), FarTriangles * 5 < NearTriangles * 2);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMesh* Native = DuplicateObject<UStaticMesh>(Cube, GetTransientPackage());
	UMaterialInterface* Original = Cube->GetMaterial(0);
	const TArray<uint32> Surfaces{0x080001A5, 0x080008E0, 0x08000372, 0x08000723};
	TMap<FName, int32> Slots;
	Native->GetStaticMaterials().Reset();
	for (int32 Index = 0; Index < Surfaces.Num(); ++Index)
	{
		const FName Slot(*FString::Printf(TEXT("surface_0x%08X"), Surfaces[Index]));
		Native->GetStaticMaterials().Emplace(Original, Slot);
		Slots.Add(Slot, Index);
	}
	TArray<uint32> Identities{AcShoArcanumB::ExteriorId};
	for (uint32 Shape = 0x04C50000; Shape <= 0x04C50006; ++Shape) { Identities.Add(Shape); }
	for (uint32 Identity : Identities)
	{
		const bool bExterior = Identity == AcShoArcanumB::ExteriorId;
		if (!bExterior)
		{
			TestTrue(TEXT("Every room loads independently"), AcTownDecorationAssets::RequiredSets(0xFFFF,
				Identity).Contains(AcTownDecorationAssets::ESet::ShoArcanumBInterior));
		}
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->AddInstanceComponent(Source);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->RegisterComponent();
		const FTransform Frame(FRotator(0, 37, 0), FVector(7100, -6500, 1500), FVector(1.2));
		FTransform Nudged = Frame;
		if (!bExterior)
		{
			Nudged.AddToTranslation(FVector(.31, -.17, .09));
			Nudged.SetScale3D(FVector(1.1997));
		}
		Source->SetWorldTransform(Nudged);
		const FString Name = bExterior ? TEXT("SM_roof_shop") : FString::Printf(TEXT("SM_room_%08X"), Identity);
		UStaticMesh* Saved = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcShoArcanumB::AssetRoot) + Name);
		UMaterialInterface* Finish = Saved->GetMaterial(0);
		const auto Attach = [&]()
		{
			AcShoArcanumB::AttachExterior(*Source, Identity);
			AcShoArcanumB::AttachRoom(*Source, Identity, Slots, Surfaces, Frame);
		};
		SetSavedMeshSlot(*Saved, 0, nullptr);
		Attach();
		TestNull(TEXT("Incomplete bundle keeps native presentation"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
		SetSavedMeshSlot(*Saved, 0, Finish);
		Attach();
		Attach();
		UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Saved attachment created"), Owner)) { return false; }
		TestEqual(TEXT("Duplicate bind adds once"), Owner->Additions.Num(), bExterior ? 3 : 1);
		Owner->Present(true);
		for (const UStaticMeshComponent* Addition : Owner->Additions)
		{
			TestTrue(TEXT("Authored joins share the unshrunk frame"), Addition->GetComponentTransform().Equals(Frame));
			TestEqual(TEXT("Authored detail ignores gameplay pawn"), Addition->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		}
		TestTrue(TEXT("Glass takes the saved window finish"), Source->GetMaterial(1)->GetPathName().Contains(TEXT("Sho/ArcanumB/M_glass")));
		TestTrue(TEXT("Superseded exterior paint is hidden"), !bExterior || Source->GetMaterial(0)->GetPathName().Contains(TEXT("M_hidden")));
		if (Identity == 0x04C50005)
		{
			TestTrue(TEXT("Basement masonry remains visible"), Source->GetMaterial(0)->GetPathName().Contains(TEXT("M_BasementWall")));
			TestTrue(TEXT("Basement floor remains visible"), Source->GetMaterial(2)->GetPathName().Contains(TEXT("M_StoneFloor")));
		}
		else { TestTrue(TEXT("Superseded native paint is hidden"), Source->GetMaterial(2)->GetPathName().Contains(TEXT("M_hidden"))); }
		ExpectCameraBodies(*this, *Actor, Source);
		Owner->Present(false);
		for (int32 Index = 0; Index < Surfaces.Num(); ++Index)
		{
			TestTrue(TEXT("Classic restores every original surface"), Source->GetMaterial(Index) == Original);
		}
		TestFalse(TEXT("Classic hides authored additions"), Owner->Additions[0]->IsVisible());
		TestTrue(TEXT("Native mesh retained"), Source->GetStaticMesh() == Native);
		TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	}
	return !HasAnyErrors();
}
#endif
