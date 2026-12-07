#include "AcAuthoredPropComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcWallTorchComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBareFixturesTest,
	"Mattekar.Rendering.AuthoredProps.BareFixtures",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Fixtures on a remastered owner's model with no particle program for that owner to hang on
// (#3852) draw that owner's remaster as an authored prop instead, without its fire.
bool FAcBareFixturesTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	auto Place = [&](uint32 SetupId, const FVector& Where) -> UAcAuthoredPropComponent*
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Native);
		Source->RegisterComponent();
		Source->SetWorldLocationAndRotation(Where, FRotator(0, 37, 0));
		UAcAuthoredPropComponent::Attach(*Source, SetupId);
		UAcAuthoredPropComponent* Overlay = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
		if (Overlay)
		{
			Overlay->PrepareAssets();
			FlushAsyncLoading();
		}
		return Overlay;
	};

	// The unlit, unburning torch (0x02000E16, 612 dungeon placements): the wall torch kit's wood,
	// iron and twine, seated where UAcWallTorchComponent seats them on the same model, no flame.
	UAcAuthoredPropComponent* Torch = Place(0x02000E16, FVector(500, 0, 100));
	if (TestNotNull(TEXT("The bare torch takes an overlay"), Torch) &&
		TestTrue(TEXT("Its kit loads"), Torch->LoadParts()) &&
		TestEqual(TEXT("Wood, iron and twine, no flame"), Torch->Parts.Num(), 3))
	{
		const TCHAR* Names[] = {TEXT("SM_torch_wood"), TEXT("SM_torch_iron"), TEXT("SM_torch_twine")};
		for (int32 Index = 0; Index < 3; ++Index)
		{
			const UStaticMeshComponent* Part = Torch->Parts[Index];
			TestEqual(TEXT("The torch kit's part"), Part->GetStaticMesh()->GetName(), FString(Names[Index]));
			TestTrue(TEXT("At the wall torch's mount"), Part->GetRelativeLocation().Equals(UAcWallTorchComponent::MountOffset()));
			TestEqual(TEXT("No gameplay collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
			TestTrue(TEXT("No distance field or Lumen cards (#4135)"),
				!Part->bAffectDistanceFieldLighting && !Part->bAffectDynamicIndirectLighting);
		}
	}

	// The lit sconces with no flame (0x020007F2 orange, 0x020007F3 blue): the cup without a fire,
	// in the setup's frame; it must not shadow the setup light burning inside it.
	for (const uint32 Setup : {0x020007F2u, 0x020007F3u})
	{
		UAcAuthoredPropComponent* Sconce = Place(Setup, FVector(-500, 300, 150));
		if (TestNotNull(TEXT("The bare sconce takes an overlay"), Sconce) &&
			TestTrue(TEXT("Its cup loads"), Sconce->LoadParts()) &&
			TestEqual(TEXT("The cup alone"), Sconce->Parts.Num(), 1))
		{
			const UStaticMeshComponent* Cup = Sconce->Parts[0];
			TestEqual(TEXT("The remastered cup"), Cup->GetStaticMesh()->GetName(), FString(TEXT("SM_cup_sconce_sconce")));
			TestTrue(TEXT("In the setup's own frame"), Cup->GetComponentTransform().Equals(Sconce->Source->GetComponentTransform()));
			TestFalse(TEXT("It cannot swallow its own light"), Cup->CastShadow);
		}
	}
	return true;
}
#endif
