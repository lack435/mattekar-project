#include "AcCragstoneStructures.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcPrefabLightSlots.h"
#include "AcSetupLightService.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "AcSavedMeshSlotTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSanctuaryFEReuseTest, "Mattekar.Cragstone.SanctuaryFEReuse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FAcSanctuaryFEReuseTest::RunTest(const FString&)
{
	using AcCragstoneStructures::EFamily;
	const TSharedPtr<FStreamableHandle> Prepared = UAssetManager::GetStreamableManager().RequestAsyncLoad(
		AcCragstoneStructures::AssetPaths(EFamily::Hilltop));
	if (!TestTrue(TEXT("Shared saved bundle prepares"), Prepared.IsValid())) { return false; }
	Prepared->WaitUntilComplete(30.0f);
	UStaticMesh* Exterior = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Hilltop/SM_exterior.SM_exterior"));
	UStaticMesh* Upper = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Hilltop/SM_upper.SM_upper"));
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!Exterior || !Upper || !Native) { AddError(TEXT("Missing saved test meshes")); return false; }
	TestEqual(TEXT("Shared exterior keeps four LODs"), Exterior->GetNumLODs(), 4);
	TestEqual(TEXT("Shared upper keeps four LODs"), Upper->GetNumLODs(), 4);
	TestTrue(TEXT("FE exterior carries weather"), AcCragstoneStructures::HasWeather(0x010010FE));
	TestFalse(TEXT("Upper chamber stays sheltered"), AcCragstoneStructures::HasWeather(0x03E20015));
	TestEqual(TEXT("Deeper basement is outside this promotion"), AcCragstoneStructures::FamilyFor(0x03E20012), EFamily::None);
	TestEqual(TEXT("Original hilltop routing survives"), AcCragstoneStructures::FamilyFor(0x010011C0), EFamily::Hilltop);

	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated reuse world"), World)) { return false; }
	GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	const float RadiusScale = UKismetSystemLibrary::GetConsoleVariableFloatValue(TEXT("ac.LightRadiusScale"));
	const float RadiusCap = UKismetSystemLibrary::GetConsoleVariableFloatValue(TEXT("ac.LightRadiusMaxM"));
	const float ExpectedRadius = (RadiusCap > 0 ? FMath::Min(4.5f, RadiusCap) : 4.5f) * 100 * FMath::Max(.01f, RadiusScale);

	for (uint32 Identity : {0x010010FEu, 0x03E20015u, 0x03E20013u, 0x03E20014u, 0x03E20016u})
	{
		AActor* Owner = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Owner);
		Owner->SetRootComponent(Source);
		Source->SetMobility(EComponentMobility::Movable);
		Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		Source->RegisterComponent();
		Owner->SetActorTransform(FTransform(FRotator(0, 137, 0), FVector(570000, -366000, 200)));
		UMaterialInterface* Original = Source->GetMaterial(0);
		const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, Identity);
		UAcHoltburgPresentationComponent* Presentation = Owner->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Shared presentation owner"), Presentation)) { return false; }
		Presentation->Present(true);
		if (Identity == 0x010010FE || Identity == 0x03E20015)
		{
			if (!TestEqual(TEXT("One reused mesh"), Pieces.Num(), 1)) { return false; }
			TestTrue(TEXT("Reuses saved geometry without duplication"), Pieces[0]->GetStaticMesh() ==
				(Identity == 0x010010FE ? Exterior : Upper));
			const FTransform Expected = FTransform(FVector(0, 10, 0)) * Source->GetComponentTransform();
			TestTrue(TEXT("Local offset survives a far rotated source"), Pieces[0]->GetComponentTransform().Equals(Expected, 0.01));
			TestTrue(TEXT("Replacement draws"), Pieces[0]->IsVisible() && !Source->IsVisible());
		}
		else
		{
			TestTrue(TEXT("Entry and descending cells keep native geometry with a saved stone finish"),
				Pieces.IsEmpty() && Source->IsVisible() && Source->GetMaterial(0) != Original);
		}
		TArray<UPointLightComponent*> Lights;
		Owner->GetComponents(Lights);
		TestEqual(TEXT("Only the upper room owns one torch"), Lights.Num(), Identity == 0x03E20015 ? 1 : 0);
		if (Identity == 0x03E20015)
		{
			const FTransform Mount = AcCragstoneStructures::TorchMounts(Identity)[0];
			TestTrue(TEXT("Torch tilts with the stone wall"), Mount.TransformVector(FVector::YAxisVector).GetSafeNormal().Equals(
				FVector(0, -1, -88.2 / 395.8).GetSafeNormal(), 0.000001));
			TestTrue(TEXT("Light stays at the actual flame"), Lights[0]->GetRelativeLocation().Equals(
				Mount.TransformPosition(AcWallTorchFlameOffset), 0.01));
			Presentation->TorchService->UpdateSpawnedLights();
			TestEqual(TEXT("Entrance light has the accepted range under the runtime radius policy"), Lights[0]->AttenuationRadius, ExpectedRadius);
			int32 FixtureParts = 0;
			bool bStoneArm = false;
			for (UStaticMeshComponent* Part : Presentation->Additions)
			{
				if (!Part->GetStaticMesh()->GetName().StartsWith(TEXT("SM_torch_"))) { continue; }
				++FixtureParts;
				bStoneArm |= Part->GetStaticMesh()->GetName() == TEXT("SM_torch_rock_iron");
				TestTrue(TEXT("Torch housing has no collision or self shadow"),
					Part->GetCollisionEnabled() == ECollisionEnabled::NoCollision && !Part->CastShadow);
			}
			TestTrue(TEXT("Complete accepted stone-mounted fixture"), FixtureParts == 4 && bStoneArm);
		}
		TestTrue(TEXT("Native gameplay mesh and collision survive"), Source->GetStaticMesh() == Native &&
			Source->GetCollisionEnabled() == ECollisionEnabled::QueryOnly && Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
		TestTrue(TEXT("Repeated attach is idempotent"), AcCragstoneStructures::Attach(*Source, Identity).IsEmpty());
		Presentation->Present(false);
		TestTrue(TEXT("Classic restores native appearance"), Source->IsVisible() && Source->GetMaterial(0) == Original);
		for (UPointLightComponent* Light : Lights) { TestFalse(TEXT("Classic hides the added light"), Light->IsVisible()); }
	}
	UMaterialInterface* Finish = Upper->GetMaterial(0);
	SetSavedMeshSlot(*Upper, 0, nullptr);
	TestTrue(TEXT("Incomplete shared mesh does not count a phantom torch"), AcCragstoneStructures::ShownTorchMounts(0x03E20015).IsEmpty());
	SetSavedMeshSlot(*Upper, 0, Finish);
	return !HasAnyErrors();
}
#endif
