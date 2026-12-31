// Issue #2770: every lit world master composes the weather stage with its tier gates or declares an
// exemption on the asset, and every tier-gated master resolves to its own tier MIC at runtime. The
// sweep loads the real content, so it also catches assets saved before the rule or around its checks.

#include "AcWorldMaterialWeather.h"
#include "AcAssetLibrary.h"
#include "AcSurfaceMaterialGeneratorLibrary.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionStaticSwitchParameter.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldMaterialWeatherSweepTest,
	"Mattekar.SurfaceResponse.WorldMaterialWeather",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldMaterialWeatherSweepTest::RunTest(const FString&)
{
	// The rule on a throwaway lit opaque master.
	const TCHAR* const WorldPath = TEXT("/Game/Mattekar/Rendition/Probe/M_Probe");
	UMaterial* Probe = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	TestFalse(TEXT("a bare lit world master is refused"), AcWorldMaterialWeather::Check(*Probe, WorldPath).IsEmpty());
	TestTrue(TEXT("outside the content roots the rule does not apply"),
		AcWorldMaterialWeather::Check(*Probe, TEXT("/Game/Elsewhere/M_Probe")).IsEmpty());
	TestFalse(TEXT("a malformed reason is rejected"), UAcWorldMaterialWeatherLibrary::SetWeatherExemption(Probe, TEXT("Interior")));
	TestTrue(TEXT("a reasoned exemption is accepted"), UAcWorldMaterialWeatherLibrary::SetWeatherExemption(Probe, TEXT("interior")));
	TestTrue(TEXT("an exempt master passes"), AcWorldMaterialWeather::Check(*Probe, WorldPath).IsEmpty());
	TestTrue(TEXT("the exemption clears"), UAcWorldMaterialWeatherLibrary::ClearWeatherExemption(Probe));
	Probe->BlendMode = BLEND_Translucent;
	TestTrue(TEXT("translucent masters are out of scope"), AcWorldMaterialWeather::Check(*Probe, WorldPath).IsEmpty());

	// The stage must reach the shading, and only through a SurfaceTierEnabled gate.
	auto Expression = [](UMaterial* Material, UClass* Class) {
		return UMaterialEditingLibrary::CreateMaterialExpression(Material, Class);
	};
	auto Switch = [&Expression](UMaterial* Material, const TCHAR* Name, UMaterialExpression* Enabled) {
		auto* Gate = CastChecked<UMaterialExpressionStaticSwitchParameter>(
			Expression(Material, UMaterialExpressionStaticSwitchParameter::StaticClass()));
		Gate->ParameterName = Name;
		Gate->A.Connect(0, Enabled);
		Gate->B.Connect(0, Expression(Material, UMaterialExpressionConstant::StaticClass()));
		return Gate;
	};
	UMaterial* Staged = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	auto* Strength = CastChecked<UMaterialExpressionScalarParameter>(
		Expression(Staged, UMaterialExpressionScalarParameter::StaticClass()));
	Strength->ParameterName = TEXT("SurfaceResponseStrength");
	auto Recheck = [&]() {
		Staged->UpdateCachedExpressionData();
		return AcWorldMaterialWeather::Check(*Staged, WorldPath);
	};
	TestTrue(TEXT("a stage that drives nothing is refused"), Recheck().Contains(TEXT("reaches none")));
	Staged->GetEditorOnlyData()->Roughness.Connect(0, Strength);
	TestTrue(TEXT("an ungated stage is refused"), Recheck().Contains(TEXT("without passing a SurfaceTierEnabled")));
	Staged->GetEditorOnlyData()->Roughness.Connect(0, Switch(Staged, TEXT("SurfaceTierEnabled"), Strength));
	TestTrue(TEXT("a gated stage still needs SurfaceTierHigh"), Recheck().Contains(TEXT("SurfaceTierHigh")));
	Staged->GetEditorOnlyData()->Specular.Connect(0, Switch(Staged, TEXT("SurfaceTierHigh"),
		Expression(Staged, UMaterialExpressionConstant::StaticClass())));
	TestTrue(TEXT("a SurfaceTierHigh gate off the stage does not count"), Recheck().Contains(TEXT("SurfaceTierHigh")));
	auto* LowOnly = CastChecked<UMaterialExpressionStaticSwitchParameter>(
		Expression(Staged, UMaterialExpressionStaticSwitchParameter::StaticClass()));
	LowOnly->ParameterName = TEXT("SurfaceTierHigh");
	LowOnly->A.Connect(0, Expression(Staged, UMaterialExpressionConstant::StaticClass()));
	LowOnly->B.Connect(0, Strength);
	Staged->GetEditorOnlyData()->Roughness.Connect(0, Switch(Staged, TEXT("SurfaceTierEnabled"), LowOnly));
	TestTrue(TEXT("a stage only on SurfaceTierHigh's disabled pin does not count"),
		Recheck().Contains(TEXT("SurfaceTierHigh")));
	Staged->GetEditorOnlyData()->Roughness.Connect(0, Switch(Staged, TEXT("SurfaceTierEnabled"),
		Switch(Staged, TEXT("SurfaceTierHigh"), Strength)));
	TestTrue(TEXT("a stage behind both gates passes"), Recheck().IsEmpty());
	TestTrue(TEXT("an exemption beside a live stage is stale"),
		UAcWorldMaterialWeatherLibrary::SetWeatherExemption(Staged, TEXT("interior")) &&
		Recheck().Contains(TEXT("stale")));

	UAcAssetLibrary* Assets = NewObject<UAcAssetLibrary>();
	Assets->LoadSurfaceShaderVariants();
	if (!TestTrue(TEXT("curated surface shader product loads"), Assets->IsSurfaceShaderTierReady())) { return false; }
	Assets->SetSurfaceShaderTier(1);

	FARFilter Filter;
	Filter.PackagePaths = {TEXT("/Game/Mattekar/Rendition"), TEXT("/Game/Mattekar/RuntimeContent")};
	Filter.bRecursivePaths = true;
	Filter.ClassPaths.Add(UMaterial::StaticClass()->GetClassPathName());
	TArray<FAssetData> Found;
	FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().GetAssets(Filter, Found);
	int32 InScope = 0;
	int32 Gated = 0;
	int32 Pending = 0;
	for (const FAssetData& Data : Found)
	{
		UMaterial* Material = Cast<UMaterial>(Data.GetAsset());
		const FString Package = Data.PackageName.ToString();
		if (!Material) { continue; }
		// The weather rule covers lit opaque and masked masters. A tier-gated master of any blend mode
		// needs its set: a translucent one passes the save hook by (#9185).
		if (AcWorldMaterialWeather::IsInScope(*Material, Package))
		{
			++InScope;
			if (const FString Problem = AcWorldMaterialWeather::Check(*Material, Package); !Problem.IsEmpty())
			{
				AddError(Problem);
				continue;
			}
			Pending += AcWorldMaterialWeather::GetExemption(*Material) == TEXT("Exempt:pending-backfill") ? 1 : 0;
		}
		if (!AcWorldMaterialWeather::HasTierGates(*Material)) { continue; }
		++Gated;
		const UMaterialInstanceConstant* Tier =
			Cast<UMaterialInstanceConstant>(Assets->ResolveSurfaceShaderVariant(Material));
		if (!Tier || Tier->Parent != Material)
		{
			AddError(FString::Printf(TEXT("%s is tier-gated but has no valid tier MIC set in the published "
				"manifests; run ue/Tools/authored_surface_tiers.py."), *Package));
		}
	}
	TestTrue(TEXT("the sweep found world masters"), InScope > 0 && Gated > 0);
	AddInfo(FString::Printf(TEXT("%d lit world masters, %d tier-gated masters, %d still pending-backfill"),
		InScope, Gated, Pending));
	return true;
}

// Issue #8229: the fern importer rewired the composed film's dry colour to its leaf tissue, and the
// Off tier kept drawing the vertex colour the gate was made over (white fronds).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVegetationOffTierDryShadingTest,
	"Mattekar.SurfaceResponse.VegetationOffTierDryShading",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVegetationOffTierDryShadingTest::RunTest(const FString&)
{
	const TCHAR* const WorldPath = TEXT("/Game/Mattekar/Rendition/Probe/M_Fern");
	UMaterial* Fern = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	auto Constant = [Fern](float Value) {
		auto* Node = CastChecked<UMaterialExpressionConstant>(
			UMaterialEditingLibrary::CreateMaterialExpression(Fern, UMaterialExpressionConstant::StaticClass()));
		Node->R = Value;
		return Node;
	};
	UMaterialEditorOnlyData* Data = Fern->GetEditorOnlyData();
	Data->BaseColor.Connect(0, Constant(1.0f));
	Data->Roughness.Connect(0, Constant(0.5f));
	Data->Specular.Connect(0, Constant(0.5f));
	if (!TestTrue(TEXT("the film composes"), UAcSurfaceMaterialGeneratorLibrary::ComposeVegetationWeather(Fern, true,
		false, true)))
	{
		return false;
	}
	auto Recheck = [&]() {
		Fern->UpdateCachedExpressionData();
		return AcWorldMaterialWeather::Check(*Fern, WorldPath);
	};
	TestTrue(TEXT("a freshly composed film passes"), Recheck().IsEmpty());

	UMaterialExpressionCustom* Film = nullptr;
	for (UMaterialExpression* Expression : Fern->GetExpressions())
	{
		auto* Custom = Cast<UMaterialExpressionCustom>(Expression);
		Film = Custom && Custom->Description == TEXT("Vegetation moving water film") ? Custom : Film;
	}
	if (!TestNotNull(TEXT("the film node"), Film)) { return false; }
	UMaterialExpression* Tissue = Constant(0.2f);
	Film->Inputs.FindByPredicate([](const FCustomInput& Pin) { return Pin.InputName == TEXT("DryColor"); })
		->Input.Connect(0, Tissue);
	TestTrue(TEXT("a dry colour rewired after composing is refused"), Recheck().Contains(TEXT("DryColor")));

	TestTrue(TEXT("composing again"), UAcSurfaceMaterialGeneratorLibrary::AddVegetationTierGates(Fern));
	TestTrue(TEXT("composing again points the Off tier at the new dry colour"), Recheck().IsEmpty());
	bool bOffReadsTissue = false;
	for (UMaterialExpression* Expression : Fern->GetExpressions())
	{
		const auto* Gate = Cast<UMaterialExpressionStaticSwitchParameter>(Expression);
		bOffReadsTissue |= Gate && Gate->ParameterName == TEXT("SurfaceTierEnabled") && Gate->B.Expression == Tissue;
	}
	TestTrue(TEXT("the Off pin reads the tissue"), bOffReadsTissue);

	// The same source read through a different channel mask shades differently too.
	FExpressionInput& DryRoughness = Film->Inputs.FindByPredicate([](const FCustomInput& Pin) {
		return Pin.InputName == TEXT("DryRoughness");
	})->Input;
	DryRoughness.SetMask(1, 0, 1, 0, 0);
	TestTrue(TEXT("a dry input remasked after composing is refused"), Recheck().Contains(TEXT("DryRoughness")));
	TestTrue(TEXT("composing again after the remask"), UAcSurfaceMaterialGeneratorLibrary::AddVegetationTierGates(Fern));
	TestTrue(TEXT("composing again follows the new mask"), Recheck().IsEmpty());
	return true;
}

#endif
