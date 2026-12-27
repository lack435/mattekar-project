#include "AcArcanum.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropComponent.h"
#include "AcAuthoredPropPolicy.h"
#include "AcCameraBodyTestHelpers.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcArcanumTest,
	"Mattekar.Rendering.Arcanum.IdentityPlacementAndLODs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcArcanumTest::RunTest(const FString& Parameters)
{
	using namespace AcAuthoredProp;
	TestTrue(TEXT("Whole stair setup replaces neither a loose tread nor an unrelated staircase"),
		Role(0x02000396) == ERole::LargeStair && Role(0x02000A4A) == ERole::SmallStair &&
		Role(0x01000E2C) == ERole::None && Role(0x01000E2D) == ERole::None);
	TestTrue(TEXT("Bonsai and dais retain their independent identities"),
		Role(0x02000227) == Role(0x01000A22) && Role(0x02000227) == ERole::Bonsai &&
		Role(0x02000275) == Role(0x01000C19) && Role(0x02000275) == ERole::StoneDais);
	TestTrue(TEXT("Plate uses shared table support"), Role(0x020001F0) == Role(0x01000618) && IsTableware(Role(0x020001F0)));
	TestTrue(TEXT("Swamp hearth does not replace its reusable constituent blocks"),
		IsHearth(Role(0x02000344)) && Role(0x01000E52) == ERole::None && Role(0x01000848) == ERole::None);
	TestFalse(TEXT("Neighbouring room family remains unchanged"), AcArcanum::IsRoom(0x04EC001C));
	TestFalse(TEXT("The adjacent tower house keeps its own kit"), AcArcanum::IsRoom(0x04C70000));
	TestTrue(TEXT("Cragstone exterior prepares assets at other world placements"),
		AcTownDecorationAssets::RequiredSets(0x3DC7, 0x0100222F).Contains(AcTownDecorationAssets::ESet::Arcanum));
	for (const FSoftObjectPath& Path : AcArcanum::AssetPaths())
	{
		TestNotNull(*Path.ToString(), Path.TryLoad());
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	for (uint32 Identity : {0x01002383u, 0x0100228Bu, 0x0100222Fu})
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->RegisterComponent();
		const FTransform Transform(FRotator(0, 71, 0), FVector(9200, -5700, 85), FVector(1.2));
		Source->SetWorldTransform(Transform);
		AcArcanum::AttachExterior(*Source, Identity);
		AcArcanum::AttachExterior(*Source, Identity);
		TInlineComponentArray<UStaticMeshComponent*> Components(Actor);
		int32 Parts = 0;
		int32 NearTriangles = 0;
		int32 FarTriangles = 0;
		for (UStaticMeshComponent* Part : Components)
		{
			if (Part == Source) { continue; }
			++Parts;
			TestTrue(TEXT("Identity follows a rotated, scaled placement"), Part->GetComponentTransform().Equals(Transform));
			TestEqual(TEXT("Addition has no gameplay collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
			const FStaticMeshRenderData* Render = Part->GetStaticMesh()->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render)) { continue; }
			TestTrue(TEXT("Saved distance LODs"), Render->LODResources.Num() >= 1 && Render->LODResources.Num() <= 4);
			NearTriangles += Render->LODResources[0].GetNumTriangles();
			FarTriangles += Render->LODResources.Last().GetNumTriangles();
			TestEqual(TEXT("One material draw per part"), Render->LODResources[0].Sections.Num(), 1);
		}
		TestEqual(TEXT("Repeat attachment is idempotent"), Parts, Identity == 0x0100222F ? 3 : 5);
		const int32 Budget = Identity == 0x01002383 ? 280000 : Identity == 0x0100222F ? 45000 : 75000;
		TestTrue(TEXT("Landmark near geometry is bounded"), NearTriangles <= Budget);
		// 0x0100228B's roof is 2,851 separate 3D shingles; below ~12 tris/shingle the reducer inverts
		// top faces (pitch-black roof at 58 m, #9871), so its minimum clean far total is 41,990 / 67,392 (0.623).
		const double MaxFarShare = Identity == 0x0100228B ? 0.63 : Identity == 0x0100222F ? 0.25 : 1.0 / 6.0;
		TestTrue(TEXT("Far geometry meets its reduction budget"), FarTriangles < NearTriangles * MaxFarShare);
		TestEqual(TEXT("Native collision remains authoritative"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		if (UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
		{
			Owner->Present(true);
			ExpectCameraBodies(*this, *Actor);
		}
		else
		{
			AddError(TEXT("Exterior has no presentation owner"));
		}
	}
	UMaterialInterface* Floor = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Arcanum/M_CragstoneFloor.M_CragstoneFloor"));
	for (uint32 Shape : {0x04C60000u, 0x04C60003u, 0x04C60004u})
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
		Source->RegisterComponent();
		const FTransform Transform(FRotator(0, -53, 0), FVector(1700, 900, 4300));
		Source->SetWorldTransform(Transform);
		UMaterialInterface* Original = Source->GetMaterial(0);
		AcArcanum::AttachRoom(*Source, Shape, {{Source->GetMaterialSlotNames()[0], 0}}, {0x0800032A});
		TInlineComponentArray<UStaticMeshComponent*> Parts(Actor);
		TestEqual(TEXT("Only the two main rooms own framing"), Parts.Num(), Shape == 0x04C60004 ? 1 : 2);
		UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (TestNotNull(TEXT("Room presentation owner"), Owner))
		{
			TestEqual(TEXT("One floor surface is selected"), Owner->Materials.Num(), 1);
			if (Owner->Materials.Num() == 1)
			{
				TestEqual(TEXT("Rooms and connector share the continuous floor finish"), Owner->Materials[0].Get(), Floor);
				Source->SetMaterial(0, Owner->Materials[0]);
				Owner->bApplied = true;
			}
			Owner->UpdateAdditions(true);
			ExpectCameraBodies(*this, *Actor);
			Owner->UpdateAdditions(false);
			for (UStaticMeshComponent* Part : Parts)
			{
				if (Part == Source) { continue; }
				TestFalse(TEXT("Hidden room hides its framing"), Part->IsVisible());
				TestTrue(TEXT("Room framing follows the native transform"), Part->GetComponentTransform().Equals(Transform));
			}
			Owner->DestroyComponent();
			TestEqual(TEXT("Restoration returns the native floor"), Source->GetMaterial(0), Original);
		}
	}
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSwampHearthFallbackTest,
	"Mattekar.Rendering.Arcanum.HearthReplacementFallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSwampHearthFallbackTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->RegisterComponent();
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	UAcAuthoredPropComponent::Attach(*Source, 0x02000344);
	UAcAuthoredPropComponent* Overlay = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("Hearth identity attaches"), Overlay)) { World->DestroyWorld(false); return false; }
	TestFalse(TEXT("Pending content retains retail particles"),
		UAcAuthoredPropComponent::HasVisibleReplacement(*Actor, 0x02000344, FVector::ZeroVector));
	Overlay->PrepareAssets();
	FlushAsyncLoading();
	TestTrue(TEXT("Saved hearth assets resolve"), Overlay->PrepareAssets());
	TestTrue(TEXT("Saved coal hearth loads"), Overlay->LoadParts());
	Overlay->bApplied = true;
	for (UStaticMeshComponent* Part : Overlay->Parts)
	{
		Part->SetVisibility(true);
		TestEqual(TEXT("Hearth decoration adds no collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	}
	TestTrue(TEXT("Loaded replacement can suppress the matching program"),
		UAcAuthoredPropComponent::HasVisibleReplacement(*Actor, 0x02000344, FVector::ZeroVector));
	TestFalse(TEXT("Another placement on the same actor remains independent"),
		UAcAuthoredPropComponent::HasVisibleReplacement(*Actor, 0x02000344, FVector(100, 0, 0)));
	TestFalse(TEXT("Another setup's particles remain independent"),
		UAcAuthoredPropComponent::HasVisibleReplacement(*Actor, 0x02000081, FVector::ZeroVector));
	Overlay->Restore();
	TestFalse(TEXT("Classic restoration releases particle suppression"),
		UAcAuthoredPropComponent::HasVisibleReplacement(*Actor, 0x02000344, FVector::ZeroVector));
	TestTrue(TEXT("Native source is restored"), Source->IsVisible());
	TestEqual(TEXT("Native collision is retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	World->DestroyWorld(false);
	return true;
}
#endif
