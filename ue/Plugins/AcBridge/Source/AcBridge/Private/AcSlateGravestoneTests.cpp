#include "AcAuthoredPropCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropPolicy.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/Set.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSlateGravestoneTest,
	"Mattekar.Rendering.AuthoredProps.SlateGravestones",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSlateGravestoneTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->RegisterComponent();

	auto CheckPair = [&](uint32 First, uint32 Twin, int32 ExpectedVariants)
	{
		const AcAuthoredProp::ERole Role = AcAuthoredProp::Role(First);
		TestTrue(TEXT("Both setups have a shared role"), Role != AcAuthoredProp::ERole::None && Role == AcAuthoredProp::Role(Twin));
		TSet<FString> Assets;
		for (int32 Step = 0; Step < 48; ++Step)
		{
			Source->SetWorldLocation(FVector(137 * Step, -211 * Step, 300));
			const TArray<FString> Parts = AcAuthoredPropCatalog::PropParts(First, nullptr, *Source);
			if (!TestTrue(TEXT("Same placement selects the same single slab"),
				Parts.Num() == 1 && Parts == AcAuthoredPropCatalog::PropParts(Twin, nullptr, *Source)))
			{
				return;
			}
			Assets.Add(AcAuthoredPropCatalog::PropAsset(Role, Parts[0]));
		}
		TestEqual(TEXT("Position selection covers the wear variants"), Assets.Num(), ExpectedVariants);
		for (const FString& Path : Assets)
		{
			TestNotNull(*Path, LoadObject<UStaticMesh>(nullptr, *Path));
		}
	};
	CheckPair(0x020016B6, 0x020016AE, 3);
	CheckPair(0x020016B8, 0x020016B0, 3);
	CheckPair(0x020016B7, 0x020016AF, 2);
	CheckPair(0x020016B4, 0x02001631, 1);
	TestTrue(TEXT("Old Gravestone accepts its server rig"), AcAuthoredProp::HasSkeletalSource(0x02001631));
	CheckPair(0x020016B5, 0x020016AD, 1);
	CheckPair(0x020016B9, 0x020016B1, 1);
	CheckPair(0x020016BA, 0x020016B2, 1);
	return !HasAnyErrors();
}
#endif
