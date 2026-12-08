#include "AcCragstoneStructures.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshResources.h"
#include "AcSavedMeshSlotTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSteppedFortressTest, "Mattekar.Cragstone.SteppedFortress",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSteppedFortressTest::RunTest(const FString& Parameters)
{
	using AcCragstoneStructures::EFamily;
	TestEqual(TEXT("Unreviewed small cell retains native presentation"), AcCragstoneStructures::FamilyFor(0x05BA0000), EFamily::None);
	TestTrue(TEXT("Outer approaches receive weather"), AcCragstoneStructures::HasWeather(0x010034D9));
	TestFalse(TEXT("Rooms stay dry"), AcCragstoneStructures::HasWeather(0x05B50001));
	TestTrue(TEXT("Reused placements preload by identity"), AcTownDecorationAssets::RequiredSets(0x1234, 0x010034CA)
		.Contains(AcTownDecorationAssets::ESet::SteppedSanctuaryFortress));
	int32 MeshCount = 0;
	int32 NearTriangles = 0;
	int32 FarTriangles = 0;
	for (const FSoftObjectPath& Path : AcCragstoneStructures::AssetPaths(EFamily::SteppedFortress))
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset)) { return false; }
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			++MeshCount;
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render) ||
				!TestEqual(TEXT("Four authored levels"), Render->LODResources.Num(), 4)) { return false; }
			NearTriangles += Render->LODResources[0].GetNumTriangles();
			FarTriangles += Render->LODResources[3].GetNumTriangles();
			for (int32 Level = 0; Level < 4; ++Level)
			{
				TestEqual(TEXT("One finish section"), Render->LODResources[Level].Sections.Num(), 1);
				if (Level > 0)
				{
					TestTrue(TEXT("Automatic levels have descending thresholds"), Render->ScreenSize[Level].Default < Render->ScreenSize[Level-1].Default);
				}
			}
			TestEqual(TEXT("Camera body uses the far authored level"), Mesh->LODForCollision, 3);
		}
	}
	TestEqual(TEXT("Saved meshes replace transient batches"), MeshCount, 33);
	TestTrue(TEXT("Far geometry removes over ninety percent"), FarTriangles > 0 && FarTriangles < NearTriangles/10);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Native stand-in"), Cube)) { return false; }
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated room world"), World)) { return false; }
	GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	UMaterialInterface* Original = Cube->GetMaterial(0);
	UStaticMesh* Native = DuplicateObject<UStaticMesh>(Cube, World);
	Native->GetStaticMaterials().Reset();
	// Component order deliberately differs from representative palette order.
	for (uint32 Surface : {0x08000671u, 0x080001F7u, 0x08000230u, 0x080006FBu})
	{
		Native->GetStaticMaterials().Add(FStaticMaterial(Original, FName(*FString::Printf(TEXT("surface_0x%08X"), Surface))));
	}
	AActor* Owner = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Owner);
	Owner->SetRootComponent(Source);
	Source->SetMobility(EComponentMobility::Movable);
	Source->SetStaticMesh(Native);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
	Source->RegisterComponent();
	Owner->SetActorTransform(FTransform(FRotator(0, 137, 0), FVector(3000000, -2300000, 2600)));
	TArray<uint32> Palette = {0x080006FB, 0x08000230, 0x080001F7, 0x08000671, 0x080006FD, 0x08000034, 0x08000232};
	Palette[0] = 0x08000233;
	TestTrue(TEXT("Different actual palette keeps native presentation"), AcCragstoneStructures::Attach(*Source, 0x05B50000, &Palette).IsEmpty());
	TestFalse(TEXT("Rejected source remains unclaimed"), Source->ComponentHasTag(TEXT("CragstoneAuthoredBound")));
	Palette[0] = 0x080006FB;
	const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, 0x05B50000, &Palette);
	TestEqual(TEXT("Owning room receives masonry and coffers"), Pieces.Num(), 2);
	UAcHoltburgPresentationComponent* Presentation = Owner->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("Presentation owner"), Presentation)) { return false; }
	Presentation->Present(true);
	TestTrue(TEXT("Palette role selects ceiling despite shuffled slots"), Source->GetMaterial(0)->GetName().Contains(TEXT("Interior2")));
	TestTrue(TEXT("Wall role remains masonry"), Source->GetMaterial(3)->GetName().Contains(TEXT("Interior0")));
	TestTrue(TEXT("Native backing and pawn collision remain"), Source->IsVisible() && Source->GetStaticMesh() == Native &&
		Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
	for (const UStaticMeshComponent* Piece : Pieces)
	{
		TestTrue(TEXT("Shared geometry follows its owner frame"), Piece->GetComponentTransform().Equals(Source->GetComponentTransform()));
		TestEqual(TEXT("Detail cannot block the pawn"), Piece->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		TestEqual(TEXT("LOD remains automatic"), Piece->ForcedLodModel, 0);
		TestTrue(TEXT("Room relief leaves Lumen to its shell"), !Piece->bAffectDynamicIndirectLighting &&
			!Piece->bAffectDistanceFieldLighting && Piece->CastShadow);
	}
	TestTrue(TEXT("Native shell remains the GI proxy"), Source->bAffectDynamicIndirectLighting && Source->bAffectDistanceFieldLighting);
	AActor* ExteriorOwner = World->SpawnActor<AActor>();
	UStaticMeshComponent* Exterior = NewObject<UStaticMeshComponent>(ExteriorOwner);
	ExteriorOwner->SetRootComponent(Exterior);
	Exterior->SetStaticMesh(Native);
	Exterior->RegisterComponent();
	const TArray<UStaticMeshComponent*> Shell = AcCragstoneStructures::Attach(*Exterior, 0x010034C6, nullptr);
	TestFalse(TEXT("Exterior receives its pieces"), Shell.IsEmpty());
	for (const UStaticMeshComponent* Piece : Shell)
	{
		TestTrue(TEXT("Exterior dressing leaves Lumen to its shell"), !Piece->bAffectDynamicIndirectLighting &&
			!Piece->bAffectDistanceFieldLighting && Piece->CastShadow);
	}
	TestTrue(TEXT("Exterior shell remains the GI proxy"), Exterior->bAffectDynamicIndirectLighting && Exterior->bAffectDistanceFieldLighting);
	TestTrue(TEXT("Attachment is idempotent"), AcCragstoneStructures::Attach(*Source, 0x05B50000, &Palette).IsEmpty());
	Presentation->Present(false);
	for (int32 Index = 0; Index < Source->GetNumMaterials(); ++Index)
	{
		TestTrue(TEXT("Classic restores the original material references"), Source->GetMaterial(Index) == Original);
	}
	for (const UStaticMeshComponent* Piece : Pieces)
	{
		TestFalse(TEXT("Classic hides additions"), Piece->IsVisible());
	}
	// A missing exterior finish must also prevent partial room admission.
	UStaticMesh* Incomplete = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/SteppedFortress/SM_crown.SM_crown"));
	if (!TestNotNull(TEXT("Bundle dependency"), Incomplete)) { return false; }
	UMaterialInterface* CrownFinish = Incomplete->GetMaterial(0);
	SetSavedMeshSlot(*Incomplete, 0, nullptr);
	ON_SCOPE_EXIT { SetSavedMeshSlot(*Incomplete, 0, CrownFinish); };
	UStaticMeshComponent* Rejected = NewObject<UStaticMeshComponent>(Owner);
	Rejected->SetStaticMesh(Native);
	Rejected->RegisterComponent();
	TestTrue(TEXT("Incomplete family leaves the room native"), AcCragstoneStructures::Attach(*Rejected, 0x05B50000, &Palette).IsEmpty());
	TestTrue(TEXT("Rejected backing is unchanged"), Rejected->GetMaterial(0) == Original &&
		!Rejected->ComponentHasTag(TEXT("CragstoneAuthoredBound")));
	return true;
}
#endif
