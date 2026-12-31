#include "AcEarthTunnel.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAssetLibrary.h"
#include "AcAuthoredPropComponent.h"
#include "AcAuthoredPropPolicy.h"
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "AcFixtureLight.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcSetupLightService.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeExit.h"
#include "AcWorldStreamerTypes.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "MeshCardBuild.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"
#if WITH_EDITOR
#include "DistanceFieldAtlas.h"
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEarthTunnelTest, "Mattekar.WorldStream.EarthTunnel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEarthTunnelTest::RunTest(const FString&)
{
	FAcEnvCell Cell;
	Cell.Surfaces = {0x08000247, 0x08000248, 0x08000246, 0x08000245, 0x08000034};
	Cell.Tunnel.Part = 3; Cell.Tunnel.MaskSlots = {0, 1, 2, 3};
	TestTrue(TEXT("actual earth surfaces qualify"), AcEarthTunnel::IsStyled(Cell));
	FAcEnvCell Other = Cell; Other.Surfaces[1] = 0x08000526;
	TestFalse(TEXT("same profile with another finish stays native"), AcEarthTunnel::IsStyled(Other));
	Other = Cell; Other.Tunnel.MaskSlots.Add(99);
	TestFalse(TEXT("invalid slot stays native"), AcEarthTunnel::IsStyled(Other));
	FAcEnvCell Moss;
	Moss.Surfaces = {0x08000526, 0x080002AC};
	FAcEnvCellPortal Portal;
	Portal.bEarthOpening = Portal.bHasBounds = true;
	Portal.Min = FVector(-2.66667, -5, 0); Portal.Max = FVector(2.66667, -5, 3.75);
	Moss.Portals.Add(Portal);
	TestTrue(TEXT("matching earth outlet and moss neighbour own one boundary"), AcEarthTunnel::HasMossBoundary(Cell, Portal, Moss));
	Moss.AcPos.X += 1;
	TestFalse(TEXT("a different opening cannot claim the lip"), AcEarthTunnel::HasMossBoundary(Cell, Portal, Moss));
	Moss.AcPos.X = 0; Cell.Tunnel.Part = 4;
	TestFalse(TEXT("an unsupported transition frame stays native"), AcEarthTunnel::HasMossBoundary(Cell, Portal, Moss));
	for (const FSoftObjectPath& Path : AcEarthTunnel::AssetPaths())
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset)) { return false; }
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			const FStaticMeshRenderData* RenderData = Mesh->GetRenderData();
			if (!TestTrue(TEXT("saved architecture has render data"), RenderData && !RenderData->LODResources.IsEmpty())) { return false; }
#if WITH_EDITOR
			// A cold derived-data cache builds these asynchronously after loading.
			if (GDistanceFieldAsyncQueue) { GDistanceFieldAsyncQueue->BlockUntilBuildComplete(Mesh, false); }
			if (GCardRepresentationAsyncQueue) { GCardRepresentationAsyncQueue->BlockUntilBuildComplete(Mesh, false); }
#endif
			const FStaticMeshLODResources& Lod = RenderData->LODResources[0];
			if (!TestNotNull(TEXT("saved architecture has Lumen cards"), Lod.CardRepresentationData)) { return false; }
			TestNotNull(TEXT("saved architecture has a distance field"), Lod.DistanceFieldData);
			const FMeshCardsBuildData& Cards = Lod.CardRepresentationData->MeshCardsBuildData;
			TestTrue(TEXT("saved architecture has nonempty Lumen cards"), !Cards.CardBuildData.IsEmpty());
			TestFalse(TEXT("hollow architecture does not use foliage box cards"), Cards.bMostlyTwoSided);
			for (int32 Level = 0; Level < RenderData->LODResources.Num(); ++Level)
			{
				const FStaticMeshLODResources& LevelData = RenderData->LODResources[Level];
				const FIndexArrayView Indices = LevelData.IndexBuffer.GetArrayView();
				double WindingAgreement = 0;
				double TotalDoubleArea = 0;
				for (int32 Index = 0; Index + 2 < Indices.Num(); Index += 3)
				{
					const uint32 First = Indices[Index];
					const uint32 Second = Indices[Index + 1];
					const uint32 Third = Indices[Index + 2];
					const FPositionVertexBuffer& Positions = LevelData.VertexBuffers.PositionVertexBuffer;
					// Unreal's front face uses the opposite cross product to the
					// mirrored payload. Two-sided rendering used to hide this defect.
					const FVector3f AreaNormal = FVector3f::CrossProduct(
						Positions.VertexPosition(Third) - Positions.VertexPosition(First),
						Positions.VertexPosition(Second) - Positions.VertexPosition(First));
					const FStaticMeshVertexBuffer& Vertices = LevelData.VertexBuffers.StaticMeshVertexBuffer;
					const FVector3f ShadingNormal = (FVector3f(Vertices.VertexTangentZ(First)) +
						FVector3f(Vertices.VertexTangentZ(Second)) + FVector3f(Vertices.VertexTangentZ(Third))) / 3.f;
					WindingAgreement += FVector3f::DotProduct(AreaNormal, ShadingNormal);
					TotalDoubleArea += AreaNormal.Size();
				}
				TestTrue(*FString::Printf(TEXT("%s LOD%d winding agrees with its preserved normals"), *Mesh->GetName(), Level),
					WindingAgreement > TotalDoubleArea * .5 && TotalDoubleArea > 0);
			}
			AddInfo(FString::Printf(TEXT("%s: cards=%d mostly_two_sided=%d"), *Mesh->GetName(),
				Cards.CardBuildData.Num(), Cards.bMostlyTwoSided ? 1 : 0));
		}
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!Cube) { World->DestroyWorld(false); return false; }
	UStaticMesh* Native = DuplicateObject<UStaticMesh>(Cube, GetTransientPackage());
	UMaterialInterface* Original = Native->GetMaterial(0);
	Native->GetStaticMaterials() = {FStaticMaterial(Original, TEXT("a")), FStaticMaterial(Original, TEXT("b")),
		FStaticMaterial(Original, TEXT("c")), FStaticMaterial(Original, TEXT("d"))};
	const TMap<FName, int32> Slots = {{TEXT("a"), 0}, {TEXT("b"), 1}, {TEXT("c"), 2}, {TEXT("d"), 3}};
	Cell.Portals.Add(Portal);
	for (uint8 Part = 1; Part <= 4; ++Part)
	{
		Cell.Tunnel.Part = Part;
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Shell); Shell->SetStaticMesh(Native);
		Shell->ComponentTags.Add(TEXT("MattekarDungeonShell"));
		Shell->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Shell->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
		const bool bOriginalDistanceFieldLighting = Part != 4;
		const bool bOriginalDynamicIndirectLighting = Part != 3;
		Shell->SetAffectDistanceFieldLighting(bOriginalDistanceFieldLighting);
		Shell->SetAffectDynamicIndirectLighting(bOriginalDynamicIndirectLighting);
		Shell->RegisterComponent();
		auto FindNeighbour = [&Moss, Part](uint16) -> const FAcEnvCell* { return Part == 3 ? &Moss : nullptr; };
		TestFalse(TEXT("incomplete material mapping preserves source"), AcEarthTunnel::Attach(*Shell, Cell, {}, FindNeighbour));
		TestTrue(TEXT("complete shared style attaches"), AcEarthTunnel::Attach(*Shell, Cell, Slots, FindNeighbour));
		TestFalse(TEXT("reattach adds no duplicate"), AcEarthTunnel::Attach(*Shell, Cell, Slots, FindNeighbour));
		UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("presentation owner"), Owner)) { continue; }
		Owner->Present(true);
		TestTrue(TEXT("complete native shell masked"), Shell->GetMaterial(0) != Original && Shell->GetMaterial(3) != Original);
		TestEqual(TEXT("shared body and optional moss lip"), Owner->Additions.Num(), Part == 3 ? 2 : 1);
		const UMaterialInstanceDynamic* Finish = Cast<UMaterialInstanceDynamic>(Owner->Additions[0]->GetMaterial(0));
		if (TestNotNull(TEXT("Fitted body uses the shared earthen finish"), Finish))
		{
			float Profile = 0.f;
			TestTrue(TEXT("Fitted body supplies its passage chart"),
				Finish->GetScalarParameterValue(FMaterialParameterInfo(TEXT("FittedBody")), Profile));
			TestEqual(TEXT("Mouths follow the same track as their turn"), Profile, Part == 4 ? .75f : .25f);
		}
		for (const UStaticMeshComponent* Addition : Owner->Additions)
		{
			TestTrue(TEXT("one-sided architecture still casts back-face shadows"), Addition->bCastShadowAsTwoSided);
			TestTrue(TEXT("authored tunnel and collar select their own ambient"), Addition->LightingChannels.bChannel1);
		}
		TestFalse(TEXT("masked native shell does not occlude distance-field lighting"), Shell->bAffectDistanceFieldLighting);
		TestFalse(TEXT("masked native shell does not remain in the Lumen surface cache"), Shell->bAffectDynamicIndirectLighting);
		TestTrue(TEXT("source visibility remains available to its camera and streaming owner"), Shell->IsVisible());
		TestEqual(TEXT("native camera response unchanged"), Shell->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
		TestTrue(TEXT("drawn replacement remains a distance-field contributor"), Owner->Additions[0]->bAffectDistanceFieldLighting);
		TestTrue(TEXT("drawn replacement remains a Lumen contributor"), Owner->Additions[0]->bAffectDynamicIndirectLighting);
		Owner->Present(true);
		Owner->Present(false);
		TestTrue(TEXT("Classic restores native binding"), Shell->GetMaterial(0) == Original && Shell->GetMaterial(3) == Original);
		TestEqual(TEXT("native collision unchanged"), Shell->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		TestFalse(TEXT("Classic hides authored shell"), Owner->Additions[0]->IsVisible());
		TestFalse(TEXT("Classic restores native ambient selection"), Shell->LightingChannels.bChannel1);
		TestEqual(TEXT("Classic restores the original distance-field flag after repeated presentation"),
			bool(Shell->bAffectDistanceFieldLighting), bOriginalDistanceFieldLighting);
		TestEqual(TEXT("Classic restores the original Lumen flag"),
			bool(Shell->bAffectDynamicIndirectLighting), bOriginalDynamicIndirectLighting);
		Owner->Present(true);
		Owner->DestroyComponent();
		TestFalse(TEXT("owner destruction restores native ambient selection"), Shell->LightingChannels.bChannel1);
		TestEqual(TEXT("owner destruction restores source distance-field lighting"),
			bool(Shell->bAffectDistanceFieldLighting), bOriginalDistanceFieldLighting);
		TestEqual(TEXT("owner destruction restores source Lumen lighting"),
			bool(Shell->bAffectDynamicIndirectLighting), bOriginalDynamicIndirectLighting);
	}
	// A source with an uncovered finish still supplies visible geometry and must
	// retain its own lighting representation and native ambient selection.
	Native->GetStaticMaterials().Add(FStaticMaterial(Original, TEXT("retained")));
	AActor* PartialActor = World->SpawnActor<AActor>();
	UStaticMeshComponent* PartialShell = NewObject<UStaticMeshComponent>(PartialActor);
	PartialActor->SetRootComponent(PartialShell); PartialShell->SetStaticMesh(Native);
	PartialShell->ComponentTags.Add(TEXT("MattekarDungeonShell"));
	PartialShell->RegisterComponent();
	Cell.Tunnel.Part = 1;
	auto NoNeighbours = [](uint16) -> const FAcEnvCell* { return nullptr; };
	TestTrue(TEXT("supported earth faces can coexist with an uncovered finish"),
		AcEarthTunnel::Attach(*PartialShell, Cell, Slots, NoNeighbours));
	UAcHoltburgPresentationComponent* PartialOwner = PartialActor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (TestNotNull(TEXT("partial presentation owner"), PartialOwner))
	{
		PartialOwner->Present(true);
		TestTrue(TEXT("uncovered finish remains native"), PartialShell->GetMaterial(4) == Original);
		TestTrue(TEXT("partial source keeps distance-field lighting"), PartialShell->bAffectDistanceFieldLighting);
		TestTrue(TEXT("partial source keeps Lumen lighting"), PartialShell->bAffectDynamicIndirectLighting);
		TestFalse(TEXT("partial source keeps native ambient"), PartialShell->LightingChannels.bChannel1);
		TestTrue(TEXT("authored piece beside the partial source has its own ambient"), PartialOwner->Additions[0]->LightingChannels.bChannel1);
		PartialOwner->Present(false);
	}
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcStandingLanternTest, "Mattekar.WorldArt.StandingLantern",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcStandingLanternTest::RunTest(const FString&)
{
	const TCHAR* VariableNames[] = {TEXT("ac.LightRadiusScale"), TEXT("ac.DungeonLightRadiusScale"),
		TEXT("ac.LightSourceRadius"), TEXT("ac.LightSourceRadiusInterior"), TEXT("ac.DungeonLightSourceRadius"),
		TEXT("ac.LightRadiusMaxM")};
	TArray<TPair<IConsoleVariable*, float>> Variables;
	for (const TCHAR* Name : VariableNames)
	{
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
		if (!Variable) { return false; }
		Variables.Add({Variable, Variable->GetFloat()});
	}
	ON_SCOPE_EXIT { for (const auto& Variable : Variables) { Variable.Key->Set(Variable.Value, ECVF_SetByConsole); } };
	Variables[0].Key->Set(1.f, ECVF_SetByConsole);
	Variables[1].Key->Set(-1.f, ECVF_SetByConsole);
	Variables[3].Key->Set(-1.f, ECVF_SetByConsole);
	Variables[4].Key->Set(-1.f, ECVF_SetByConsole);
	Variables[5].Key->Set(10.f, ECVF_SetByConsole);
	TestTrue(TEXT("setup identity selects standing lantern"), AcAuthoredProp::Role(0x0200071A) == AcAuthoredProp::ERole::StandingLantern);
	TestTrue(TEXT("nearby setup identity remains separate"), AcAuthoredProp::Role(0x02000719) == AcAuthoredProp::ERole::GharundimLamp);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source); Source->RegisterComponent();
	UPointLightComponent* Light = NewObject<UPointLightComponent>(Actor);
	Actor->AddInstanceComponent(Light); Light->SetupAttachment(Source); Light->RegisterComponent();
	Light->SetRelativeLocation(FVector(3, 4, 150)); Light->SetAttenuationRadius(1200); Light->SetIntensity(93);
	const FLinearColor OriginalColor = Light->GetLightColor();
	UAcAuthoredPropComponent* Prop = NewObject<UAcAuthoredPropComponent>(Actor);
	Actor->AddInstanceComponent(Prop); Prop->RegisterComponent();
	Prop->Source = Source; Prop->Identity = 0x0200071A;
	Prop->PrepareAssets();
	FlushAsyncLoading();
	TestTrue(TEXT("saved fixture assets resolve"), Prop->PrepareAssets());
	TestTrue(TEXT("complete saved fixture loads"), Prop->LoadParts());
	// The housing's coarse distance field drew a dark rim on the wall behind it (#4135).
	for (const UStaticMeshComponent* Part : Prop->Parts)
	{
		TestTrue(TEXT("lantern parts add no distance field or Lumen cards"),
			!Part->bAffectDistanceFieldLighting && !Part->bAffectDynamicIndirectLighting);
	}
	TestTrue(TEXT("the iron housing keeps its ordinary shadow"), Prop->Parts.Num() == 3 && Prop->Parts[0]->CastShadow);
	// The kit's fire burns in place of the flame mesh, standing on its burner.
	TInlineComponentArray<UAcFireComponent*> Fires(Actor);
	if (TestEqual(TEXT("one kit fire in the lantern"), Fires.Num(), 1) && Prop->Parts.Num() == 3)
	{
		TestTrue(TEXT("it stands on the flame mesh"), Fires[0]->GetAttachParent() == Prop->Parts[2]);
		TestTrue(TEXT("it stands on the burner"), Fires[0]->GetComponentLocation().Equals(
			Source->GetComponentTransform().TransformPosition(AcFire::StandingLantern().Base), .01));
	}
	Prop->bApplied = true; Prop->Parts[0]->SetVisibility(true);
	UAcSetupLightService* Service = NewObject<UAcSetupLightService>();
	UAcSetupLightService::FSpawnedLight& Entry = Service->SpawnedLights.AddDefaulted_GetRef();
	Entry.Light = Light; Entry.BaseIntensity = 93; Entry.BaseRangeM = 12; Entry.bLocal = true; Entry.SetupId = 0x0200071A;
	// The service owns the fixture profile (colour, emitter, source) and restores the native values it
	// recorded at spawn (#4137); record them as AttachSetupLights would.
	Entry.NativeLocation = FVector(3, 4, 150); Entry.NativeColor = OriginalColor;
	Service->UpdateSpawnedLights();
	const float NativeIntensity = Light->Intensity;
	auto CheckLanternGlow = [&](float Expected, const TCHAR* Label)
	{
		TestTrue(TEXT("standing lantern creates glass heat material"), !Prop->HeatMaterials.IsEmpty());
		for (UMaterialInstanceDynamic* Material : Prop->HeatMaterials)
		{
			float Lit = -1.f;
			TestTrue(Label, Material->GetScalarParameterValue(FName(TEXT("FixtureLit")), Lit) && Lit == Expected);
		}
	};
	Prop->UpdateStandingLantern(true, true);
	TestTrue(TEXT("retained light fitted to flame"), Light->GetRelativeLocation().Equals(FVector(0, 0, 117)));
	TestEqual(TEXT("bounded throw"), Light->AttenuationRadius, 400.f);
	TestEqual(TEXT("native intensity retains its owner"), Light->Intensity, NativeIntensity);
	TestTrue(TEXT("authored flame follows lit source"), Prop->Parts.Num() == 3 && Prop->Parts[2]->IsVisible());
	CheckLanternGlow(1.f, TEXT("lit glass glows with Effects Remastered"));
	Prop->UpdateStandingLantern(true, false);
	TestFalse(TEXT("Effects Classic hides authored flame to avoid double flames"), Prop->Parts[2]->IsVisible());
	CheckLanternGlow(1.f, TEXT("lit glass keeps glowing under Effects Classic (#10587)"));
	Light->SetIntensity(0); Prop->UpdateStandingLantern(true, false);
	TestFalse(TEXT("unlit source hides authored flame under Effects Classic"), Prop->Parts[2]->IsVisible());
	CheckLanternGlow(0.f, TEXT("unlit glass stays dark under Effects Classic"));
	Prop->UpdateStandingLantern(true, true);
	TestFalse(TEXT("unlit source hides authored flame"), Prop->Parts[2]->IsVisible());
	CheckLanternGlow(0.f, TEXT("unlit glass stays dark under Effects Remastered"));
	Light->SetIntensity(NativeIntensity);
	Prop->UpdateStandingLantern(true, true);
	Variables[2].Key->Set(23.f, ECVF_SetByConsole);
	Service->UpdateSpawnedLights();
	TestEqual(TEXT("native service retains authored source size while styled"), Light->SourceRadius,
		AcFixtureLight::FindLamp(0x0200071A, false)->SourceRadiusCm);
	Light->SetIntensity(0);
	Prop->Restore();
	CheckLanternGlow(0.f, TEXT("Classic restores lantern glass to dark"));
	TestEqual(TEXT("restoration never writes intensity"), Light->Intensity, 0.f);
	Service->UpdateSpawnedLights();
	TestEqual(TEXT("Classic takes current native policy rather than stale snapshot"), Light->SourceRadius, 23.f);
	TestTrue(TEXT("Classic restores light profile"), Light->GetRelativeLocation().Equals(FVector(3, 4, 150)) &&
		Light->GetLightColor().Equals(OriginalColor) && !Light->LightFunctionMaterial);

	// The same lantern in a town square keeps the outdoor light policy (#3765).
	AActor* Street = World->SpawnActor<AActor>();
	UStaticMeshComponent* StreetSource = NewObject<UStaticMeshComponent>(Street);
	Street->SetRootComponent(StreetSource); StreetSource->RegisterComponent();
	UAcAssetLibrary* Assets = NewObject<UAcAssetLibrary>();
	FAcLight NativeLight{};
	NativeLight.AcOffset = FVector(.03, .04, 1.5);
	NativeLight.Color = FLinearColor(1, .7f, .4f);
	NativeLight.Intensity = 93;
	NativeLight.FalloffM = 6;
	Assets->SetupLightDefs.Add(0x0200071A, {NativeLight});
	UAcSetupLightService* StreetService = NewObject<UAcSetupLightService>();
	StreetService->Initialize(Assets);
	TArray<TWeakObjectPtr<ULightComponent>> StreetLights;
	StreetService->AttachSetupLights(Street, 0x0200071A, true, &StreetLights, /*bOutdoor*/ true, true);
	UPointLightComponent* StreetLight = StreetLights.Num() == 1 ? Cast<UPointLightComponent>(StreetLights[0].Get()) : nullptr;
	UAcAuthoredPropComponent* StreetProp = NewObject<UAcAuthoredPropComponent>(Street);
	Street->AddInstanceComponent(StreetProp); StreetProp->RegisterComponent();
	StreetProp->Source = StreetSource; StreetProp->Identity = 0x0200071A;
	if (TestNotNull(TEXT("one native street light"), StreetLight) && TestTrue(TEXT("street fixture loads"), StreetProp->LoadParts()))
	{
		StreetProp->bApplied = true; StreetProp->Parts[0]->SetVisibility(true);
		StreetService->UpdateSpawnedLights();
		StreetProp->UpdateStandingLantern(true, true);
		const float FalloffExponent = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.LightFalloffExponent"))->GetFloat();
		TestTrue(TEXT("street light fitted to flame"), StreetLight->GetRelativeLocation().Equals(FVector(0, 0, 117)));
		TestEqual(TEXT("street throw keeps native range"), StreetLight->AttenuationRadius, 900.f);
		TestEqual(TEXT("street falloff keeps native policy"), StreetLight->LightFalloffExponent, FalloffExponent);
		TestEqual(TEXT("street source keeps the housing's crisp shadows"), StreetLight->SourceRadius,
			AcFixtureLight::FindLamp(0x0200071A, false)->SourceRadiusCm);
		TestNull(TEXT("street light keeps unfiltered output"), StreetLight->LightFunctionMaterial.Get());
		TestTrue(TEXT("street flame follows lit source"), StreetProp->Parts.Num() == 3 && StreetProp->Parts[2]->IsVisible());
	}
	StreetProp->ClearParts();
	Prop->ClearParts();
	for (const UAcFireComponent* Fire : Fires)
	{
		TestFalse(TEXT("clearing the parts retires the fire"), IsValid(Fire) && Fire->IsRegistered());
	}
	World->DestroyWorld(false);
	return true;
}
#endif
