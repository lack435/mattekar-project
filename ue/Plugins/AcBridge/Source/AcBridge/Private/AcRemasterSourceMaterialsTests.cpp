#include "AcRemasterSourceMaterials.h"
#include "AcAssetLibrary.h"
#include "AcDefaultAnimatedSceneryComponent.h"
#include "AcEffectsDomain.h"
#include "AcHoltburgLifeStoneComponent.h"
#include "AcSanctuarySpireLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "ReferenceSkeleton.h"

#if WITH_DEV_AUTOMATION_TESTS
static USkeletalMesh* MakeRemasterSlotRig(UObject& Outer, int32 SlotCount)
{
	USkeletalMesh* Rig = NewObject<USkeletalMesh>(&Outer);
	FReferenceSkeletonModifier Modifier(Rig->GetRefSkeleton(), nullptr);
	Modifier.Add(FMeshBoneInfo(TEXT("Root"), TEXT("Root"), INDEX_NONE), FTransform::Identity);
	for (int32 Part = 0; Part < 8; ++Part)
	{
		const FName Name(*FString::Printf(TEXT("Part%02d"), Part));
		Modifier.Add(FMeshBoneInfo(Name, Name.ToString(), 0), FTransform::Identity);
	}
	Rig->GetMaterials().SetNum(SlotCount);
	return Rig;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRemasterSourceMaterialSlotsTest,
	"Mattekar.Rendering.RemasterSourceMaterialSlots",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRemasterSourceMaterialSlotsTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	UMaterial* Original = NewObject<UMaterial>(World);
	UMaterial* Replacement = NewObject<UMaterial>(World);
	UMaterial* OtherOwner = NewObject<UMaterial>(World);
	AActor* LifeActor = World->SpawnActor<AActor>();
	USkeletalMeshComponent* LifeSource = NewObject<USkeletalMeshComponent>(LifeActor);
	LifeActor->SetRootComponent(LifeSource);
	// A surface shared by several parts is now four slots, rather than the old two.
	USkeletalMesh* LifeRig = MakeRemasterSlotRig(*World, 4);
	for (FSkeletalMaterial& Material : LifeRig->GetMaterials())
	{
		Material.MaterialInterface = Original;
	}
	LifeSource->SetSkeletalMesh(LifeRig);
	UAcHoltburgLifeStoneComponent::AttachIfSupported(*LifeActor, 0x020002EE);
	UAcHoltburgLifeStoneComponent* Life = LifeActor->FindComponentByClass<UAcHoltburgLifeStoneComponent>();
	if (TestNotNull(TEXT("Life Stone attaches"), Life))
	{
		TestTrue(TEXT("Four-slot Life Stone retains its semantic source geometry"), Life->HasSourceGeometry());
		Life->HiddenMaterial = Replacement;
		Life->HideSource();
		Life->bApplied = true;
		for (int32 Slot = 0; Slot < 4; ++Slot)
		{
			TestTrue(TEXT("Every Life Stone slot is hidden"), LifeSource->GetMaterial(Slot) == Replacement);
		}
		LifeSource->SetMaterial(2, OtherOwner);
		Life->Restore();
		for (int32 Slot = 0; Slot < 4; ++Slot)
		{
			TestTrue(TEXT("Life Stone restores all slots without overwriting another owner"),
				LifeSource->GetMaterial(Slot) == (Slot == 2 ? OtherOwner : Original));
		}
	}

	AActor* BeamActor = World->SpawnActor<AActor>();
	UAcDefaultAnimatedSceneryComponent* Beam = NewObject<UAcDefaultAnimatedSceneryComponent>(BeamActor);
	BeamActor->SetRootComponent(Beam);
	Beam->SetSkeletalMesh(MakeRemasterSlotRig(*World, 8));
	for (FSkeletalMaterial& Material : Beam->GetSkeletalMeshAsset()->GetMaterials())
	{
		Material.MaterialInterface = Original;
	}
	Beam->ComponentTags.Add(TEXT("AcSource_0x020006B2"));
	UAcAssetLibrary* Assets = NewObject<UAcAssetLibrary>(World);
	UAcEffectsDomain* Effects = NewObject<UAcEffectsDomain>(World);
	const TArray<TWeakObjectPtr<AActor>> CellActors = {BeamActor};
	UAcSanctuarySpireLightComponent::Attach(0x09050103, 0x03D30000, CellActors, *Assets, *Effects, nullptr);
	UAcSanctuarySpireLightComponent* Spire = BeamActor->FindComponentByClass<UAcSanctuarySpireLightComponent>();
	if (TestNotNull(TEXT("Eight-slot spire attaches"), Spire))
	{
		Spire->ShaftMaterial = Replacement;
		Beam->SetMaterial(1, OtherOwner);
		Spire->ApplyPresentation(*Beam);
		for (int32 Slot = 0; Slot < 8; ++Slot)
		{
			TestTrue(TEXT("Every shaft slot receives the remaster"), Beam->GetMaterial(Slot) == Replacement);
		}
		Beam->SetMaterial(6, OtherOwner);
		Spire->RestorePresentation();
		for (int32 Slot = 0; Slot < 8; ++Slot)
		{
			TestTrue(TEXT("Spire restores inherited and explicit materials without stealing another owner"),
				Beam->GetMaterial(Slot) == ((Slot == 1 || Slot == 6) ? OtherOwner : Original));
		}
	}

	// Signs, portals, acid and paving share the same whole-source slot walk. Exercise a static
	// source whose layout expands while live, so those treatments cannot freeze an old slot count.
	UStaticMeshComponent* Static = NewObject<UStaticMeshComponent>(LifeActor);
	UStaticMesh* StaticMesh = NewObject<UStaticMesh>(World);
	StaticMesh->GetStaticMaterials().Add(FStaticMaterial(Original));
	Static->SetStaticMesh(StaticMesh);
	AcRemasterSourceMaterials::Visit(*Static, [Static, Replacement](int32 Slot) { Static->SetMaterial(Slot, Replacement); });
	StaticMesh->GetStaticMaterials().SetNum(4);
	Static->SetMaterial(3, Original);
	AcRemasterSourceMaterials::Visit(*Static, [Static, Replacement](int32 Slot) { Static->SetMaterial(Slot, Replacement); });
	for (int32 Slot = 0; Slot < 4; ++Slot)
	{
		TestTrue(TEXT("Whole-source treatments follow an expanded static layout"), Static->GetMaterial(Slot) == Replacement);
	}
	World->DestroyWorld(false);
	return true;
}
#endif
