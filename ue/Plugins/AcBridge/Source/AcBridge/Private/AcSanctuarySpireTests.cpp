#include "AcCragstoneStructures.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcSanctuaryDungeon.h"
#include "AcEnvCellPatch.h"
#include "AcWorldStreamerTypes.h"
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

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSanctuarySpireTest, "Mattekar.Cragstone.SanctuarySpire",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSanctuarySpireTest::RunTest(const FString& Parameters)
{
	using AcCragstoneStructures::EFamily;
	TestEqual(TEXT("Adjacent cell excluded"), AcCragstoneStructures::FamilyFor(0x03D30004), EFamily::None);
	TestTrue(TEXT("Exterior has weather"), AcCragstoneStructures::HasWeather(0x01000F49));
	TestFalse(TEXT("Interior stays dry"), AcCragstoneStructures::HasWeather(0x03D30000));
	int32 Totals[4] = {0, 0, 0, 0};
	for (const FSoftObjectPath& Path : AcCragstoneStructures::AssetPaths(EFamily::Spire))
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset)) { return false; }
		if (const UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render) ||
				!TestEqual(TEXT("Four saved LODs"), Render->LODResources.Num(), 4)) { return false; }
			for (int32 Level = 0; Level < 4; ++Level)
			{
				Totals[Level] += Render->LODResources[Level].GetNumTriangles();
				TestEqual(TEXT("One opaque section"), Render->LODResources[Level].Sections.Num(), 1);
			}
		}
	}
	TestTrue(TEXT("Close detail budget"), Totals[0] > 0 && Totals[0] < 105000);
	TestTrue(TEXT("Far LOD removes over ninety percent"), Totals[3] > 0 && Totals[3] < Totals[0] / 10);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Native stand-in"), Cube)) { return false; }
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated spire world"), World)) { return false; }
	GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	UMaterialInterface* Original = Cube->GetMaterial(0);
	const TArray<uint32> GalleryPalette = {0x080004D9, 0x080006C8, 0x080004DA};
	const TArray<uint32> PassagePalette = {0x080004D9, 0, 0x080004DA, 0, 0x08000232};
	const TArray<uint32> CrownPalette = {0, 0, 0x080004DA};
	FAcEnvCell GalleryCell;
	GalleryCell.ShapeKey = 0x03D30000;
	GalleryCell.Surfaces = GalleryPalette;
	FAcEnvCellPatch CeilingPatch;
	CeilingPatch.Slot = 2;
	CeilingPatch.Normal = -FVector::UpVector;
	FAcEnvCellPatch WallPatch;
	WallPatch.Slot = 0;
	WallPatch.Normal = FVector(1,0,0);
	GalleryCell.Patches = {CeilingPatch,WallPatch};
	TestEqual(TEXT("Saved spire retains only the shared ceiling slot"), AcSanctuaryDungeon::StyledSlots(GalleryCell), 4u);
	TestFalse(TEXT("Shared ceiling does not acquire the solid spire floor"), AcSanctuaryDungeon::HasFloor(GalleryCell));
	GalleryCell.Surfaces[1] = 0x08000001;
	TestEqual(TEXT("Other actual palettes retain their existing shared roles"), AcSanctuaryDungeon::StyledSlots(GalleryCell), 5u);
	for (uint32 Identity : {0x01000F49u, 0x03D30000u, 0x03D30001u, 0x03D30002u, 0x03D30003u})
	{
		TestTrue(TEXT("Async set admitted at every placement"), AcTownDecorationAssets::RequiredSets(0x1234, Identity)
			.Contains(AcTownDecorationAssets::ESet::SanctuarySpire));
		UStaticMesh* Native = DuplicateObject<UStaticMesh>(Cube, World);
		TArray<uint32> Slots;
		if (Identity == 0x01000F49) { Slots = {0x08000427,0x080001F7,0x08000230,0x080006DE,0x08000232}; }
		else if (Identity == 0x03D30003) { Slots = {0x080004DA}; }
		else if (Identity == 0x03D30000) { Slots = {0x080004DA,0x080006C8,0x080004D9}; }
		else { Slots = {0x08000232,0x080004DA,0x080004D9}; }
		Native->GetStaticMaterials().Reset();
		for (uint32 Surface : Slots)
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
		const TArray<uint32>* Palette = Identity == 0x01000F49 ? nullptr : Identity == 0x03D30000 ?
			&GalleryPalette : Identity == 0x03D30003 ? &CrownPalette : &PassagePalette;
		if (Identity == 0x03D30000)
		{
			TArray<uint32> OtherFinish = GalleryPalette;
			OtherFinish[1] = 0x08000001;
			TestTrue(TEXT("Different actual room finish retains native presentation"),
				AcCragstoneStructures::Attach(*Source, Identity, &OtherFinish).IsEmpty());
			TestNull(TEXT("Rejected palette creates no owner"), Owner->FindComponentByClass<UAcHoltburgPresentationComponent>());
		}
		const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, Identity, Palette);
		const int32 Expected = Identity == 0x01000F49 || Identity == 0x03D30000 ? 2 : 1;
		TestEqual(TEXT("Only the owning cell receives its detail"), Pieces.Num(), Expected);
		UAcHoltburgPresentationComponent* Presentation = Owner->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Normal presentation owner"), Presentation)) { return false; }
		Presentation->Present(true);
		TestTrue(TEXT("Native mesh and collision preserved"), Source->GetStaticMesh() == Native &&
			Source->GetCollisionEnabled() == ECollisionEnabled::QueryOnly &&
			Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block && Source->IsVisible());
		for (const UStaticMeshComponent* Piece : Pieces)
		{
			TestTrue(TEXT("Detail follows native pivot with fitted height"),
				Piece->GetRelativeTransform().Equals(FTransform(FVector(0,0,-1260))));
			TestTrue(TEXT("Remastered piece visible"), Piece->IsVisible());
			TestEqual(TEXT("Detail cannot block pawn"), Piece->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
			TestEqual(TEXT("Automatic LODs"), Piece->ForcedLodModel, 0);
		}
		if (Identity != 0x01000F49 && Identity != 0x03D30003)
		{
			const int32 CeilingSlot = Source->GetMaterialIndex(TEXT("surface_0x080004DA"));
			TestTrue(TEXT("Shared ceiling slot remains with its existing owner"), Source->GetMaterial(CeilingSlot) == Original);
		}
		TestTrue(TEXT("Repeat attachment is idempotent"), AcCragstoneStructures::Attach(*Source, Identity, Palette).IsEmpty());
		Presentation->Present(false);
		for (int32 Slot = 0; Slot < Source->GetNumMaterials(); ++Slot)
		{
			TestTrue(TEXT("Classic restores every original finish"), Source->GetMaterial(Slot) == Original);
		}
		for (const UStaticMeshComponent* Piece : Pieces) { TestFalse(TEXT("Classic hides authored detail"), Piece->IsVisible()); }
	}
	return true;
}

#endif
