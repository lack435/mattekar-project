#include "AcCragstoneStructures.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "AcSavedMeshSlotTestHelpers.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSanctuaryLowInteriorTest,
	"Mattekar.Cragstone.SanctuaryLowInterior",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSanctuaryLowInteriorTest::RunTest(const FString&)
{
	TArray<UObject*> Prepared;
	for (const FSoftObjectPath& Path : AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::SanctuaryLowShrine))
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(TEXT("Complete saved bundle"), Asset)) { return false; }
		Prepared.Add(Asset);
	}
	const FString Root = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/");
	UMaterialInterface* Hidden = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Sanctuary/M_NativeHidden.M_NativeHidden"));
	UMaterialInterface* Stone = LoadObject<UMaterialInterface>(nullptr, *(Root + TEXT("Hilltop/M_2.M_2")));
	if (!TestNotNull(TEXT("Saved masking finish"), Hidden) || !TestNotNull(TEXT("Saved projected reveal finish"), Stone)) { return false; }
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated room world"), World)) { return false; }
	GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	const TArray<uint32> Supported = {0x08000233, 0x08000757, 0x080001F7, 0x08000230,
		0x08000372, 0x080006C1, 0x0800073E, 0x08000756, 0x08000758};
	const TArray<uint32> VariantSupported = {0x08000233, 0x080004DA, 0x080004D9, 0x08000B38, 0x08000758,
		0x08000790, 0x08000372, 0x0800073E, 0x080006E3, 0x080001F7};
	const TArray<uint32> Other = {0x08000374, 0x08000757};
	for (uint32 Identity : {0x03E4000Eu, 0x03E4000Fu, 0x03E40010u, 0x03E50003u, 0x03E50005u, 0x03E50007u, 0x03E50010u})
	{
		const bool bVariant = (Identity >> 16) == 0x03E5;
		const bool bStairTransition = Identity == 0x03E50010;
		const bool bNativeStone = Identity == 0x03E4000F || Identity == 0x03E50007 || bStairTransition;
		const bool bUpper = Identity == 0x03E40010 || Identity == 0x03E50005;
		const TArray<uint32>& Surfaces = bVariant ? VariantSupported : Supported;
		const TArray<uint32>& Alternate = bVariant ? Supported : VariantSupported;
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Native);
		Source->SetMobility(EComponentMobility::Movable);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		Source->RegisterComponent();
		Actor->SetActorTransform(FTransform(FRotator(0, 137, 0), FVector(3000000, -2300000, 7000)));
		UPointLightComponent* MountedLight = NewObject<UPointLightComponent>(Actor);
		MountedLight->SetupAttachment(Source);
		MountedLight->RegisterComponent();
		UMaterialInterface* Original = Source->GetMaterial(0);
		TestTrue(TEXT("Different actual finishes stay native"), AcCragstoneStructures::Attach(*Source, Identity, &Other).IsEmpty() &&
			!Actor->FindComponentByClass<UAcHoltburgPresentationComponent>() && Source->GetMaterial(0) == Original);
		TestTrue(TEXT("A different Sanctuary palette does not cross the family guard"),
			AcCragstoneStructures::Attach(*Source, Identity, &Alternate).IsEmpty() &&
			!Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
		TestTrue(TEXT("Absent cell finish data stays native"), AcCragstoneStructures::Attach(*Source, Identity).IsEmpty());
		if (bStairTransition)
		{
			TArray<uint32> CaveTransition = Surfaces; CaveTransition[0] = 0x080001F7;
			TestTrue(TEXT("Stair strip checks its actual slot rather than the unused palette entries"),
				AcCragstoneStructures::Attach(*Source, Identity, &CaveTransition).IsEmpty() &&
				!Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
		}
		UStaticMesh* Expected = bNativeStone ? nullptr : LoadObject<UStaticMesh>(nullptr,
			*(Root + (bUpper ? TEXT("LowShrineInterior/SM_upper.SM_upper") : TEXT("LowShrineInterior/SM_stairs.SM_stairs"))));
		if (!bNativeStone && !TestNotNull(TEXT("Saved fitted room"), Expected)) { continue; }
		if (Expected)
		{
			UMaterialInterface* Finish = Expected->GetMaterial(0);
			SetSavedMeshSlot(*Expected, 0, nullptr);
			const TArray<UStaticMeshComponent*> Missing = AcCragstoneStructures::Attach(*Source, Identity, &Surfaces);
			SetSavedMeshSlot(*Expected, 0, Finish);
			TestTrue(TEXT("Incomplete saved room stays native and retryable"), Missing.IsEmpty() &&
				!Source->ComponentHasTag(TEXT("CragstoneAuthoredBound")) && Source->GetMaterial(0) == Original);
		}
		const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, Identity, &Surfaces);
		UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Shared presentation owner"), Owner)) { continue; }
		Owner->Present(true);
		TestEqual(TEXT("Fitted rooms add one mesh, native stone only swaps material"), Pieces.Num(), Expected ? 1 : 0);
		TestTrue(TEXT("Masked shell stays drawn for attached torch ownership"), Source->IsVisible() && MountedLight->IsVisible());
		TestTrue(TEXT("Remastered finish"), Source->GetMaterial(0) == (Expected ? Hidden : Stone));
		TestEqual(TEXT("Native query collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		TestEqual(TEXT("Native pawn response retained"), Source->GetCollisionResponseToChannel(ECC_Pawn), ECR_Block);
		for (UStaticMeshComponent* Piece : Pieces)
		{
			TestTrue(TEXT("Saved mesh and native rotated frame"), Piece->GetStaticMesh() == Expected &&
				Piece->GetComponentTransform().Equals(Source->GetComponentTransform()));
			TestTrue(TEXT("One opaque section across four distance levels"), Expected->GetNumLODs() == 4 &&
				Expected->GetNumSections(0) == 1 && Expected->GetNumSections(3) == 1);
			TestEqual(TEXT("Automatic LODs"), Piece->ForcedLodModel, 0);
			TestEqual(TEXT("Presentation adds no pawn collision"), Piece->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		}
		TestTrue(TEXT("Repeated binding is idempotent"), AcCragstoneStructures::Attach(*Source, Identity, &Surfaces).IsEmpty());
		Owner->Present(false);
		TestTrue(TEXT("Classic restores original material and visibility"), Source->GetMaterial(0) == Original && Source->IsVisible());
		for (UStaticMeshComponent* Piece : Pieces) { TestFalse(TEXT("Classic hides fitted art"), Piece->IsVisible()); }
		Owner->Present(true);
		TestTrue(TEXT("Remastered returns without preview"), Source->GetMaterial(0) == (Expected ? Hidden : Stone));
	}
	return true;
}
#endif
