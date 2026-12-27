#include "AcBronzeDoorComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcDungeonAmbientChannels.h"
#include "AcCameraBodyTestHelpers.h"
#include "AcEffectsDomain.h"
#include "AcHoltburgBronze.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBronzeDoorTest,
	"Mattekar.Rendering.BronzeDoor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBronzeDoorTest::RunTest(const FString&)
{
	UStaticMesh* Shape = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Town/SM_bronze_door.SM_bronze_door"));
	if (!TestNotNull(TEXT("Saved bronze leaf"), Shape)) { return false; }
	UMaterialInterface* Material = Shape->GetMaterial(0);
	if (!TestNotNull(TEXT("Bronze leaf material"), Material)) { return false; }
	TestEqual(TEXT("One material"), Shape->GetStaticMaterials().Num(), 1);
	TestEqual(TEXT("Masked material supports native fade"), Material->GetBlendMode(), BLEND_Masked);
	const FStaticMeshRenderData* Render = Shape->GetRenderData();
	if (!TestNotNull(TEXT("Saved render data"), Render)) { return false; }
	TestTrue(TEXT("Guarded saved LODs"), Render->LODResources.Num() >= 2 && Render->LODResources.Num() <= 3);
	TestTrue(TEXT("Small near leaf budget"), Render->LODResources[0].GetNumTriangles() <= 1800);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	AActor* Actor = World->SpawnActor<AActor>();
	USkeletalMeshComponent* Source = NewObject<USkeletalMeshComponent>(Actor);
	Actor->AddInstanceComponent(Source);
	Actor->SetRootComponent(Source);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->RegisterComponent();
	UAcBronzeDoorComponent::AttachIfSupported(*Actor, 0x020019FF);
	TestNull(TEXT("Other doors retain their own presentation"), Actor->FindComponentByClass<UAcBronzeDoorComponent>());
	UAcBronzeDoorComponent::AttachIfSupported(*Actor, AcHoltburgBronze::DoorSetupId);
	UAcBronzeDoorComponent::AttachIfSupported(*Actor, AcHoltburgBronze::DoorSetupId);
	TInlineComponentArray<UAcBronzeDoorComponent*> Owners(Actor);
	if (!TestEqual(TEXT("One owner on repeated admission"), Owners.Num(), 1)) { World->DestroyWorld(false); return false; }
	UAcBronzeDoorComponent* Owner = Owners[0];
	Owner->CreateLeaf(*Shape);
	UStaticMeshComponent* Leaf = Owner->Leaf;
	TestTrue(TEXT("The leaf takes the props' ambient"), AcDungeonAmbientChannels::ReceiverFor(GetLightingChannelMaskForStruct(Leaf->LightingChannels)) == AcDungeonAmbientChannels::EReceiver::Prop);
	Owner->SetPresentationVisible(true);
	TestFalse(TEXT("Original cannot occlude replacement"), Source->bRenderInMainPass || Source->bRenderInDepthPass || Source->CastShadow);
	TestEqual(TEXT("Original collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	TestTrue(TEXT("Source still available to animation and dissolve"), Source->IsVisible());
	ExpectCameraBodies(*this, *Actor, Source);
	Owner->SetPresentationVisible(false);
	TestTrue(TEXT("Classic restores source rendering"), Source->bRenderInMainPass && Source->bRenderInDepthPass && Source->CastShadow);
	TestFalse(TEXT("Classic hides authored leaf"), Leaf->IsVisible());
	Owner->SetPresentationVisible(true);
	Source->SetVisibility(false);
	Owner->SetPresentationVisible(true);
	TestFalse(TEXT("Native NODRAW hides the leaf at the end of the fade"), Leaf->IsVisible());
	Source->SetVisibility(true);
	Owner->SetPresentationVisible(true);
	TestTrue(TEXT("Native reveal shows the leaf when closing"), Leaf->IsVisible());
	// Run the actual fade owner on an authored masked material. This catches the
	// texture-only fallback that previously discarded authored vertex/material data.
	UAcEffectsDomain* Effects = NewObject<UAcEffectsDomain>();
	Effects->BodyDissolveMaster = Material;
	UMaterialInstanceDynamic* Original = UMaterialInstanceDynamic::Create(Material, Actor);
	Leaf->SetMaterial(0, Original);
	for (float Fade : {0.4f, 1.0f})
	{
		Effects->ApplyMeshDissolve(42, Actor, Fade);
		UMaterialInstanceDynamic* Bound = Cast<UMaterialInstanceDynamic>(Leaf->GetMaterial(0));
		if (TestNotNull(TEXT("Fade instance bound"), Bound))
		{
			TestTrue(TEXT("Authored shader retained through fade"), Bound->GetBaseMaterial() == Material->GetBaseMaterial());
			float Value = 0.0f;
			TestTrue(TEXT("Native fade parameter exists"), Bound->GetScalarParameterValue(FMaterialParameterInfo(TEXT("AcDissolve")), Value));
			TestEqual(TEXT("Native fade value reaches authored leaf"), Value, Fade);
		}
	}
	Effects->ApplyMeshDissolve(42, Actor, 0.0f);
	TestTrue(TEXT("Closed door restores authored material"), Leaf->GetMaterial(0) == Original);
	Owner->DestroyComponent();
	TestTrue(TEXT("Owner teardown restores native passes"), Source->bRenderInMainPass && Source->bRenderInDepthPass);
	TestFalse(TEXT("Owner teardown retires authored leaf"), Leaf->IsRegistered());
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
