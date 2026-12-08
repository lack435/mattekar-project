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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSanctuaryGuardianTest, "Mattekar.Cragstone.SanctuaryGuardian",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSanctuaryGuardianTest::RunTest(const FString& Parameters)
{
	for (const uint32 Identity : {0x02000398u, 0x02000397u, 0x0200039Cu})
	{
		TestTrue(TEXT("Guardian preloads outside Holtburg"), AcTownDecorationAssets::RequiredSets(0x9A68, Identity)
			.Contains(AcTownDecorationAssets::ESet::SanctuaryGuardian));
	}
	TestTrue(TEXT("Large guardian retains exterior weather"), AcCragstoneStructures::HasWeather(0x02000398));
	TestFalse(TEXT("Small guardian keeps its interior finish"), AcCragstoneStructures::HasWeather(0x02000397));
	TestTrue(TEXT("Pillar guardian retains exterior weather"), AcCragstoneStructures::HasWeather(0x0200039C));
	TestTrue(TEXT("Native guardian parts are not separately replaced"),
		AcCragstoneStructures::FamilyFor(0x01000F3D) == AcCragstoneStructures::EFamily::None &&
		AcCragstoneStructures::FamilyFor(0x01000F3C) == AcCragstoneStructures::EFamily::None);
	const TArray<FSoftObjectPath> Paths = AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Guardian);
	if (!TestEqual(TEXT("Original guardian and stepped pillar mesh"), Paths.Num(), 2)) { return false; }
	UStaticMesh* Mesh = Cast<UStaticMesh>(Paths[0].TryLoad());
	UStaticMesh* PillarMesh = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/GuardianPillars/SM_guardian.SM_guardian"));
	if (!TestNotNull(TEXT("Saved stepped pillar guardian"), PillarMesh)) { return false; }
	if (!TestNotNull(TEXT("Saved guardian"), Mesh)) { return false; }
	const FStaticMeshRenderData* Render = Mesh->GetRenderData();
	if (!TestNotNull(TEXT("Guardian render data"), Render)) { return false; }
	if (!TestEqual(TEXT("Four authored LODs"), Render->LODResources.Num(), 4)) { return false; }
	TestTrue(TEXT("Near guardian stays under ten thousand triangles"), Render->LODResources[0].GetNumTriangles() < 10000);
	for (int32 Level = 0; Level < 4; ++Level)
	{
		TestEqual(TEXT("One section at every distance"), Render->LODResources[Level].Sections.Num(), 1);
		if (Level > 0)
		{
			TestTrue(TEXT("Each LOD reduces"), Render->LODResources[Level].GetNumTriangles() <
				Render->LODResources[Level - 1].GetNumTriangles());
		}
	}
	UMaterialInterface* Finish = Mesh->GetMaterial(0);
	if (!TestNotNull(TEXT("Saved stone finish"), Finish)) { return false; }
	TestTrue(TEXT("Opaque one-sided stone"), Finish->GetBlendMode() == BLEND_Opaque && !Finish->IsTwoSided());
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated guardian world"), World)) { return false; }
	GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	for (const uint32 Identity : {0x02000398u, 0x02000397u, 0x0200039Cu})
	{
		UStaticMesh* ExpectedMesh = Identity == 0x0200039C ? PillarMesh : Mesh;
		AActor* Owner = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Owner);
		Owner->SetRootComponent(Source);
		Source->SetMobility(EComponentMobility::Movable);
		UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		Source->RegisterComponent();
		const FTransform NativePlacement(FRotator(0, 137, 0), FVector(3000000, -2300000, 3000), FVector(0.8, 1.1, 1.25));
		Owner->SetActorTransform(NativePlacement);
		SetSavedMeshSlot(*ExpectedMesh, 0, nullptr);
		const TArray<UStaticMeshComponent*> Incomplete = AcCragstoneStructures::Attach(*Source, Identity);
		SetSavedMeshSlot(*ExpectedMesh, 0, Finish);
		TestTrue(TEXT("Missing finish leaves native source retryable"), Incomplete.IsEmpty() && Source->IsVisible() &&
			!Source->ComponentHasTag(TEXT("CragstoneAuthoredBound")));
		const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, Identity);
		if (!TestEqual(TEXT("Guardian attaches after retry"), Pieces.Num(), 1)) { return false; }
		UAcHoltburgPresentationComponent* Presentation = Owner->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Shared presentation owner"), Presentation)) { return false; }
		Presentation->Present(true);
		TestTrue(TEXT("Remastered shows saved guardian"), !Source->IsVisible() && Pieces[0]->IsVisible());
		const double VisualScale = Identity == 0x02000397 ? 0.5 : 1.0;
		const FTransform Fit(FQuat::Identity, FVector::ZeroVector,
			Identity == 0x0200039C ? FVector(0.5, 0.5, 0.521674) : FVector(VisualScale));
		TestTrue(TEXT("Guardian uses its setup's visual fit"), Pieces[0]->GetRelativeTransform().Equals(Fit) &&
			Pieces[0]->GetComponentTransform().Equals(Fit * NativePlacement));
		TestTrue(TEXT("Native placement is unchanged"), Source->GetComponentTransform().Equals(NativePlacement));
		TestTrue(TEXT("Each setup selects its exact saved mesh"), Pieces[0]->GetStaticMesh() == ExpectedMesh);
		TestEqual(TEXT("Automatic distance LODs"), Pieces[0]->ForcedLodModel, 0);
		TestTrue(TEXT("Native gameplay collision retained"), Source->GetStaticMesh() == Native &&
			Source->GetCollisionEnabled() == ECollisionEnabled::QueryOnly && Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block &&
			Pieces[0]->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Ignore);
		TestTrue(TEXT("Idempotent attach"), AcCragstoneStructures::Attach(*Source, Identity).IsEmpty());
		Presentation->Present(false);
		TestTrue(TEXT("Classic restores native display"), Source->IsVisible() && !Pieces[0]->IsVisible());
	}
	return true;
}

#endif
