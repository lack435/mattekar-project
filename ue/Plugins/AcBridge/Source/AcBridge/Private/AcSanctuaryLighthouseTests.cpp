#include "AcCragstoneStructures.h"
#include "AcTownDecorationAssets.h"
#include "AcHoltburgPresentationComponent.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSanctuaryLighthouseTest, "Mattekar.Cragstone.SanctuaryLighthouse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSanctuaryLighthouseTest::RunTest(const FString& Parameters)
{
	for (const uint32 Identity : {0x010011F3u, 0x01002A06u})
	{
		const bool bFloating = Identity == 0x01002A06;
		const AcCragstoneStructures::EFamily Family = bFloating ? AcCragstoneStructures::EFamily::FloatingLighthouse
			: AcCragstoneStructures::EFamily::Lighthouse;
		const AcTownDecorationAssets::ESet AssetSet = bFloating ? AcTownDecorationAssets::ESet::FloatingSanctuaryLighthouse
			: AcTownDecorationAssets::ESet::SanctuaryLighthouse;

		TestTrue(TEXT("Direct lighthouse gfx preloads globally"), AcTownDecorationAssets::RequiredSets(0x1234, Identity)
			.Contains(AssetSet));
		TestTrue(TEXT("Lighthouse uses exterior weather"), AcCragstoneStructures::HasWeather(Identity));
		TestTrue(TEXT("Separate beacon remains native"), AcCragstoneStructures::FamilyFor(0x020005BB) == AcCragstoneStructures::EFamily::None);
		TArray<UStaticMesh*> Meshes;
		for (const FSoftObjectPath& Path : AcCragstoneStructures::AssetPaths(Family))
		{
			UStaticMesh* Mesh = Cast<UStaticMesh>(Path.TryLoad());
			if (!TestNotNull(*Path.ToString(), Mesh)) { return false; }
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved lighthouse render data"), Render)) { return false; }
			if (!TestEqual(TEXT("Four authored LODs"), Render->LODResources.Num(), 4)) { return false; }
			TestTrue(TEXT("Near group fits the saved mesh budget"), Render->LODResources[0].GetNumTriangles() <= 70000);
			for (int32 Level = 0; Level < 4; ++Level)
			{
				TestEqual(TEXT("One opaque section per group"), Render->LODResources[Level].Sections.Num(), 1);
				if (Level > 0)
				{
					TestTrue(TEXT("Each distance reduces geometry"), Render->LODResources[Level].GetNumTriangles() <
						Render->LODResources[Level - 1].GetNumTriangles());
				}
			}
			Meshes.Add(Mesh);
		}
		if (!TestEqual(TEXT("Two complete saved groups"), Meshes.Num(), 2)) { return false; }
		TestTrue(TEXT("Shared lighthouse finish"), Meshes[0]->GetMaterial(0) == Meshes[1]->GetMaterial(0));
		UWorld::InitializationValues Initialization;
		Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
			.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
		UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
			true, ERHIFeatureLevel::Num, &Initialization);
		if (!TestNotNull(TEXT("Isolated lighthouse world"), World)) { return false; }
		GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
		ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
		AActor* Owner = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Owner);
		Owner->SetRootComponent(Source);
		Source->SetMobility(EComponentMobility::Movable);
		UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		Source->RegisterComponent();
		Owner->SetActorTransform(FTransform(FRotator(0, 137, 0), FVector(3000000, -2300000, 7000)));
		UMaterialInterface* Original = Source->GetMaterial(0);
		// Either missing finish must leave the whole native tower visible, with a retry possible.
		for (UStaticMesh* Mesh : Meshes)
		{
			UMaterialInterface* Finish = Mesh->GetMaterial(0);
			SetSavedMeshSlot(*Mesh, 0, nullptr);
			const TArray<UStaticMeshComponent*> Incomplete = AcCragstoneStructures::Attach(*Source, Identity);
			SetSavedMeshSlot(*Mesh, 0, Finish);
			TestTrue(TEXT("Incomplete bundle falls back atomically"), Incomplete.IsEmpty() && Source->IsVisible() &&
				!Source->ComponentHasTag(TEXT("CragstoneAuthoredBound")));
		}
		const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, Identity);
		if (!TestEqual(TEXT("Both groups attach after retry"), Pieces.Num(), 2)) { return false; }
		UAcHoltburgPresentationComponent* Presentation = Owner->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Lighthouse presentation owner"), Presentation)) { return false; }
		Presentation->Present(true);
		TestFalse(TEXT("Remastered hides native visuals"), Source->IsVisible());
		for (UStaticMeshComponent* Piece : Pieces)
		{
			TestTrue(TEXT("Far rotated frame retains fit"), Piece->GetComponentTransform().Equals(Source->GetComponentTransform()));
			TestTrue(TEXT("Saved groups are visible"), Piece->IsVisible() && Meshes.Contains(Piece->GetStaticMesh()));
			TestEqual(TEXT("Automatic LOD selection"), Piece->ForcedLodModel, 0);
			TestTrue(TEXT("Visual does not take pawn collision"), Piece->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Ignore);
		}
		TestTrue(TEXT("Native mesh and pawn collision survive"), Source->GetStaticMesh() == Native &&
			Source->GetCollisionEnabled() == ECollisionEnabled::QueryOnly && Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
		TestTrue(TEXT("Repeated attachment is idempotent"), AcCragstoneStructures::Attach(*Source, Identity).IsEmpty());
		Presentation->Present(false);
		TestTrue(TEXT("Classic restores original presentation"), Source->IsVisible() && Source->GetMaterial(0) == Original);
		for (UStaticMeshComponent* Piece : Pieces)
		{
			TestFalse(TEXT("Classic hides authored groups"), Piece->IsVisible());
		}
	}
	return true;
}

#endif
