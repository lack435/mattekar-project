#include "AcCastleFortifications.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCameraBodyTestHelpers.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCastleFortificationsTest, "Mattekar.Rendering.CastleFortifications",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static double CastleSurfaceArea(const FStaticMeshLODResources& Level, int32 MaterialIndex)
{
	double Area = 0.;
	for (const FStaticMeshSection& Section : Level.Sections)
	{
		if (Section.MaterialIndex != MaterialIndex) { continue; }
		for (uint32 Triangle = 0; Triangle < Section.NumTriangles; ++Triangle)
		{
			const uint32 Start = Section.FirstIndex + Triangle * 3;
			const FVector3f First = Level.VertexBuffers.PositionVertexBuffer.VertexPosition(Level.IndexBuffer.GetIndex(Start));
			const FVector3f Second = Level.VertexBuffers.PositionVertexBuffer.VertexPosition(Level.IndexBuffer.GetIndex(Start + 1));
			const FVector3f Third = Level.VertexBuffers.PositionVertexBuffer.VertexPosition(Level.IndexBuffer.GetIndex(Start + 2));
			Area += FVector3f::CrossProduct(Second - First, Third - First).Size() * .5;
		}
	}
	return Area;
}

bool FAcCastleFortificationsTest::RunTest(const FString&)
{
	using AcTownDecorationAssets::ESet;
	TestTrue(TEXT("Remote castle wall prepares small bundle"),
		AcTownDecorationAssets::RequiredSets(0xC6A9, 0x01002CDE).Contains(ESet::CastleWall));
	TestFalse(TEXT("Walls do not load tower interiors"),
		AcTownDecorationAssets::RequiredSets(0xC6A9, 0x01002CDE).Contains(ESet::CastleTower));
	TestTrue(TEXT("Room prepares complete tower"),
		AcTownDecorationAssets::RequiredSets(0xB470, 0x054F0000).Contains(ESet::CastleTower));
	TestTrue(TEXT("Interior static prepares shared ramp bundle"),
		AcTownDecorationAssets::RequiredSets(0x0B70, 0x01002D1C).Contains(ESet::CastleRamps));
	TestFalse(TEXT("Variant ramp does not prepare original tower"),
		AcTownDecorationAssets::RequiredSets(0x2D5B, 0x01002D1E).Contains(ESet::CastleTower));
	const TArray<FSoftObjectPath> RampPaths = AcCastleFortifications::AssetPaths(ESet::CastleRamps);
	TestEqual(TEXT("Ramp bundle contains only ramps and torches"), RampPaths.Num(),
		2 + AcTownDecorationAssets::Paths(ESet::WallTorch).Num());
	TestFalse(TEXT("Ramp bundle excludes original room"), RampPaths.Contains(AcTownDecorationAssets::ObjectPath(
		FString(AcCastleFortifications::AssetRoot) + TEXT("SM_054F0000"))));
	TestTrue(TEXT("Remote variant prepares its room bundle"),
		AcTownDecorationAssets::RequiredSets(0x2D5B, 0x01002EEC).Contains(ESet::CastleFourDoorTower));
	TestTrue(TEXT("Independent fixture prepares only its own asset"),
		AcTownDecorationAssets::RequiredSets(0x6757, 0x0200088D).Contains(ESet::CastlePlatform));
	TestEqual(TEXT("Platform does not load the castle"), AcCastleFortifications::AssetPaths(ESet::CastlePlatform).Num(), 1);
	TestFalse(TEXT("Upright contained model is not the horizontal setup"), AcCastleFortifications::IsSupported(0x010000DE));
	TestFalse(TEXT("Native degrade identity is not an independent replacement"), AcCastleFortifications::IsSupported(0x01002EFC));
	TArray<FSoftObjectPath> Paths;
	for (ESet Set : {ESet::CastleWall, ESet::CastleTower, ESet::CastleReturnWalls, ESet::CastleRaisedWall,
		ESet::CastleGateSurrounds, ESet::CastleDiagonalGate, ESet::CastleTallTower, ESet::CastleFourDoorTower,
		ESet::CastleWestArmTower, ESet::CastleSouthArmTower, ESet::CastlePlatform})
	{
		Paths.Append(AcCastleFortifications::AssetPaths(Set));
	}
	const TSharedPtr<FStreamableHandle> Prepared = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths);
	if (!TestTrue(TEXT("Async load starts"), Prepared.IsValid())) { return false; }
	Prepared->WaitUntilComplete(30.0f);
	for (const TCHAR* Name : {TEXT("01002CDE"), TEXT("01002D1B"), TEXT("054F0000"), TEXT("01002D1C"), TEXT("01002D1E"),
		TEXT("01002D20"), TEXT("01002D21"), TEXT("01002D22"), TEXT("01002D23"), TEXT("01002D24"), TEXT("01002D25"),
		TEXT("05520000"), TEXT("01002EEC"), TEXT("01002EED"), TEXT("01002EEE"), TEXT("01002EEF"),
		TEXT("056F0000"), TEXT("05700000"), TEXT("05710000"), TEXT("0200088D")})
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcCastleFortifications::AssetRoot) + TEXT("SM_") + Name);
		if (!TestNotNull(FString(Name) + TEXT(" saved mesh"), Mesh)) { return false; }
		const FStaticMeshRenderData* Render = Mesh->GetRenderData();
		if (!TestNotNull(TEXT("Render data"), Render) || !TestEqual(TEXT("Four distance levels"), Render->LODResources.Num(), 4)) { return false; }
		TestTrue(TEXT("Near architecture bounded"), Render->LODResources[0].GetNumTriangles() <= 185000);
		TestTrue(TEXT("Distant architecture bounded"), Render->LODResources[3].GetNumTriangles() <= 46000);
		TestTrue(TEXT("Distant architecture saves at least 60 percent"),
			Render->LODResources[0].GetNumTriangles() < 5000 ||
			Render->LODResources[3].GetNumTriangles() < Render->LODResources[0].GetNumTriangles() * .40);
		TestTrue(TEXT("Camera uses complex triangles"), Mesh->GetBodySetup() && Mesh->GetBodySetup()->CollisionTraceFlag == CTF_UseComplexAsSimple);
		TestTrue(TEXT("At most seven shared finishes"), Mesh->GetStaticMaterials().Num() <= 7);
		for (int32 MaterialIndex = 0; MaterialIndex < Mesh->GetStaticMaterials().Num(); ++MaterialIndex)
		{
			const UMaterialInterface* Material = Mesh->GetStaticMaterials()[MaterialIndex].MaterialInterface;
			if (!TestNotNull(TEXT("Saved finish"), Material)) { continue; }
			TestFalse(TEXT("No preview material dependency"), Material->GetPathName().Contains(TEXT("Audition")) ||
				Material->GetPathName().Contains(TEXT("Transient")) || Material->GetPathName().Contains(TEXT("ArtPreview")));
			const double NearArea = CastleSurfaceArea(Render->LODResources[0], MaterialIndex);
			for (int32 Level = 1; Level < 4 && NearArea > 0; ++Level)
			{
				const double Coverage = CastleSurfaceArea(Render->LODResources[Level], MaterialIndex) / NearArea;
				TestTrue(FString::Printf(TEXT("%s LOD%d %s retains surface coverage %.3f"), Name, Level, *Material->GetName(), Coverage), Coverage > .85);
			}
		}
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Test world"), World)) { return false; }
	UStaticMesh* Original = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	const auto Spawn = [&]()
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Original);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetRelativeTransform(FTransform(FRotator(0, 90, 0), FVector(7200, -3800, 2200), FVector(1.2)));
		Source->RegisterComponent();
		return Source;
	};
	UStaticMesh* Room = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcCastleFortifications::AssetRoot) + TEXT("SM_054F0000"));
	UMaterialInterface* Finish = Room->GetStaticMaterials()[0].MaterialInterface;
	Room->GetStaticMaterials()[0].MaterialInterface = nullptr;
	UStaticMeshComponent* Incomplete = Spawn();
	AcCastleFortifications::Attach(*Incomplete, 0x01002D1B);
	TestNull(TEXT("Missing room finish keeps tower native"), Incomplete->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	TestTrue(TEXT("Missing bundle preserves native visibility"), Incomplete->IsVisible());
	Room->GetStaticMaterials()[0].MaterialInterface = Finish;
	UStaticMesh* VariantRoom = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcCastleFortifications::AssetRoot) + TEXT("SM_05700000"));
	UMaterialInterface* VariantFinish = VariantRoom->GetStaticMaterials()[0].MaterialInterface;
	VariantRoom->GetStaticMaterials()[0].MaterialInterface = nullptr;
	UStaticMeshComponent* IncompleteVariant = Spawn();
	AcCastleFortifications::Attach(*IncompleteVariant, 0x01002EED);
	TestTrue(TEXT("Missing variant room preserves its exterior"), IncompleteVariant->IsVisible());
	TestNull(TEXT("Missing variant bundle adds no partial geometry"), IncompleteVariant->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	UStaticMeshComponent* IndependentRamp = Spawn();
	AcCastleFortifications::Attach(*IndependentRamp, 0x01002D1E);
	TestNotNull(TEXT("Shared ramp admits independently of missing variant room"),
		IndependentRamp->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	VariantRoom->GetStaticMaterials()[0].MaterialInterface = VariantFinish;
	for (uint32 Identity : {0x01002CDEu, 0x01002D1Bu, 0x054F0000u, 0x01002D1Cu,
		0x01002D22u, 0x05520000u, 0x01002EEDu, 0x05700000u, 0x01002EEFu, 0x0200088Du})
	{
		UStaticMeshComponent* Source = Spawn();
		AcCastleFortifications::Attach(*Source, Identity);
		AcCastleFortifications::Attach(*Source, Identity);
		UAcHoltburgPresentationComponent* Owner = Source->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Replacement owner"), Owner)) { continue; }
		TestEqual(TEXT("Attachment idempotent"), Owner->Additions.Num(), Identity == 0x01002D1B ? 3 : (Identity == 0x01002D1C ? 9 : 1));
		Owner->UpdateAdditions(true);
		UStaticMeshComponent* Shell = Owner->Additions[0];
		TestTrue(TEXT("Native transform retained"), Shell->GetComponentTransform().Equals(Source->GetComponentTransform()));
		TestEqual(TEXT("Camera query enabled"), Shell->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		TestEqual(TEXT("Player ignores authored geometry"), Shell->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		TestTrue(TEXT("Native collision mesh retained"), Source->GetStaticMesh() == Original);
		Owner->Present(true);
		ExpectCameraBodies(*this, *Source->GetOwner());
		if (Identity == 0x01002D1C)
		{
			TestEqual(TEXT("Two lights per repeating post"), Owner->Torches.Num(), 2);
			TestTrue(TEXT("Lower torch mount"), Owner->Additions[1]->GetRelativeLocation().Equals(FVector(0, 29.5, -405)));
		}
		Owner->UpdateAdditions(false);
		TestFalse(TEXT("Classic hides authored shell"), Shell->IsVisible());
		TestEqual(TEXT("Classic disables authored collision"), Shell->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		Owner->DestroyComponent();
		TestFalse(TEXT("Stream-out retires additions"), Shell->IsRegistered());
		TestTrue(TEXT("Owner destruction restores source"), Source->IsVisible());
	}
	// Both cloth and iron turn about the tower centre, including a rebased world.
	World->OriginLocation = FIntVector(3400000, -2100000, 4000);
	UStaticMeshComponent* WesternTower = Spawn();
	WesternTower->SetWorldTransform(FTransform(FRotator(0, 90, 0), FVector(64400, -51600, 200)));
	AcCastleFortifications::Attach(*WesternTower, 0x01002D1B);
	UAcHoltburgPresentationComponent* Dressing = WesternTower->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (TestNotNull(TEXT("Western tower dressing"), Dressing) && Dressing->Additions.Num() == 3)
	{
		const FTransform Expected(FRotator(0, 90, 0), FVector(0, 1700, 0));
		TestTrue(TEXT("Cloth turns about tower pivot"), Dressing->Additions[1]->GetRelativeTransform().Equals(Expected));
		TestTrue(TEXT("Hardware follows cloth"), Dressing->Additions[2]->GetRelativeTransform().Equals(Expected));
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
