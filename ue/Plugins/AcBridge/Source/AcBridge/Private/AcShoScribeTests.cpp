#include "AcShoScribe.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AcAuthoredPropPolicy.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoScribeTest,
	"Mattekar.Rendering.ShoScribe.SavedBundleAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoScribeTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Exterior preloads in every town"), AcTownDecorationAssets::RequiredSets(
		0xFFFF, AcShoScribe::ExteriorId).Contains(AcTownDecorationAssets::ESet::ShoScribe));
	TestTrue(TEXT("Room family preloads independently"), AcTownDecorationAssets::RequiredSets(
		0xFFFF, 0x03650006).Contains(AcTownDecorationAssets::ESet::ShoScribeInterior));
	TestFalse(TEXT("Adjacent room stays native"), AcShoScribe::IsRoom(0x0365000B));
	for (const uint32 Identity : {0x02000300u, 0x02000301u})
	{
		TestTrue(TEXT("Independent stair has authored routing"), AcAuthoredProp::Role(Identity) != AcAuthoredProp::ERole::None);
	}
	TArray<FSoftObjectPath> Paths = AcShoScribe::AssetPaths();
	Paths.Append(AcShoScribe::InteriorAssetPaths());
	for (const TCHAR* Identity : {TEXT("02000300"), TEXT("02000301")})
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AcShoScribe::AssetRoot) + TEXT("SM_fixture_") + Identity));
	}
	for (const FSoftObjectPath& Path : Paths)
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset))
		{
			return false;
		}
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render) || !TestTrue(TEXT("Three or four authored LODs, a room two or more (#5005)"), Render->LODResources.Num() >= (Mesh->GetName().StartsWith(TEXT("SM_room_")) ? 2 : 3) && Render->LODResources.Num() <= 4))
			{
				return false;
			}
			TestTrue(TEXT("Far LOD is no larger than near"), Render->LODResources.Last().GetNumTriangles() <= Render->LODResources[0].GetNumTriangles());
			for (const FStaticMaterial& Slot : Mesh->GetStaticMaterials())
			{
				TestTrue(TEXT("All materials saved"), Slot.MaterialInterface && Slot.MaterialInterface->GetPathName().StartsWith(TEXT("/Game/Mattekar/")));
			}
			for (const FStaticMeshLODResources& Level : Render->LODResources)
			{
				const FStaticMeshVertexBuffer& Frames = Level.VertexBuffers.StaticMeshVertexBuffer;
				int32 InvalidFrames = 0;
				for (uint32 Index = 0; Index < Frames.GetNumVertices(); ++Index)
				{
					const FVector3f Tangent = Frames.VertexTangentX(Index);
					const FVector3f Normal = Frames.VertexTangentZ(Index);
					if (Tangent.ContainsNaN() || Normal.ContainsNaN() || Tangent.SizeSquared() < .5f || Normal.SizeSquared() < .5f)
					{
						++InvalidFrames;
					}
				}
				TestEqual(TEXT("Valid imported tangent frames"), InvalidFrames, 0);
			}
		}
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UMaterialInterface* Original = Native->GetMaterial(0);
	for (const uint32 Shape : {AcShoScribe::ExteriorId, 0x03650006u})
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->AddInstanceComponent(Source);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->RegisterComponent();
		const FTransform Pose(FRotator(0, 37, 0), FVector(7100, -6500, 1500), FVector(1.2));
		Source->SetWorldTransform(Pose);
		const FString Name = Shape == AcShoScribe::ExteriorId ? TEXT("SM_exterior") : TEXT("SM_room_03650006");
		UStaticMesh* Saved = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcShoScribe::AssetRoot) + Name);
		UMaterialInterface* Finish = Saved->GetMaterial(0);
		SetSavedMeshSlot(*Saved, 0, nullptr);
		if (Shape == AcShoScribe::ExteriorId) { AcShoScribe::AttachExterior(*Source, Shape); }
		else { AcShoScribe::AttachRoom(*Source, Shape); }
		TestNull(TEXT("Incomplete mesh keeps native presentation"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
		SetSavedMeshSlot(*Saved, 0, Finish);
		for (int32 Attempt = 0; Attempt < 2; ++Attempt)
		{
			if (Shape == AcShoScribe::ExteriorId) { AcShoScribe::AttachExterior(*Source, Shape); }
			else { AcShoScribe::AttachRoom(*Source, Shape); }
		}
		if (UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
		{
			TestEqual(TEXT("Repeated attachment adds one mesh"), Owner->Additions.Num(), 1);
			Owner->Present(true);
			TestTrue(TEXT("Native transform retained"), Owner->Additions[0]->GetComponentTransform().Equals(Pose));
			TestTrue(TEXT("Native paint suppressed"), Source->GetMaterial(0) != Original);
			TestEqual(TEXT("Authored mesh ignores pawn collision"), Owner->Additions[0]->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
			Owner->Present(false);
			TestTrue(TEXT("Classic restores native paint"), Source->GetMaterial(0) == Original);
			TestFalse(TEXT("Classic hides authored geometry"), Owner->Additions[0]->IsVisible());
			TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
			TestTrue(TEXT("Native mesh retained"), Source->GetStaticMesh() == Native);
		}
		else { AddError(TEXT("Saved scribe attachment was not created")); }
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
