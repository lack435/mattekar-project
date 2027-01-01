#include "AcFortGateComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcDungeonAmbientChannels.h"
#include "AcCameraBodyTestHelpers.h"
#include "AcSharedFortifications.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFortGateTest,
	"Mattekar.Rendering.MovingFortGate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFortGateTest::RunTest(const FString&)
{
	const FString Root = FString(AcSharedFortifications::AssetRoot) + TEXT("MovingGate/SM_");
	UStaticMesh* Leaf = LoadObject<UStaticMesh>(nullptr, *(Root + TEXT("leaf")));
	UStaticMesh* Header = LoadObject<UStaticMesh>(nullptr, *(Root + TEXT("header")));
	if (!TestNotNull(TEXT("Saved leaf"), Leaf) || !TestNotNull(TEXT("Saved header"), Header)) { return false; }
	for (const UStaticMesh* Shape : {Leaf, Header})
	{
		TestEqual(TEXT("Three distance LODs"), Shape->GetNumLODs(), 3);
		TestTrue(TEXT("Bounded part geometry"), Shape->GetNumTriangles(0) <= 5500);
		for (int32 Index = 0; Index < Shape->GetStaticMaterials().Num(); ++Index)
		{
			TestNotNull(TEXT("Saved shared finish"), Shape->GetMaterial(Index));
		}
	}
	const FVector LeafExtent = Leaf->GetBoundingBox().GetExtent();
	TestTrue(TEXT("FBX retains native part dimensions"), LeafExtent.X > 80 && LeafExtent.X < 85 &&
		LeafExtent.Y > 8 && LeafExtent.Y < 10 && LeafExtent.Z > 134 && LeafExtent.Z < 138);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	AActor* Actor = World->SpawnActor<AActor>();
	USkeletalMeshComponent* Source = NewObject<USkeletalMeshComponent>(Actor);
	Actor->AddInstanceComponent(Source);
	Actor->SetRootComponent(Source);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->SetCastShadow(false);
	Source->RegisterComponent();
	UAcFortGateComponent::AttachIfSupported(*Actor, 0x020019FF);
	TestNull(TEXT("Other gates unaffected"), Actor->FindComponentByClass<UAcFortGateComponent>());
	UAcFortGateComponent::AttachIfSupported(*Actor, AcSharedFortifications::MovingGateSetupId);
	UAcFortGateComponent::AttachIfSupported(*Actor, AcSharedFortifications::MovingGateSetupId);
	TInlineComponentArray<UAcFortGateComponent*> Owners(Actor);
	if (!TestEqual(TEXT("One presentation owner"), Owners.Num(), 1)) { World->DestroyWorld(false); return false; }
	UAcFortGateComponent* Owner = Owners[0];
	TestFalse(TEXT("Incomplete bundle refused"), Owner->CreateParts(Leaf, Leaf, nullptr));
	TestTrue(TEXT("Missing header leaves native visible"), Source->bRenderInMainPass && Owner->Parts.IsEmpty());
	TestTrue(TEXT("Complete bundle attaches"), Owner->CreateParts(Leaf, Leaf, Header));
	Owner->CreateParts(Leaf, Leaf, Header);
	TestEqual(TEXT("Exactly three parts"), Owner->Parts.Num(), 3);
	TestTrue(TEXT("The gate takes the architecture's ambient"), Owner->Parts.Num() == 3 && AcDungeonAmbientChannels::ReceiverFor(GetLightingChannelMaskForStruct(Owner->Parts[0]->LightingChannels)) == AcDungeonAmbientChannels::EReceiver::Architecture);
	Owner->SetPresentationVisible(true);
	for (int32 Index = 0; Index < Owner->Parts.Num(); ++Index)
	{
		UStaticMeshComponent* Part = Owner->Parts[Index];
		TestEqual(TEXT("Native frame attachment"), Part->GetAttachSocketName(), FName(*FString::Printf(TEXT("Part%02d"), Index)));
		TestTrue(TEXT("Whole native transform retained"), Part->GetRelativeTransform().Equals(FTransform::Identity));
		// #2804: a drawn part answers camera queries and nothing else.
		TestEqual(TEXT("Drawn part answers queries only"), Part->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		TestEqual(TEXT("Drawn part blocks the camera"), Part->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
		TestEqual(TEXT("Presentation adds no gameplay collision"), Part->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
	}
	TestFalse(TEXT("Native cannot occlude authored parts"), Source->bRenderInMainPass || Source->bRenderInDepthPass || Source->CastShadow);
	TestTrue(TEXT("Native animation visibility retained"), Source->IsVisible());
	TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	ExpectCameraBodies(*this, *Actor, Source);
	Owner->SetPresentationVisible(false);
	TestTrue(TEXT("Classic restores original passes"), Source->bRenderInMainPass && Source->bRenderInDepthPass);
	TestFalse(TEXT("Classic preserves original shadow setting"), Source->CastShadow);
	TestFalse(TEXT("Classic hides authored gate"), Owner->Parts[0]->IsVisible());
	TestEqual(TEXT("Classic leaves camera queries"), Owner->Parts[0]->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	Source->SetVisibility(false);
	Owner->SetPresentationVisible(true);
	TestFalse(TEXT("Native visibility controls gate"), Owner->Parts[0]->IsVisible());
	Source->SetVisibility(true);
	Owner->SetPresentationVisible(true);
	TestTrue(TEXT("Native reveal controls gate"), Owner->Parts[0]->IsVisible());
	UStaticMeshComponent* Retired = Owner->Parts[0];
	Owner->DestroyComponent();
	TestFalse(TEXT("Teardown retires parts"), Retired->IsRegistered());
	TestTrue(TEXT("Teardown restores native passes"), Source->bRenderInMainPass && Source->bRenderInDepthPass);
	for (const uint32 SetupId : {0x02000A7Eu, 0x02000C7Eu, 0x020010ADu})
	{
		UAcFortGateComponent::AttachIfSupported(*Actor, SetupId);
		UAcFortGateComponent* Gate = Actor->FindComponentByClass<UAcFortGateComponent>();
		if (!TestNotNull(TEXT("Palisade gate owner"), Gate)) { break; }
		TestFalse(TEXT("Wait for both leaves"), Gate->CreateParts(Leaf, nullptr, nullptr));
		if (TestTrue(TEXT("No header on moving palisade"), Gate->CreateParts(Leaf, Header, nullptr)))
		{
			TestEqual(TEXT("Two gate leaves"), Gate->Parts.Num(), 2);
			TestTrue(TEXT("Distinct mesh on second hinge"), Gate->Parts[1]->GetStaticMesh() == Header);
			TestEqual(TEXT("Second hinge"), Gate->Parts[1]->GetAttachSocketName(), FName(TEXT("Part01")));
			Gate->SetPresentationVisible(true);
			TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
			Gate->SetPresentationVisible(false);
			TestTrue(TEXT("Classic restores both passes"), Source->bRenderInMainPass && Source->bRenderInDepthPass);
		}
		Gate->DestroyComponent();
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
