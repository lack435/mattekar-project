#include "AcAluvianPlaster.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcArcanum.h"
#include "AcHoltburgInteriors.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAluvianPlasterTest,
	"Mattekar.Rendering.AluvianPlaster",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAluvianPlasterTest::RunTest(const FString&)
{
	using AcTownDecorationAssets::ESet;
	TArray<FSoftObjectPath> Paths = AcTownDecorationAssets::Paths(ESet::SharedBuildings);
	Paths.Append(AcTownDecorationAssets::Paths(ESet::Arcanum));
	const TSharedPtr<FStreamableHandle> Prepared = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths);
	if (!TestTrue(TEXT("Plaster and control-family assets load"), Prepared.IsValid())) { return false; }
	Prepared->WaitUntilComplete(30.0f);
	for (const FSoftObjectPath& Path : AcAluvianPlaster::AssetPaths())
	{
		TestNotNull(*Path.ToString(), Path.ResolveObject());
	}
	TestNull(TEXT("Unrelated native finishes are not plaster"), AcAluvianPlaster::NativeSurfacePath(0x08000660));
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	const auto MakeSource = [World](const TArray<FName>& Slots)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		UStaticMesh* Mesh = NewObject<UStaticMesh>(Source);
		for (FName Slot : Slots)
		{
			Mesh->GetStaticMaterials().Add(FStaticMaterial(UMaterial::GetDefaultMaterial(MD_Surface), Slot));
		}
		Source->SetStaticMesh(Mesh);
		Source->SetWorldTransform(FTransform(FRotator(0, 37, 0), FVector(4000, -2700, 800)));
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
		Source->RegisterComponent();
		return Source;
	};
	UStaticMeshComponent* Shell = MakeSource({TEXT("surface_0x0800074E"), TEXT("surface_0x080007E3")});
	UStaticMesh* Original = Shell->GetStaticMesh();
	const FTransform OriginalTransform = Shell->GetComponentTransform();
	Shell->ComponentTags.Add(TEXT("HoltburgBuildingShell"));
	UStaticMeshComponent* Detail = NewObject<UStaticMeshComponent>(Shell->GetOwner());
	Shell->GetOwner()->AddInstanceComponent(Detail);
	Detail->SetStaticMesh(Original);
	Detail->ComponentTags.Add(TEXT("HoltburgBuildingDetail"));
	Detail->RegisterComponent();
	AcHoltburgInteriors::AttachExterior(*Shell, 0x01000827);
	if (UAcHoltburgPresentationComponent* Owner = Shell->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>())
	{
		Owner->Present(true);
		if (UMaterialInterface* Panel = Detail->GetMaterial(0))
		{
			TestEqual(TEXT("Rectangular infill uses the accepted panel layout"), Panel->GetMaterial()->GetFName(), FName(TEXT("M_Panel")));
		}
		else { AddError(TEXT("Rectangular infill has no material")); }
		if (UMaterialInterface* Gable = Detail->GetMaterial(1))
		{
			TestEqual(TEXT("Two-tile gable uses its own shelter layout"), Gable->GetMaterial()->GetFName(), FName(TEXT("M_Gable")));
		}
		else { AddError(TEXT("Gable has no material")); }
	}
	else { AddError(TEXT("Aluvian exterior has no presentation owner")); }
	TestTrue(TEXT("Native mesh remains authoritative"), Shell->GetStaticMesh() == Original);
	TestTrue(TEXT("Native placement is preserved"), Shell->GetComponentTransform().Equals(OriginalTransform));
	TestEqual(TEXT("Native collision is preserved"), Shell->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);

	for (uint32 Identity : {0x01002383u, 0x0100228Bu})
	{
		UStaticMeshComponent* Source = MakeSource({TEXT("surface_0x08000722"), TEXT("surface_0x080008DE")});
		AcArcanum::AttachExterior(*Source, Identity);
		if (UAcHoltburgPresentationComponent* Owner = Source->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>())
		{
			Owner->Present(true);
			const FName Expected = Identity == 0x01002383 ? FName(TEXT("M_Wall")) : FName(TEXT("M_plaster_slope"));
			for (int32 Slot = 0; Slot < 2; ++Slot)
			{
				UMaterialInterface* Bound = Source->GetMaterial(Slot);
				if (TestNotNull(TEXT("Arcanum exterior finish"), Bound))
				{
					TestEqual(TEXT("Aluvian plaster does not replace the other heritage's finish"), Bound->GetMaterial()->GetFName(), Expected);
				}
			}
		}
		else { AddError(TEXT("Arcanum exterior has no presentation owner")); }
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
