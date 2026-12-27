#include "AcSandEntrance.h"
#include "AcSandEntranceKit.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshResources.h"
#include "AcSavedMeshSlotTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSandEntranceScopeTest, "Mattekar.WorldArt.SandEntrance.Scope",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSandEntranceScopeTest::RunTest(const FString&)
{
	TestTrue(TEXT("Accepted exterior"), AcSandEntrance::IsEntrance(0x01002BEF));
	TestFalse(TEXT("Dark exterior stays native"), AcSandEntrance::IsEntrance(0x01004031));
	for (uint32 Identity = 0x05470000; Identity <= 0x05470003; ++Identity)
	{
		TestTrue(TEXT("Immediate entrance stays in scope"), AcSandEntrance::IsEntrance(Identity));
	}
	TestFalse(TEXT("First cave corridor stays native"), AcSandEntrance::IsEntrance(0x012A0000));
	TestFalse(TEXT("First cave does not prepare the sand bundle"),
		AcTownDecorationAssets::RequiredSets(0x1234, 0x012A0000).Contains(AcTownDecorationAssets::ESet::SandEntrance));
	TestFalse(TEXT("Deeper cave stays native"), AcSandEntrance::IsEntrance(0x01250000));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSandEntrancePresentationTest, "Mattekar.WorldArt.SandEntrance.Presentation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSandEntrancePresentationTest::RunTest(const FString&)
{
	for (const FSoftObjectPath& Path : AcSandEntrance::AssetPaths())
	{
		if (!TestNotNull(TEXT("Saved entrance bundle"), Path.TryLoad())) { return false; }
	}
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated entrance world"), World)) { return false; }
	GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	for (const uint32 Identity : {0x01002BEFu, 0x05470000u, 0x05470001u, 0x05470002u, 0x05470003u, 0x012A0000u})
	{
		AActor* Owner = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Owner);
		Owner->SetRootComponent(Source);
		Source->SetMobility(EComponentMobility::Movable);
		// A small CPU-readable stand-in isolates presentation lifecycle from the player DATs.
		UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Mattekar/Rendition/WorldArt/SandEntrance/SM_rock0.SM_rock0"));
		Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		Source->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
		Source->RegisterComponent();
		Owner->SetActorTransform(FTransform(FRotator(0, 137, 0), FVector(3000000, -2300000, 7000)));
		UMaterialInterface* Original = Source->GetMaterial(0);
		TArray<uint32> Surfaces{0x08000245};
		TestFalse(TEXT("Different finish keeps native presentation"), AcSandEntrance::Attach(*Source, Identity, &Surfaces));
		Surfaces[0] = 0x080005BF;
		if (Identity == 0x012A0000)
		{
			TArray<UMaterialInterface*> NativeMaterials;
			for (int32 Slot = 0; Slot < 4; ++Slot)
			{
				UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Original, Owner);
				Source->SetMaterial(Slot, Material);
				NativeMaterials.Add(Material);
			}
			TestFalse(TEXT("Sand stops before the first cave corridor"), AcSandEntrance::Attach(*Source, Identity, &Surfaces));
			TestNull(TEXT("Cave has no sand presentation owner"), Owner->FindComponentByClass<UAcHoltburgPresentationComponent>());
			TestFalse(TEXT("Cave is not claimed by the entrance"), Source->ComponentHasTag(TEXT("MattekarSandEntranceBound")));
			for (int32 Slot = 0; Slot < NativeMaterials.Num(); ++Slot)
			{
				TestTrue(TEXT("Every native cave surface survives"), Source->GetMaterial(Slot) == NativeMaterials[Slot]);
			}
			TestTrue(TEXT("Native cave mesh and visibility survive"), Source->GetStaticMesh() == Native && Source->IsVisible());
			continue;
		}
		if (Identity == AcSandEntrance::ExteriorId)
		{
			UStaticMesh* Detail = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Mattekar/Rendition/WorldArt/SandEntrance/SM_bank_detail.SM_bank_detail"));
			if (!TestNotNull(TEXT("Saved curved relief"), Detail)) { return false; }
			UMaterialInterface* Finish = Detail->GetMaterial(0);
			SetSavedMeshSlot(*Detail, 0, nullptr);
			const bool bMissing = AcSandEntrance::Attach(*Source, Identity, &Surfaces);
			SetSavedMeshSlot(*Detail, 0, Finish);
			TestFalse(TEXT("Incomplete bundle remains native and retryable"), bMissing);
			TestFalse(TEXT("Failed attachment does not claim source"), Source->ComponentHasTag(TEXT("MattekarSandEntranceBound")));
			UAcSandEntranceKit* Kit = LoadObject<UAcSandEntranceKit>(nullptr, TEXT("/Game/Mattekar/Rendition/WorldArt/SandEntrance/DA_Entrance.DA_Entrance"));
			UStaticMesh* Donor = Kit->Scatter[0].Mesh;
			Kit->Scatter[0].Mesh = nullptr;
			const bool bMissingDonor = AcSandEntrance::Attach(*Source, Identity, &Surfaces);
			Kit->Scatter[0].Mesh = Donor;
			TestFalse(TEXT("Missing scatter donor stays native without a null dereference"), bMissingDonor);
		}
		if (!TestTrue(TEXT("Complete kit attaches"), AcSandEntrance::Attach(*Source, Identity, &Surfaces))) { return false; }
		UAcHoltburgPresentationComponent* Presentation = Owner->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Presentation owner"), Presentation)) { return false; }
		Presentation->Present(true);
		TestEqual(TEXT("Only covered upper funnel is hidden"), Source->IsVisible(), Identity != 0x05470001);
		TestTrue(TEXT("Native camera collision is retained"), Source->GetCollisionResponseToChannel(ECC_Camera) == ECR_Block);
		int32 NearTriangles = 0;
		int32 FarTriangles = 0;
		int32 AddedCount = 0;
		TInlineComponentArray<UStaticMeshComponent*> Pieces(Owner);
		for (UStaticMeshComponent* Piece : Pieces)
		{
			if (Piece == Source) { continue; }
			++AddedCount;
			const FStaticMeshRenderData* Render = Piece->GetStaticMesh()->GetRenderData();
			TestEqual(TEXT("Four authored levels survive fitting"), Render->LODResources.Num(), 4);
			NearTriangles += Render->LODResources[0].GetNumTriangles();
			FarTriangles += Render->LODResources[3].GetNumTriangles();
			TestTrue(TEXT("Far rotated fit"), Piece->IsVisible() && Piece->GetComponentTransform().Equals(Source->GetComponentTransform()));
			TestEqual(TEXT("Automatic LOD selection"), Piece->ForcedLodModel, 0);
			TestTrue(TEXT("Dressing remains collision-free"), Piece->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
		}
		TestEqual(TEXT("Batched dressing"), AddedCount, Identity == AcSandEntrance::ExteriorId ? 3 : 0);
		// Near stays bounded, and far geometry still drops by over 70% even with full-shape 32-tri pebbles (#9951).
		TestTrue(TEXT("Bounded near and far geometry"),
			NearTriangles < 60000 && FarTriangles < 10000 && (NearTriangles == 0 || FarTriangles * 3 < NearTriangles));
		TestTrue(TEXT("Native mesh and collision remain authoritative"), Source->GetStaticMesh() == Native &&
			Source->GetCollisionEnabled() == ECollisionEnabled::QueryOnly && Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
		TestFalse(TEXT("Idempotent attachment"), AcSandEntrance::Attach(*Source, Identity, &Surfaces));
		Presentation->Present(false);
		TestTrue(TEXT("Classic restores native surface"), Source->IsVisible() && Source->GetMaterial(0) == Original);
		for (UStaticMeshComponent* Piece : Pieces)
		{
			if (Piece != Source) { TestFalse(TEXT("Classic hides authored dressing"), Piece->IsVisible()); }
		}
	}
	return true;
}
#endif
