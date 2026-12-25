// Authored weather masters follow the surface shader quality tier (issue #2701): the committed
// authored_surface_tiers.json loads as families, the wedding canvas joins the wrapper cache (tier
// refresh and the coverage debug override reach it), and tagged owner MIDs rebase on a tier change.

#include "AcAssetLibrary.h"
#include "AcStaticSnowBindingService.h"
#include "AcSurfaceWeatherService.h"
#include "AcCanvasPavilion.h"
#include "AcTestStreamableDelay.h"
#include "AcTownDecorationAssets.h"
#include "AcTowerHouse.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcBakedTerrainReader.h"
#include "Util/AcManifest.h"

#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcTownDecorationLoadTestHelpers.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAuthoredSurfaceTierTest,
	"Mattekar.SurfaceResponse.AuthoredSurfaceTiers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static UMaterialInterface* TierVariant(const TCHAR* Folder, const TCHAR* Stem, const TCHAR* Tier)
{
	const FString Name = FString::Printf(TEXT("MI_%s_Surface%s"), Stem, Tier);
	return LoadObject<UMaterialInterface>(nullptr,
		*FString::Printf(TEXT("%sSurfaceTiers/%s.%s"), Folder, *Name, *Name));
}

static float ScalarOf(const UMaterialInterface* Material, const TCHAR* Name)
{
	float Value = -1.0f;
	if (Material) { Material->GetScalarParameterValue(FName(Name), Value); }
	return Value;
}

// A town banner's cloth wears a painted MID over its master. The mirror's weather pass wraps it, and that wrapper
// takes the tier and keeps the painting (UAcTownBannerFrameLoadComponent).
static void CheckTownClothTiers(FAutomationTestBase& Test, UAcAssetLibrary& Assets, UAcWorldStreamer& Streamer,
	uint32 Word)
{
	const TCHAR* const Signs = TEXT("/Game/Mattekar/Rendition/WorldArt/Signs/AluvianFrame/");
	UStaticMesh* ClothMesh = LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("%sSM_TownCloth.SM_TownCloth"), Signs));
	if (!Test.TestNotNull(TEXT("town banner cloth"), ClothMesh)) { return; }
	UTexture2D* Painting = UTexture2D::CreateTransient(4, 4);
	UMaterialInstanceDynamic* Paint = UMaterialInstanceDynamic::Create(ClothMesh->GetMaterial(0), &Streamer);
	Paint->SetTextureParameterValue(TEXT("Painting"), Painting);
	Paint->SetScalarParameterValue(TEXT("Founding"), 1.0f);
	UStaticMeshComponent* Cloth = NewObject<UStaticMeshComponent>(&Streamer);
	Cloth->SetStaticMesh(ClothMesh);
	Cloth->SetMaterial(0, Paint);
	const auto CheckCloth = [&Test, Cloth, Painting, Signs](const TCHAR* Tier)
	{
		const UMaterialInstanceDynamic* Worn = Cast<UMaterialInstanceDynamic>(Cloth->GetMaterial(0));
		if (!Test.TestNotNull(TEXT("the cloth wears a wrapper"), Worn)) { return; }
		Test.TestEqual(FString::Printf(TEXT("the cloth follows the %s tier"), Tier), Worn->Parent.Get(),
			TierVariant(Signs, TEXT("TownCloth"), Tier));
		UTexture* Shown = nullptr;
		Worn->GetTextureParameterValue(FName(TEXT("Painting")), Shown);
		Test.TestTrue(FString::Printf(TEXT("the cloth keeps its painting at %s"), Tier), Shown == Painting);
		Test.TestEqual(FString::Printf(TEXT("the cloth keeps its finish at %s"), Tier), ScalarOf(Worn, TEXT("Founding")), 1.0f);
	};
	constexpr uint32 BannerObjectId = 0x8000A001;
	Streamer.ApplySurfaceWeatherMaterials(Cloth, Word, 166.0f / 255.0f, 0, 0, 0, 0, BannerObjectId);
	CheckCloth(TEXT("Off"));
	Assets.SetSurfaceShaderTier(2);
	Streamer.RefreshSurfaceWeatherMaterialsForTier(Cloth);
	CheckCloth(TEXT("High"));
}

bool FAcAuthoredSurfaceTierTest::RunTest(const FString&)
{
	UAcAssetLibrary* Assets = NewObject<UAcAssetLibrary>();
	const int32 CuratedFamilies = 10;
	Assets->LoadSurfaceShaderVariants();
	if (!TestTrue(TEXT("curated surface shader product loads"), Assets->IsSurfaceShaderTierReady())) { return false; }
	// Every listed master must load a valid tier set; a missing or stale MIC drops that master
	// back to its full tier with only a log warning.
	FString Manifest;
	TSharedPtr<FJsonObject> Root;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (!TestTrue(TEXT("authored tier manifest is published"), FFileHelper::LoadFileToString(
			Manifest, *AcUtil::AcAuthoredManifestPath(TEXT("authored_surface_tiers.json")))) ||
		!TestTrue(TEXT("authored tier manifest parses"), FJsonSerializer::Deserialize(
			TJsonReaderFactory<>::Create(Manifest), Root) && Root.IsValid() &&
			Root->TryGetArrayField(TEXT("materials"), Rows)))
	{
		return false;
	}
	TestEqual(TEXT("authored masters stay deferred until resolved"),
		Assets->SurfaceShaderFamilyBases.Num(), CuratedFamilies);
	TestEqual(TEXT("every authored master is indexed for on-demand load"),
		Assets->PendingAuthoredSurfaceTiers.Num(), Rows->Num());

	const TCHAR* const Wedding = AcCanvasPavilion::WeddingAssetRoot;
	UMaterialInterface* Canvas = LoadObject<UMaterialInterface>(nullptr,
		*FString::Printf(TEXT("%sM_Canvas.M_Canvas"), Wedding));
	UMaterialInterface* Building = Cast<UMaterialInterface>(
		AcTownDecorationAssets::ObjectPath(AcTownDecorationAssets::BuildingMasterPath).TryLoad());
	if (!TestNotNull(TEXT("wedding canvas master"), Canvas) || !TestNotNull(TEXT("building master"), Building))
	{
		return false;
	}
	const TCHAR* const Tiers[] = {TEXT("Off"), TEXT("Low"), TEXT("High"), TEXT("Ultra")};
	for (uint8 Tier = 0; Tier < 4; ++Tier)
	{
		Assets->SetSurfaceShaderTier(Tier);
		TestEqual(FString::Printf(TEXT("canvas selects its %s MIC"), Tiers[Tier]),
			Assets->ResolveSurfaceShaderVariant(Canvas), TierVariant(Wedding, TEXT("Canvas"), Tiers[Tier]));
	}
	TestEqual(TEXT("resolving canvas loaded only its own authored family"),
		Assets->SurfaceShaderFamilyBases.Num(), CuratedFamilies + 1);
	Assets->PreloadAllAuthoredSurfaceTierVariants();
	TestEqual(TEXT("every authored master joins the family table"),
		Assets->SurfaceShaderFamilyBases.Num(), CuratedFamilies + Rows->Num());

	// The wedding exterior binds through the wrapper cache, gated by the native shell's wrapper.
	Assets->SetSurfaceShaderTier(2);
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	Streamer->Assets = Assets;
	constexpr uint32 Word = 0x49B8;
	FAcBakedTerrainReader::FAcCoverageEntry Coverage;
	Coverage.RoofBaseM = 237.0f;
	Coverage.bHasHeight = true;
	Streamer->BakedTerrain->WorldCoverageV3.Add(Word, Coverage);
	Streamer->State().CoverageTextureCache.Add(Word, UTexture2D::CreateTransient(4, 4));
	UMaterialInstanceDynamic* NativeWrapper = UMaterialInstanceDynamic::Create(Building, Streamer);
	NativeWrapper->SetScalarParameterValue(TEXT("SurfaceSnowWorldProjection"), 1.0f);
	FAcWeatherMaterialKey NativeKey;
	NativeKey.LandblockWord = Word;
	NativeKey.Source = Building;
	NativeKey.ResponseClass = 178;
	NativeKey.ShaderGeneration = Assets->GetSurfaceShaderGeneration();
	Streamer->SurfaceWeather->RegisterSurfaceWeatherWrapper(NativeKey, *NativeWrapper, *Building);
	// A static placement wears its own per-placement (snow binding) wrapper: keyed like the shared
	// one, kept out of the cache. The native shell the canvas replaces is one of these.
	UMaterialInstanceDynamic* Placement = UMaterialInstanceDynamic::Create(NativeWrapper->Parent, Streamer);
	Placement->CopyMaterialUniformParameters(NativeWrapper);
	Placement->SetScalarParameterValue(TEXT("SurfaceSnowHistoryMode"), 1.0f);
	Streamer->SurfaceWeather->SourceByWrapper.Add(Placement, Building);
	Streamer->SurfaceWeather->KeyByWrapper.Add(Placement, NativeKey);
	UStaticMesh* ShellMesh = NewObject<UStaticMesh>(Streamer);
	ShellMesh->GetStaticMaterials().Add(FStaticMaterial(Building));
	UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Streamer);
	Shell->SetStaticMesh(ShellMesh);
	Shell->SetMaterial(0, Placement);

	UStaticMesh* Mesh = NewObject<UStaticMesh>(Streamer);
	Mesh->GetStaticMaterials().Add(FStaticMaterial(Canvas));
	UStaticMeshComponent* Visual = NewObject<UStaticMeshComponent>(Streamer);
	Visual->SetStaticMesh(Mesh);
	TestNull(TEXT("no native wrapper leaves the canvas as authored (dry)"),
		Streamer->SurfaceWeather->BindAuthoredSurfaceWeather(*Visual, 0, Canvas, AcCanvasPavilion::WeddingExteriorWeather));
	UMaterialInstanceDynamic* Weather = Streamer->SurfaceWeather->BindAuthoredSurfaceWeather(
		*Visual, 0, Placement, AcCanvasPavilion::WeddingExteriorWeather);
	if (!TestNotNull(TEXT("exterior canvas wrapper"), Weather)) { return false; }
	Weather->SetScalarParameterValue(TEXT("CanvasExterior"), 1.0f);
	TestEqual(TEXT("canvas wrapper wears the High tier MIC"), Weather->Parent.Get(),
		TierVariant(Wedding, TEXT("Canvas"), TEXT("High")));
	TestTrue(TEXT("native gate scales the authored cloth strength"),
		FMath::IsNearlyEqual(ScalarOf(Weather, TEXT("SurfaceResponseStrength")),
			178.0f / 255.0f * ScalarOf(Canvas, TEXT("SurfaceResponseStrength")), 1e-4f));
	TestEqual(TEXT("authored wet darkening target kept"),
		ScalarOf(Weather, TEXT("SurfaceWetDarkeningTarget")), ScalarOf(Canvas, TEXT("SurfaceWetDarkeningTarget")));
	TestEqual(TEXT("landblock roof height bound"), ScalarOf(Weather, TEXT("CoverageRoofBaseM")), 237.0f);
	TestEqual(TEXT("a second exterior in the block shares the wrapper"),
		Streamer->SurfaceWeather->BindAuthoredSurfaceWeather(*Visual, 0, NativeWrapper, AcCanvasPavilion::WeddingExteriorWeather),
		Weather);

	// An authored building kit (#2770): every exterior part binds to the native shell's wrapper and
	// enables its response there; the raw finish stays dry, so unbound interior reuse is dry.
	// AttachExterior only resolves an already-loaded set and quietly attaches nothing without it (#8599).
	const TSharedPtr<FStreamableHandle> TowerAssets = LoadTownDecorationForTest(*this,
		AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::TowerHouse), TEXT("the tower house set"));
	if (!TowerAssets)
	{
		return false;
	}
	UMaterialInterface* TowerStone = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Town/TowerHouse/M_stone.M_stone"));
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (TestNotNull(TEXT("tower stone finish"), TowerStone) && TestNotNull(TEXT("preview world"), World))
	{
		TestEqual(TEXT("the raw kit finish is dry until its owner enables it"),
			ScalarOf(TowerStone, TEXT("AuthoredExterior")), 0.0f);
		// Cragstone rebinds an addition under its own identity after AddMesh enables its first wrapper.
		UStaticMesh* ReboundMesh = NewObject<UStaticMesh>(Streamer);
		ReboundMesh->GetStaticMaterials().Add(FStaticMaterial(TowerStone));
		UStaticMeshComponent* ReboundPart = NewObject<UStaticMeshComponent>(Streamer);
		ReboundPart->SetStaticMesh(ReboundMesh);
		TestNull(TEXT("an unbound gated part has no weather wrapper"),
			Streamer->SurfaceWeather->BindAuthoredSurfaceWeather(*ReboundPart, 0, Building, TEXT("CragstoneStructure")));
		TestEqual(TEXT("the unbound part stays dry"), ScalarOf(ReboundPart->GetMaterial(0), TEXT("AuthoredExterior")), 0.0f);
		Streamer->BindAuthoredExteriorWeather(MakeArrayView(&ReboundPart, 1), Placement, TEXT("PresentationAddition"));
		TestEqual(TEXT("the addition initially enables its exterior"),
			ScalarOf(ReboundPart->GetMaterial(0), TEXT("AuthoredExterior")), 1.0f);
		TestEqual(TEXT("an addition takes the snow pattern of the surface it stands with"),
			ScalarOf(ReboundPart->GetMaterial(0), TEXT("SurfaceSnowWorldProjection")), 1.0f);
		UMaterialInstanceDynamic* Rebound = Streamer->SurfaceWeather->BindAuthoredSurfaceWeather(
			*ReboundPart, 0, Placement, TEXT("CragstoneStructure"));
		if (TestNotNull(TEXT("the second owner binds a weather wrapper"), Rebound))
		{
			TestEqual(TEXT("rebinding preserves the exterior enable switch"), ScalarOf(Rebound, TEXT("AuthoredExterior")), 1.0f);
			TestEqual(TEXT("rebinding keeps the native coverage"), ScalarOf(Rebound, TEXT("CoverageRoofBaseM")), 237.0f);
			TestEqual(TEXT("the second owner reuses its cached wrapper"),
				Streamer->SurfaceWeather->BindAuthoredSurfaceWeather(*ReboundPart, 0, Placement, TEXT("CragstoneStructure")), Rebound);
			TestEqual(TEXT("the cached wrapper remains enabled"),
				ScalarOf(ReboundPart->GetMaterial(0), TEXT("AuthoredExterior")), 1.0f);
		}
		TestEqual(TEXT("binding leaves the shared raw finish dry"), ScalarOf(TowerStone, TEXT("AuthoredExterior")), 0.0f);
		AActor* House = World->SpawnActor<AActor>();
		UStaticMeshComponent* TowerShell = NewObject<UStaticMeshComponent>(House);
		House->SetRootComponent(TowerShell);
		TowerShell->SetStaticMesh(ShellMesh);
		TowerShell->RegisterComponent();
		TArray<UStaticMeshComponent*> Parts;
		TestTrue(TEXT("tower exterior attaches"), AcTowerHouse::AttachExterior(*TowerShell, AcTowerHouse::ExteriorId, &Parts));
		TestEqual(TEXT("every exterior part is reported"), Parts.Num(), AcTowerHouse::ExteriorParts().Num());
		Streamer->BindAuthoredExteriorWeather(Parts, Placement, AcTowerHouse::ExteriorWeather);
		int32 StoneSlots = 0;
		for (UStaticMeshComponent* Part : Parts)
		{
			for (int32 Slot = 0; Slot < Part->GetNumMaterials(); ++Slot)
			{
				UMaterialInterface* Finish = Part->GetStaticMesh()->GetMaterial(Slot);
				if (ScalarOf(Finish, TEXT("AuthoredExterior")) < 0.0f)
				{
					TestEqual(TEXT("a finish without the gate stays as authored"), Part->GetMaterial(Slot), Finish);
					continue;
				}
				const UMaterialInstanceDynamic* Bound = Cast<UMaterialInstanceDynamic>(Part->GetMaterial(Slot));
				if (!TestNotNull(TEXT("every gated exterior slot wears a weather wrapper"), Bound)) { continue; }
				TestEqual(TEXT("landblock coverage reaches the kit"), ScalarOf(Bound, TEXT("CoverageRoofBaseM")), 237.0f);
				if (Finish != TowerStone) { continue; }
				++StoneSlots;
				TestEqual(TEXT("the owner enables the exterior response"), ScalarOf(Bound, TEXT("AuthoredExterior")), 1.0f);
				TestEqual(TEXT("the kit wrapper wears the High tier MIC"), Bound->Parent.Get(),
					TierVariant(TEXT("/Game/Mattekar/Rendition/Holtburg/Town/TowerHouse/"), TEXT("stone"), TEXT("High")));
			}
		}
		TestTrue(TEXT("the stone finish was bound"), StoneSlots > 0);

		// A mirrored object's re-wrap (a landblock change) rebuilds a bound part's wrapper from the
		// authored finish; the coverage-bound wrapper keeps the response its owner enabled.
		UStaticMeshComponent* StonePart = nullptr;
		for (UStaticMeshComponent* Part : Parts)
		{
			if (Part->GetNumMaterials() > 0 && Streamer->GetSurfaceWeatherSource(Part->GetMaterial(0)) == TowerStone)
			{
				StonePart = Part;
				break;
			}
		}
		if (TestNotNull(TEXT("a bound stone part"), StonePart))
		{
			UMaterialInterface* Before = StonePart->GetMaterial(0);
			Streamer->ApplySurfaceWeatherMaterials(StonePart, Word, 0.5f, 0, 0, 0, 0, 7);
			UMaterialInterface* After = StonePart->GetMaterial(0);
			TestTrue(TEXT("the re-wrap replaces the owner's wrapper"),
				After != Before && Streamer->GetSurfaceWeatherSource(After) == TowerStone);
			TestEqual(TEXT("the re-wrapped part stays enabled"), ScalarOf(After, TEXT("AuthoredExterior")), 1.0f);
			TestEqual(TEXT("the re-wrapped part keeps its coverage"), ScalarOf(After, TEXT("CoverageRoofBaseM")), 237.0f);
		}
		// A part with no gated finish is left as authored, and binding it is not a failure.
		UStaticMeshComponent* Plain = NewObject<UStaticMeshComponent>(House);
		Plain->SetStaticMesh(ShellMesh);
		Streamer->BindAuthoredExteriorWeather(MakeArrayView(&Plain, 1), Placement, AcTowerHouse::ExteriorWeather);
		TestEqual(TEXT("an ungated part keeps its finish"), Plain->GetMaterial(0), Building);

		// An owner's own MID (a banner, whose per-instance parameters a wrapper cannot sit over) takes
		// the native wrapper's coverage and response directly.
		UMaterialInstanceDynamic* Owned = UMaterialInstanceDynamic::Create(TowerStone, Streamer);
		TestTrue(TEXT("an owned gated MID binds"), Streamer->BindOwnedExteriorWeather(*Owned, Placement));
		TestEqual(TEXT("the owned MID is enabled"), ScalarOf(Owned, TEXT("AuthoredExterior")), 1.0f);
		TestEqual(TEXT("the owned MID carries the landblock coverage"), ScalarOf(Owned, TEXT("CoverageRoofBaseM")), 237.0f);
		const float OwnedStrength = 178.0f / 255.0f * ScalarOf(TowerStone, TEXT("SurfaceResponseStrength"));
		Streamer->BindOwnedExteriorWeather(*Owned, Placement);
		TestTrue(TEXT("rebinding scales the authored strength, not the bound one"),
			FMath::IsNearlyEqual(ScalarOf(Owned, TEXT("SurfaceResponseStrength")), OwnedStrength, 1e-4f));
		TestFalse(TEXT("an ungated MID is not bound"),
			Streamer->BindOwnedExteriorWeather(*UMaterialInstanceDynamic::Create(Building, Streamer), Placement));
		TestFalse(TEXT("no native wrapper leaves the owned MID dry"), Streamer->BindOwnedExteriorWeather(*Owned, Building));

		// A presentation owner's replaced slot (the tavern exterior): a generated detail slot wears a
		// detail-master MID, not a registered wrapper, so the hidden shell's wrapper stands in.
		UMaterialInterface* TavernWall = LoadObject<UMaterialInterface>(nullptr,
			TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/M_Exterior_1.M_Exterior_1"));
		if (TestNotNull(TEXT("tavern exterior wall finish"), TavernWall))
		{
			TowerShell->ComponentTags.Add(TEXT("HoltburgBuildingShell"));
			TowerShell->SetMaterial(0, Placement);
			UStaticMeshComponent* DetailSlot = NewObject<UStaticMeshComponent>(House);
			House->AddInstanceComponent(DetailSlot);
			DetailSlot->SetStaticMesh(ShellMesh);
			DetailSlot->RegisterComponent();
			DetailSlot->SetMaterial(0, TavernWall);
			UMaterialInstanceDynamic* DetailMaster = UMaterialInstanceDynamic::Create(Building, Streamer);
			const UMaterialInstanceDynamic* Wall = Streamer->BindPresentationSurfaceWeather(*DetailSlot, 0, DetailMaster);
			if (TestNotNull(TEXT("the shell's wrapper stands in for a detail slot"), Wall))
			{
				TestEqual(TEXT("the presentation surface enables its exterior response"),
					ScalarOf(Wall, TEXT("AuthoredExterior")), 1.0f);
				TestEqual(TEXT("the wrapper reports the surface it stands for"),
					Streamer->GetSurfaceWeatherSource(Wall), TavernWall);
				TestEqual(TEXT("the slot wears the wrapper"), DetailSlot->GetMaterial(0), static_cast<UMaterialInterface*>(
					const_cast<UMaterialInstanceDynamic*>(Wall)));
			}
			// The remastered open sand ramp is exposed even though its native env-cell
			// wrapper has zero response. The override belongs to its presentation key.
			FAcWeatherMaterialKey DryKey = NativeKey;
			DryKey.ResponseClass = 0;
			UMaterialInstanceDynamic* DryNative = UMaterialInstanceDynamic::Create(Building, Streamer);
			Streamer->SurfaceWeather->RegisterSurfaceWeatherWrapper(DryKey, *DryNative, *Building);
			DetailSlot->SetMaterial(0, TowerStone);
			DetailSlot->ComponentTags.Add(TEXT("MattekarSandEntranceExposedRamp"));
			UMaterialInstanceDynamic* Ramp = Streamer->BindPresentationSurfaceWeather(*DetailSlot, 0, DryNative);
			if (TestNotNull(TEXT("exposed ramp gets a weather wrapper"), Ramp))
			{
				const uint8 SceneResponse = static_cast<uint8>(FMath::RoundToInt(UAcWorldStreamer::DefaultObjectWeatherResponseStrength * 255.0f));
				TestEqual(TEXT("ramp matches the adjoining scene object's response"), ScalarOf(Ramp, TEXT("SurfaceResponseStrength")), SceneResponse / 255.0f * ScalarOf(TowerStone, TEXT("SurfaceResponseStrength")));
				FAcWeatherMaterialKey RampKey;
				TestTrue(TEXT("ramp response is represented in the rebuildable cache key"), Streamer->GetSurfaceWeatherKey(Ramp, RampKey) && RampKey.ResponseClass == SceneResponse);
			}
			TestEqual(TEXT("native response stays dry for Classic"), Streamer->SurfaceWeather->KeyByWrapper.FindChecked(DryNative).ResponseClass, static_cast<uint8>(0));
			DetailSlot->ComponentTags.Remove(TEXT("MattekarSandEntranceExposedRamp"));
			DetailSlot->SetMaterial(0, Building);
			TestNull(TEXT("a finish without the exterior gate is never wrapped here"),
				Streamer->BindPresentationSurfaceWeather(*DetailSlot, 0, Placement));

			// The presentation owner keeps its wrapper as its own surface, even after the streamer
			// retires it (a tier change it could not refresh under a fade), and restores the native slot.
			AActor* Shop = World->SpawnActor<AActor>();
			UStaticMeshComponent* Front = NewObject<UStaticMeshComponent>(Shop);
			Shop->SetRootComponent(Front);
			Front->SetStaticMesh(ShellMesh);
			Front->RegisterComponent();
			Front->SetMaterial(0, Placement);
			UAcHoltburgPresentationComponent::AddSurface(*Front, 0, TavernWall);
			UAcHoltburgPresentationComponent* Owner = Shop->FindComponentByClass<UAcHoltburgPresentationComponent>();
			if (TestNotNull(TEXT("material-only presentation owner"), Owner))
			{
				Owner->Streamer = Streamer;
				Owner->InstallSurface(0);
				Owner->bApplied = true;
				UMaterialInterface* Installed = Front->GetMaterial(0);
				TestTrue(TEXT("the owner installs its finish inside a weather wrapper"),
					Installed != TavernWall && Streamer->GetSurfaceWeatherSource(Installed) == TavernWall);
				TestTrue(TEXT("the installed wrapper is current"), Streamer->IsCurrentSurfaceWeather(Installed));
				Streamer->SurfaceWeather->SourceByWrapper.Remove(Installed);
				Streamer->SurfaceWeather->KeyByWrapper.Remove(Installed);
				TestTrue(TEXT("a retired wrapper is still the owner's surface"), Owner->IsOwnWeather(0, Installed));
				TestEqual(TEXT("the owner holds its wrapper itself, not only the streamer"),
					Owner->InstalledWeather[0].Get(), Installed);
				TestFalse(TEXT("a retired wrapper is not current"), Streamer->IsCurrentSurfaceWeather(Installed));
				Owner->Restore();
				TestEqual(TEXT("restore puts the native wrapper back"), Front->GetMaterial(0),
					static_cast<UMaterialInterface*>(Placement));
			}
		}
		World->DestroyWorld(false);
	}

	IConsoleVariable* OpenObjects = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.weather.surface.DebugOpenObjects"));
	if (TestNotNull(TEXT("open-objects debug override"), OpenObjects))
	{
		const int32 Previous = OpenObjects->GetInt();
		OpenObjects->Set(1, ECVF_SetByConsole);
		Streamer->SurfaceWeather->RefreshSurfaceWeatherDebugOverrides(*Streamer->BakedTerrain);
		TestEqual(TEXT("debug override reaches the resident canvas"),
			ScalarOf(Visual->GetMaterial(0), TEXT("CoverageHasHeight")), 0.0f);
		TestEqual(TEXT("debug override reaches a per-placement wrapper"),
			ScalarOf(Shell->GetMaterial(0), TEXT("CoverageHasHeight")), 0.0f);
		OpenObjects->Set(0, ECVF_SetByConsole);
		Streamer->SurfaceWeather->RefreshSurfaceWeatherDebugOverrides(*Streamer->BakedTerrain);
		TestEqual(TEXT("clearing it restores the coverage gate"),
			ScalarOf(Visual->GetMaterial(0), TEXT("CoverageHasHeight")), 1.0f);
		OpenObjects->Set(Previous, ECVF_SetByConsole);
	}

	// A tagged owner's own MID (Holtburg building detail) and an untagged one.
	UStaticMesh* DetailMesh = NewObject<UStaticMesh>(Streamer);
	DetailMesh->GetStaticMaterials().Add(FStaticMaterial(Building));
	UStaticMeshComponent* Owned = NewObject<UStaticMeshComponent>(Streamer);
	Owned->SetStaticMesh(DetailMesh);
	Owned->ComponentTags.Add(AcSurfaceTier::OwnedMaterialsTag);
	UMaterialInstanceDynamic* OwnedMaterial =
		UMaterialInstanceDynamic::Create(Streamer->ResolveHoltburgDetailMaterial(), Streamer);
	OwnedMaterial->SetScalarParameterValue(TEXT("BuildingRole"), 4.0f);
	Owned->SetMaterial(0, OwnedMaterial);
	UStaticMeshComponent* Unowned = NewObject<UStaticMeshComponent>(Streamer);
	Unowned->SetStaticMesh(DetailMesh);
	UMaterialInstanceDynamic* UnownedMaterial = UMaterialInstanceDynamic::Create(Building, Streamer);
	Unowned->SetMaterial(0, UnownedMaterial);
	TestEqual(TEXT("detail MIDs are built from the tier MIC"), OwnedMaterial->Parent.Get(),
		TierVariant(TEXT("/Game/Mattekar/RuntimeContent/"), TEXT("AcHoltburgBuilding"), TEXT("High")));

	// An owner that covers a slot keeps the wrapper it set aside (the banner) and its key.
	FAcWeatherMaterialKey SetAsideKey;
	TestTrue(TEXT("a current wrapper reports its key"), Streamer->GetSurfaceWeatherKey(NativeWrapper, SetAsideKey));
	TestNull(TEXT("a current set-aside wrapper needs no rebuild"),
		Streamer->RefreshSetAsideSurfaceWeather(*NativeWrapper, SetAsideKey));
	Assets->SetSurfaceShaderTier(0);
	for (UStaticMeshComponent* Component : {Visual, Owned, Unowned, Shell})
	{
		Streamer->RefreshSurfaceWeatherMaterialsForTier(Component);
	}
	Streamer->PurgeStaleSurfaceWeatherGenerations(Assets->GetSurfaceShaderGeneration());
	if (UMaterialInstanceDynamic* SetAside = Streamer->RefreshSetAsideSurfaceWeather(*NativeWrapper, SetAsideKey);
		TestNotNull(TEXT("a set-aside wrapper rebuilds after a tier change"), SetAside))
	{
		TestEqual(TEXT("the rebuilt set-aside wrapper follows the Off tier"), SetAside->Parent.Get(),
			TierVariant(TEXT("/Game/Mattekar/RuntimeContent/"), TEXT("AcHoltburgBuilding"), TEXT("Off")));
		TestTrue(TEXT("the rebuilt wrapper is current"), Streamer->IsCurrentSurfaceWeather(SetAside));
	}
	UMaterialInstanceDynamic* PlacementOff = Cast<UMaterialInstanceDynamic>(Shell->GetMaterial(0));
	if (TestNotNull(TEXT("placement stays a wrapper after a tier change"), PlacementOff))
	{
		TestTrue(TEXT("placement is rebuilt alone, not swapped for the shared wrapper"),
			PlacementOff != Placement && !Streamer->SurfaceWeather->MIDCache.FindKey(PlacementOff));
		TestEqual(TEXT("placement follows the Off tier"), PlacementOff->Parent.Get(),
			TierVariant(TEXT("/Game/Mattekar/RuntimeContent/"), TEXT("AcHoltburgBuilding"), TEXT("Off")));
		TestEqual(TEXT("placement keeps its snow history mode"), ScalarOf(PlacementOff, TEXT("SurfaceSnowHistoryMode")), 1.0f);
		TestTrue(TEXT("the purge keeps the rebuilt placement keyed"),
			Streamer->SurfaceWeather->KeyByWrapper.Contains(PlacementOff));
	}
	const UMaterialInstanceDynamic* CanvasOff = Cast<UMaterialInstanceDynamic>(Visual->GetMaterial(0));
	if (TestNotNull(TEXT("canvas stays a wrapper after a tier change"), CanvasOff))
	{
		TestEqual(TEXT("canvas follows the Off tier"), CanvasOff->Parent.Get(),
			TierVariant(Wedding, TEXT("Canvas"), TEXT("Off")));
		TestEqual(TEXT("exterior mask survives the tier change"), ScalarOf(CanvasOff, TEXT("CanvasExterior")), 1.0f);
		TestEqual(TEXT("coverage survives the tier change"), ScalarOf(CanvasOff, TEXT("CoverageRoofBaseM")), 237.0f);
	}
	const UMaterialInstanceDynamic* OwnedOff = Cast<UMaterialInstanceDynamic>(Owned->GetMaterial(0));
	if (TestNotNull(TEXT("owned slot stays dynamic"), OwnedOff))
	{
		TestEqual(TEXT("tagged owner MID follows the Off tier"), OwnedOff->Parent.Get(),
			TierVariant(TEXT("/Game/Mattekar/RuntimeContent/"), TEXT("AcHoltburgBuilding"), TEXT("Off")));
		TestEqual(TEXT("owner parameters survive the rebase"), ScalarOf(OwnedOff, TEXT("BuildingRole")), 4.0f);
	}
	TestEqual(TEXT("an untagged component's own MID is left to its owner"),
		Unowned->GetMaterial(0), static_cast<UMaterialInterface*>(UnownedMaterial));

	CheckTownClothTiers(*this, *Assets, *Streamer, Word);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAuthoredSurfaceTierAsyncTest,
	"Mattekar.SurfaceResponse.AuthoredSurfaceTiersAsync",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAuthoredSurfaceTierAsyncTest::RunTest(const FString&)
{
	const FNoStreamableDelegateDelay NoDelay;
	UAcAssetLibrary* Assets = NewObject<UAcAssetLibrary>();
	Assets->SetAsyncAuthoredSurfaceTiersEnabled(true);
	Assets->LoadSurfaceShaderVariants();
	if (!TestTrue(TEXT("curated surface shader product loads"), Assets->IsSurfaceShaderTierReady())) { return false; }
	Assets->SetSurfaceShaderTier(1);

	const TCHAR* const Wedding = AcCanvasPavilion::WeddingAssetRoot;
	UMaterialInterface* Canvas = LoadObject<UMaterialInterface>(nullptr,
		*FString::Printf(TEXT("%sM_Canvas.M_Canvas"), Wedding));
	UMaterialInterface* Unrelated = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentOpaque.M_RuntimeContentOpaque"));
	if (!TestNotNull(TEXT("wedding canvas master"), Canvas) || !TestNotNull(TEXT("unrelated master"), Unrelated))
	{
		return false;
	}

	// Simulate an async tier load by exercising the Resolve -> fallback -> flush -> selective-refresh flow.
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("preview world"), World)) { return false; }
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	Streamer->Assets = Assets;
	Assets->OnAuthoredSurfaceTierFamiliesReady.AddUObject(
		Streamer, &UAcWorldStreamer::RefreshAuthoredSurfaceTierFamilies);

	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMesh* Mesh = NewObject<UStaticMesh>(Actor);
	Mesh->GetStaticMaterials().Add(FStaticMaterial(Canvas));
	Mesh->GetStaticMaterials().Add(FStaticMaterial(Unrelated));
	UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Component);
	Component->SetStaticMesh(Mesh);
	Component->RegisterComponent();
	Streamer->State().SceneActors.FindOrAdd(0x49B8).Add(Actor);

	const uint64 GenBefore = Assets->GetAuthoredSurfaceMaterialGeneration();
	// First resolve kicks the async load (or binds immediately if the 4 tier MICs were already resident in this process).
	Streamer->ApplySurfaceWeatherMaterials(Component, 0x49B8);
	UMaterialInstanceDynamic* UnrelatedBefore = Cast<UMaterialInstanceDynamic>(Component->GetMaterial(1));
	if (!TestNotNull(TEXT("unrelated slot has a weather wrapper"), UnrelatedBefore))
	{
		World->DestroyWorld(false);
		return false;
	}

	// Drain any in-flight async load and flush ready families. No frame passes here to deliver a finished load, so
	// this only worked while an earlier test had loaded the tiers.
	const double Deadline = FPlatformTime::Seconds() + 10.0;
	while (Assets->HasPendingAsyncAuthoredSurfaceTiers() && FPlatformTime::Seconds() < Deadline)
	{
		ProcessAsyncLoading(true, false, 0.05);
		Assets->FlushReadyAsyncAuthoredSurfaceTiers(true);
	}
	TestFalse(TEXT("async authored tier loads drain cleanly"), Assets->HasPendingAsyncAuthoredSurfaceTiers());

	UMaterialInterface* ExpectedLow = TierVariant(Wedding, TEXT("Canvas"), TEXT("Low"));
	TestEqual(TEXT("canvas resolves to its Low tier MIC after async load"),
		Assets->ResolveSurfaceShaderVariant(Canvas), ExpectedLow);
	TestEqual(TEXT("ResolveSurfaceShaderMaterial returns Low tier MIC after async load"),
		Assets->ResolveSurfaceShaderMaterial(Canvas), ExpectedLow);
	const UMaterialInstanceDynamic* CanvasAfter = Cast<UMaterialInstanceDynamic>(Component->GetMaterial(0));
	if (TestNotNull(TEXT("canvas slot keeps a weather wrapper"), CanvasAfter))
	{
		TestEqual(TEXT("canvas weather wrapper upgrades to its Low tier MIC"), CanvasAfter->Parent.Get(), ExpectedLow);
	}
	TestEqual(TEXT("unrelated wrapper is untouched by selective refresh"),
		Component->GetMaterial(1), static_cast<UMaterialInterface*>(UnrelatedBefore));
	TestTrue(TEXT("authored material generation never goes backwards"),
		Assets->GetAuthoredSurfaceMaterialGeneration() >= GenBefore);

	// A per-placement snow wrapper built directly over an unkeyed authored finish (AddStaticSnowMaterials)
	// carries a source mapping without a weather key. Selective authored refresh and later tier changes
	// must both rebuild it onto the resolved tier MIC, preserve snow history, update the snow binding,
	// and keep its source mapping intact.
	AActor* SnowActor = World->SpawnActor<AActor>();
	UStaticMesh* SnowMesh = NewObject<UStaticMesh>(SnowActor);
	SnowMesh->GetStaticMaterials().Add(FStaticMaterial(Canvas));
	UStaticMeshComponent* SnowComponent = NewObject<UStaticMeshComponent>(SnowActor);
	SnowActor->SetRootComponent(SnowComponent);
	SnowComponent->SetStaticMesh(SnowMesh);
	SnowComponent->RegisterComponent();
	Streamer->State().SceneActors.FindOrAdd(0x49B8).Add(SnowActor);

	constexpr uint64 SnowBindingKey = (static_cast<uint64>(0x49B8) << 32) | 1ULL;
	FAcStaticSnowBinding& SnowBinding = Streamer->StaticSnow->Bindings.Add(SnowBindingKey);
	SnowBinding.Component = SnowComponent;
	SnowBinding.History = 0.75f;
	SnowBinding.Mode = 1;
	Streamer->AddStaticSnowMaterials(*SnowComponent, SnowBinding);
	UMaterialInstanceDynamic* SnowBefore = Cast<UMaterialInstanceDynamic>(SnowComponent->GetMaterial(0));
	if (TestNotNull(TEXT("keyless per-placement snow wrapper is created"), SnowBefore))
	{
		TestEqual(TEXT("keyless snow wrapper initially parents the raw base"), SnowBefore->Parent.Get(), Canvas);
		TestEqual(TEXT("keyless snow wrapper records its source"),
			Streamer->GetSurfaceWeatherSource(SnowBefore), Canvas);
		TestFalse(TEXT("keyless snow wrapper has no weather key"),
			Streamer->SurfaceWeather->KeyByWrapper.Contains(SnowBefore));

		TSet<const UMaterialInterface*> LoadedCanvas;
		LoadedCanvas.Add(Canvas);
		Streamer->RefreshAuthoredSurfaceTierFamilies(LoadedCanvas);

		const UMaterialInstanceDynamic* SnowAfter = Cast<UMaterialInstanceDynamic>(SnowComponent->GetMaterial(0));
		if (TestNotNull(TEXT("keyless snow wrapper remains dynamic after selective refresh"), SnowAfter))
		{
			TestTrue(TEXT("selective refresh replaces the keyless snow wrapper"), SnowAfter != SnowBefore);
			TestEqual(TEXT("keyless snow wrapper upgrades to Low tier MIC"), SnowAfter->Parent.Get(), ExpectedLow);
			TestTrue(TEXT("keyless snow wrapper preserves snow history"),
				FMath::IsNearlyEqual(ScalarOf(SnowAfter, TEXT("SurfaceSnowHistory")), 0.75f, 1e-4f));
			TestEqual(TEXT("keyless snow wrapper preserves snow history mode"),
				ScalarOf(SnowAfter, TEXT("SurfaceSnowHistoryMode")), 1.0f);
			TestEqual(TEXT("keyless snow wrapper keeps its source mapping"),
				Streamer->GetSurfaceWeatherSource(SnowAfter), Canvas);
			TestNull(TEXT("stale keyless wrapper source mapping is removed"),
				Streamer->GetSurfaceWeatherSource(SnowBefore));
			TestTrue(TEXT("snow binding references the rebuilt MID"),
				SnowBinding.MaterialInstances.Num() == 1 && SnowBinding.MaterialInstances[0].Get() == SnowAfter);
		}

		// Subsequent full tier change also reaches the rebuilt keyless snow wrapper and keeps its source.
		Assets->SetSurfaceShaderTier(0);
		Streamer->RefreshSurfaceShaderTier(0, Assets->GetSurfaceShaderGeneration());
		const UMaterialInstanceDynamic* SnowOff = Cast<UMaterialInstanceDynamic>(SnowComponent->GetMaterial(0));
		UMaterialInterface* ExpectedOff = TierVariant(Wedding, TEXT("Canvas"), TEXT("Off"));
		if (TestNotNull(TEXT("keyless snow wrapper survives a subsequent full tier change"), SnowOff))
		{
			TestEqual(TEXT("keyless snow wrapper follows Off tier"), SnowOff->Parent.Get(), ExpectedOff);
			TestTrue(TEXT("keyless snow wrapper preserves snow history across full tier change"),
				FMath::IsNearlyEqual(ScalarOf(SnowOff, TEXT("SurfaceSnowHistory")), 0.75f, 1e-4f));
			TestEqual(TEXT("keyless snow wrapper retains its source after purge"),
				Streamer->GetSurfaceWeatherSource(SnowOff), Canvas);
		}
	}

	Assets->OnAuthoredSurfaceTierFamiliesReady.RemoveAll(Streamer);
	World->DestroyWorld(false);
	return true;
}
#endif
