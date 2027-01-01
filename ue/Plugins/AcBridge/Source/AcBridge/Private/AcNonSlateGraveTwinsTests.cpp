#include "AcAuthoredPropPolicy.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropCatalog.h"
#include "AcAuthoredPropComponent.h"
#include "AcSetupPartTable.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNonSlateGraveTwinsTest,
	"Mattekar.Rendering.AuthoredProps.NonSlateGraveTwins",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNonSlateGraveTwinsTest::RunTest(const FString& Parameters)
{
	// Non-slate exact twins (#10609): half-scale dungeon StoneCairn (0x0200071D) and server-spawned
	// skeletal MemorialTomb (0x02000FEC).
	TestEqual(TEXT("0x0200071D routes to StoneCairn"),
		AcAuthoredProp::Role(0x0200071Du), AcAuthoredProp::ERole::StoneCairn);
	TestEqual(TEXT("0x0200071D mounts through fitted StoneCairn 0x02000418"),
		AcAuthoredProp::FittedSetup(0x0200071Du), 0x02000418u);

	TestEqual(TEXT("0x02000FEC routes to MemorialTomb"),
		AcAuthoredProp::Role(0x02000FECu), AcAuthoredProp::ERole::MemorialTomb);
	TestEqual(TEXT("0x02000FEC mounts through fitted MemorialTomb 0x020009AC"),
		AcAuthoredProp::FittedSetup(0x02000FECu), 0x020009ACu);
	TestTrue(TEXT("0x02000FEC takes the kit on a skeletal rig (server creature weenie)"),
		AcAuthoredProp::HasSkeletalSource(0x02000FECu));

	if (AcSetupPartTable::Find(0x0200071Du) && AcSetupPartTable::Find(0x02000418u))
	{
		const FVector Scale = UAcAuthoredPropComponent::RestingMount(0x0200071Du).GetScale3D();
		TestTrue(TEXT("0x0200071D RestingMount carries its 0.5 default scale"),
			Scale.Equals(FVector(0.5, 0.5, 0.5), 0.01));
	}

	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));

	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Cube);
		Source->RegisterComponent();
		const TArray<FString> Parts = AcAuthoredPropCatalog::PropParts(0x0200071Du, nullptr, *Source);
		TestTrue(TEXT("0x0200071D resolves StoneCairn part list"), Parts.Num() > 0);
		for (const FString& Part : Parts)
		{
			const FString AssetPath = AcAuthoredPropCatalog::PropAsset(AcAuthoredProp::ERole::StoneCairn, Part);
			TestNotNull(*FString::Printf(TEXT("StoneCairn part loads (%s)"), *AssetPath),
				LoadObject<UStaticMesh>(nullptr, *AssetPath));
		}
		UAcAuthoredPropComponent::Attach(*Source, 0x0200071Du);
		TestNotNull(TEXT("0x0200071D overlay attaches"),
			Actor->FindComponentByClass<UAcAuthoredPropComponent>());
		TestTrue(TEXT("0x0200071D claims resting source"),
			UAcAuthoredPropComponent::ClaimsRestingSource(*Source));
	}
	{
		AActor* Actor = World->SpawnActor<AActor>();
		USkeletalMeshComponent* Source = NewObject<USkeletalMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->RegisterComponent();
		const TArray<FString> Parts = AcAuthoredPropCatalog::PropParts(0x02000FECu, nullptr, *Source);
		TestTrue(TEXT("0x02000FEC resolves MemorialTomb part list"), Parts.Num() > 0);
		for (const FString& Part : Parts)
		{
			const FString AssetPath = AcAuthoredPropCatalog::PropAsset(AcAuthoredProp::ERole::MemorialTomb, Part);
			TestNotNull(*FString::Printf(TEXT("MemorialTomb part loads (%s)"), *AssetPath),
				LoadObject<UStaticMesh>(nullptr, *AssetPath));
		}
		UAcAuthoredPropComponent::Attach(*Source, 0x02000FECu);
		TestNotNull(TEXT("0x02000FEC skeletal overlay attaches"),
			Actor->FindComponentByClass<UAcAuthoredPropComponent>());
		TestTrue(TEXT("0x02000FEC claims resting skeletal source"),
			UAcAuthoredPropComponent::ClaimsRestingSource(*Source));
	}
	return !HasAnyErrors();
}
#endif
