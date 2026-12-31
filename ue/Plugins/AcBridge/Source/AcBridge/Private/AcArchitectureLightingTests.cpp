#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AcArchitectureLighting.h"
#include "AcDungeonAmbientChannels.h"
#include "AcHoltburgPresentationComponent.h"

#include "Components/StaticMeshComponent.h"
#include "DistanceFieldAtlas.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "MeshCardBuild.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshResources.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcArchitectureLightingTest,
	"Mattekar.Rendering.Presentation.ArchitectureLighting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcArchitectureLightingTest::RunTest(const FString&)
{
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("reference architecture"), Cube)) { return false; }
	TestTrue(TEXT("reference winding and lighting representation pass"), AcArchitectureLighting::Check(*Cube).IsEmpty());
	UStaticMesh* Probe = DuplicateObject<UStaticMesh>(Cube, GetTransientPackage());
	if (!TestTrue(TEXT("probe lighting data finishes before fault injection"), AcArchitectureLighting::Check(*Probe).IsEmpty())) { return false; }
	FStaticMeshRenderData* ProbeData = Probe->GetRenderData();
	if (!TestTrue(TEXT("probe owns independent render data"), ProbeData && ProbeData != Cube->GetRenderData()) ||
		!TestNotNull(TEXT("probe has an independent description"), Probe->GetMeshDescription(0))) { return false; }
	FStaticMeshLODResources& Lod = ProbeData->LODResources[0];
	{
		TGuardValue<FDistanceFieldVolumeData*> MissingField(Lod.DistanceFieldData, nullptr);
		TestTrue(TEXT("missing distance field is refused"), AcArchitectureLighting::Check(*Probe).Contains(TEXT("no usable distance field")));
	}
	{
		TGuardValue<FCardRepresentationData*> MissingCards(Lod.CardRepresentationData, nullptr);
		TestTrue(TEXT("missing Lumen cards are refused"), AcArchitectureLighting::Check(*Probe).Contains(TEXT("no Lumen cards")));
	}
	{
		FCardRepresentationData Foliage;
		Foliage.MeshCardsBuildData.CardBuildData.AddDefaulted();
		Foliage.MeshCardsBuildData.bMostlyTwoSided = true;
		TGuardValue<FCardRepresentationData*> FoliageCards(Lod.CardRepresentationData, &Foliage);
		TestTrue(TEXT("foliage box cards are refused for architecture"), AcArchitectureLighting::Check(*Probe).Contains(TEXT("foliage box cards")));
	}
	if (!TestTrue(TEXT("probe description is independent"), Probe->GetMeshDescription(0) != Cube->GetMeshDescription(0))) { return false; }
	Probe->GetMeshDescription(0)->ReverseAllPolygonFacing();
	TestFalse(TEXT("reversing only winding is detected before admission"), AcArchitectureLighting::Check(*Probe).IsEmpty());
	TestTrue(TEXT("reference geometry was not changed"), AcArchitectureLighting::CheckWinding(*Cube).IsEmpty());

	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto Source = [World, Cube]()
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Mesh);
		Mesh->SetStaticMesh(Cube);
		Mesh->ComponentTags.Add(TEXT("MattekarDungeonShell"));
		Mesh->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Mesh->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
		Mesh->RegisterComponent();
		return Mesh;
	};
	UStaticMeshComponent* Shell = Source();
	Shell->SetLightingChannels(true, false, true);
	UMaterialInterface* Original = Shell->GetMaterial(0);
	UStaticMeshComponent* Body = UAcHoltburgPresentationComponent::AddMesh(*Shell, *Shell, Cube,
		EAcPresentationLighting::AuthoredArchitecture);
	UAcHoltburgPresentationComponent::AddSurface(*Shell, 0, UMaterial::GetDefaultMaterial(MD_Surface));
	UAcHoltburgPresentationComponent* Owner = Shell->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("architecture owner"), Owner) || !TestNotNull(TEXT("architecture body"), Body)) { return false; }
	Owner->Present(true);
	TestTrue(TEXT("admitted architecture draws"), Body->IsVisible());
	TestTrue(TEXT("authored dungeon piece selects its ambient without losing normal fixtures"),
		Body->LightingChannels.bChannel0 && Body->LightingChannels.bChannel1);
	TestTrue(TEXT("fully restyled dungeon shell selects authored ambient"), Shell->LightingChannels.bChannel1);
	// The source started on the prop set (channels 0 and 2); keeping channel 2 would make it the occupant set.
	TestTrue(TEXT("a prop-lit source marked architecture takes the architecture ambient"),
		AcDungeonAmbientChannels::ReceiverFor(GetLightingChannelMaskForStruct(Shell->LightingChannels)) ==
		AcDungeonAmbientChannels::EReceiver::Architecture);
	TestFalse(TEXT("authored dungeon additions do not receive the portal key light"), Body->LightingChannels.bChannel2);
	TestTrue(TEXT("shared owner configures back-face shadows"), Body->bCastShadowAsTwoSided);
	TestFalse(TEXT("complete source relinquishes DF automatically"), Shell->bAffectDistanceFieldLighting);
	TestFalse(TEXT("complete source relinquishes GI automatically"), Shell->bAffectDynamicIndirectLighting);

	AddExpectedMessage(TEXT("winding disagrees"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1, false);
	UStaticMeshComponent* Invalid = UAcHoltburgPresentationComponent::AddMesh(*Shell, *Shell, Probe,
		EAcPresentationLighting::AuthoredArchitecture);
	Owner->Present(true);
	TestTrue(TEXT("bad late piece restores original source bindings"), Shell->GetMaterial(0) == Original);
	TestFalse(TEXT("bad late piece restores native ambient selection"), Shell->LightingChannels.bChannel1);
	TestTrue(TEXT("fallback restores the source's prop channels"), Shell->LightingChannels.bChannel2);
	TestTrue(TEXT("bad late piece restores native DF and GI"), Shell->bAffectDistanceFieldLighting && Shell->bAffectDynamicIndirectLighting);
	TestTrue(TEXT("bad architecture keeps native camera collision"), Shell->GetCollisionResponseToChannel(ECC_Camera) == ECR_Block);
	TestFalse(TEXT("bad architecture hides the entire replacement bundle"), Body->IsVisible() || (Invalid && Invalid->IsVisible()));

	UStaticMeshComponent* Whole = Source();
	UAcHoltburgPresentationComponent::ReplaceSource(*Whole, Cube, EAcPresentationLighting::AuthoredArchitecture);
	UAcHoltburgPresentationComponent* WholeOwner = Whole->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("whole-source owner"), WholeOwner)) { return false; }
	WholeOwner->Present(true);
	TestFalse(TEXT("whole-source replacement hides native geometry"), Whole->IsVisible());
	TestFalse(TEXT("whole-source replacement relinquishes native GI without material masks"), Whole->bAffectDynamicIndirectLighting);
	WholeOwner->Present(false);
	TestTrue(TEXT("Classic restores whole-source visibility and lighting"), Whole->IsVisible() &&
		Whole->bAffectDistanceFieldLighting && Whole->bAffectDynamicIndirectLighting);
	TestFalse(TEXT("Classic restores the original ambient channel"), Whole->LightingChannels.bChannel1);
	WholeOwner->Present(true);
	WholeOwner->Present(false);
	Whole->SetLightingChannels(true, true, false);
	WholeOwner->Present(true);
	WholeOwner->Present(false);
	TestTrue(TEXT("Classic restores a source's pre-existing ambient channel"), Whole->LightingChannels.bChannel1);
	WholeOwner->Present(true);
	UStaticMeshComponent* OtherVisual = NewObject<UStaticMeshComponent>(Whole->GetOwner());
	AddExpectedMessage(TEXT("mismatched source"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1, false);
	TestNull(TEXT("mismatched architectural source is refused"), UAcHoltburgPresentationComponent::AddMesh(
		*Whole, *OtherVisual, Cube, EAcPresentationLighting::AuthoredArchitecture));
	WholeOwner->Present(true);
	TestTrue(TEXT("mismatched late piece restores the native source"), Whole->IsVisible() &&
		Whole->bAffectDistanceFieldLighting && Whole->bAffectDynamicIndirectLighting);

	UStaticMeshComponent* MissingPiece = Source();
	UMaterialInterface* MissingOriginal = MissingPiece->GetMaterial(0);
	AddExpectedMessage(TEXT("has no replacement mesh"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1, false);
	TestNull(TEXT("missing architectural mesh is refused"), UAcHoltburgPresentationComponent::AddMesh(
		*MissingPiece, *MissingPiece, nullptr, EAcPresentationLighting::AuthoredArchitecture));
	UAcHoltburgPresentationComponent::AddSurface(*MissingPiece, 0, UMaterial::GetDefaultMaterial(MD_Surface));
	UAcHoltburgPresentationComponent* MissingPieceOwner = MissingPiece->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("missing piece still has a fallback owner"), MissingPieceOwner)) { return false; }
	MissingPieceOwner->Present(true);
	TestTrue(TEXT("ignored null mesh cannot mask the source"), MissingPiece->GetMaterial(0) == MissingOriginal);
	UAcHoltburgPresentationComponent::AddMesh(*MissingPiece, *MissingPiece, Cube, EAcPresentationLighting::AuthoredArchitecture);
	UAcHoltburgPresentationComponent::ReplaceSource(*MissingPiece, nullptr, EAcPresentationLighting::AuthoredArchitecture);
	MissingPieceOwner->Present(true);
	TestTrue(TEXT("adding valid geometry cannot admit an incomplete bundle"), MissingPiece->IsVisible() &&
		MissingPiece->bAffectDistanceFieldLighting && MissingPiece->bAffectDynamicIndirectLighting);

	UStaticMeshComponent* DetailSource = Source();
	DetailSource->ComponentTags.Remove(TEXT("MattekarDungeonShell"));
	UStaticMeshComponent* OutdoorDetail = UAcHoltburgPresentationComponent::AddMesh(*DetailSource, *DetailSource, Probe, EAcPresentationLighting::RetainSource);
	UAcHoltburgPresentationComponent* DetailOwner = DetailSource->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("detail owner"), DetailOwner)) { return false; }
	DetailOwner->Present(true);
	TestTrue(TEXT("details keep native occlusion"), DetailSource->bAffectDistanceFieldLighting && DetailSource->bAffectDynamicIndirectLighting);
	TestTrue(TEXT("outdoor detail takes Remastered architecture's channel"), OutdoorDetail &&
		OutdoorDetail->LightingChannels.bChannel0 && OutdoorDetail->LightingChannels.bChannel1 &&
		!OutdoorDetail->LightingChannels.bChannel2);

	UStaticMeshComponent* DungeonStatic = Source();
	DungeonStatic->ComponentTags.Remove(TEXT("MattekarDungeonShell"));
	DungeonStatic->ComponentTags.Add(AcDungeonAmbientChannels::DungeonCellTag);
	UStaticMeshComponent* DungeonDetail = UAcHoltburgPresentationComponent::AddMesh(*DungeonStatic, *DungeonStatic, Probe,
		EAcPresentationLighting::RetainSource);
	TestTrue(TEXT("a dungeon static's detail keeps the dungeon's channel policy"), DungeonDetail &&
		!DungeonDetail->LightingChannels.bChannel1);

	UStaticMeshComponent* Missing = Source();
	AddExpectedMessage(TEXT("no admitted replacement mesh"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1, false);
	UAcHoltburgPresentationComponent::ReplaceSource(*Missing, nullptr, EAcPresentationLighting::AuthoredArchitecture);
	UAcHoltburgPresentationComponent* MissingOwner = Missing->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("missing architecture owner"), MissingOwner)) { return false; }
	MissingOwner->Present(true);
	TestTrue(TEXT("a declaration without replacement geometry cannot hide the source"), Missing->IsVisible() &&
		Missing->bAffectDistanceFieldLighting && Missing->bAffectDynamicIndirectLighting);
	return true;
}
#endif
