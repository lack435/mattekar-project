#include "AcHoltburgShaderGuard.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcHoltburgPreviewLibrary.h"
#include "MaterialDomain.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionQualitySwitch.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MaterialShaderQualitySettings.h"
#include "MaterialShared.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "RHI.h"
#include "SceneTypes.h"
#include "ShaderPlatformQualitySettings.h"
#include "Templates/UnrealTemplate.h"
#include "UnrealEngine.h"
#include "UObject/Package.h"

// #9019: the guard checked only the active quality, so a master broken at another one was published.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShaderGuardQualityTest, "Mattekar.Materials.ShaderGuardChecksEveryQuality",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A UI-domain master (few shaders) whose colour is a constant, or a quality switch with SwitchedInput at Quality.
static UMaterial* MakeGuardMaster(UMaterialExpression* (*MakeSwitched)(UMaterial&), EMaterialQualityLevel::Type Quality)
{
	UMaterial* Master = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	Master->MaterialDomain = MD_UI;
	UMaterialExpression* Colour =
		UMaterialEditingLibrary::CreateMaterialExpression(Master, UMaterialExpressionConstant3Vector::StaticClass());
	if (MakeSwitched)
	{
		UMaterialExpressionQualitySwitch* Switch = CastChecked<UMaterialExpressionQualitySwitch>(
			UMaterialEditingLibrary::CreateMaterialExpression(Master, UMaterialExpressionQualitySwitch::StaticClass()));
		Switch->Default.Connect(0, Colour);
		Switch->Inputs[Quality].Connect(0, MakeSwitched(*Master));
		Colour = Switch;
	}
	Master->GetEditorOnlyData()->EmissiveColor.Connect(0, Colour);
	// Not RecompileMaterial: it reads texture streaming data, which a run without a renderer lacks.
	Master->PreEditChange(nullptr);
	Master->PostEditChange();
	return Master;
}

static UMaterialExpression* MakeCustomColour(UMaterial& Master, const TCHAR* Code)
{
	UMaterialExpressionCustom* Custom = CastChecked<UMaterialExpressionCustom>(
		UMaterialEditingLibrary::CreateMaterialExpression(&Master, UMaterialExpressionCustom::StaticClass()));
	Custom->OutputType = CMOT_Float3;
	Custom->Code = Code;
	return Custom;
}

static UMaterialInstanceConstant* MakeStaticInstance(UMaterial& Master)
{
	UMaterialInstanceConstant* Instance = NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient);
	Instance->SetParentEditorOnly(&Master);
	Instance->BasePropertyOverrides.bOverride_BlendMode = true;
	Instance->BasePropertyOverrides.BlendMode = BLEND_Translucent;
	Instance->UpdateStaticPermutation();
	return Instance;
}

bool FAcShaderGuardQualityTest::RunTest(const FString&)
{
	const EMaterialQualityLevel::Type ActiveQuality = GetCachedScalabilityCVars().MaterialQualityLevel;
	const EMaterialQualityLevel::Type Inactive =
		ActiveQuality == EMaterialQualityLevel::Low ? EMaterialQualityLevel::High : EMaterialQualityLevel::Low;
	// A headless run holds no active resource: the guard refuses there, so check the qualities behind it.
	const auto Verify = [](UMaterialInterface* Material)
	{
		return FApp::CanEverRender() ? UAcHoltburgPreviewLibrary::VerifyMaterialShaderMaps(Material)
			: AcHoltburgShaderGuard::CheckQualities(*Material, nullptr);
	};
	const auto TestPasses = [this, &Verify](const TCHAR* What, UMaterialInterface* Material)
	{
		const TArray<FString> Problems = Verify(Material);
		TestTrue(FString::Printf(TEXT("%s passes (%s)"), What, *FString::Join(Problems, TEXT("; "))), Problems.IsEmpty());
	};
	const auto TestFails = [this, Inactive, &Verify](const TCHAR* What, UMaterialInterface* Material)
	{
		const TArray<FString> Problems = Verify(Material);
		const FString Named = FString::Printf(TEXT("[%s quality]"), *LexToString(Inactive));
		TestFalse(FString::Printf(TEXT("%s is reported"), What), Problems.IsEmpty());
		for (const FString& Problem : Problems)
		{
			TestTrue(FString::Printf(TEXT("%s names only the broken quality (%s)"), What, *Problem), Problem.Contains(Named));
		}
	};

	UMaterial* Shared = MakeGuardMaster(nullptr, Inactive);
	TestPasses(TEXT("A master whose qualities share the default resource"), Shared);
	UMaterialInstanceConstant* SharedInstance = MakeStaticInstance(*Shared);
	TestTrue(TEXT("The instance has a static permutation"), SharedInstance->bHasStaticPermutationResource);
	TestPasses(TEXT("Its static instance"), SharedInstance);
	TestPasses(TEXT("A valid quality switch"), MakeGuardMaster([](UMaterial& Master)
		{ return MakeCustomColour(Master, TEXT("return float3(0, 1, 0);")); }, Inactive));

	UMaterial* Broken = MakeGuardMaster([](UMaterial& Master)
		{ return MakeCustomColour(Master, TEXT("return MattekarUndeclaredColour;")); }, Inactive);
	TestFails(TEXT("A branch broken at an inactive quality"), Broken);
	TestFails(TEXT("Its static instance"), MakeStaticInstance(*Broken));

	// A quality the platform discards never reaches a player, even while the editor shows it.
	UShaderPlatformQualitySettings* Settings = const_cast<UShaderPlatformQualitySettings*>(
		UMaterialShaderQualitySettings::Get()->GetShaderPlatformQualitySettings(GMaxRHIShaderPlatform));
	for (const EMaterialQualityLevel::Type Discarded : {Inactive, ActiveQuality})
	{
		UMaterial* Unshipped = MakeGuardMaster([](UMaterial& Master)
			{ return MakeCustomColour(Master, TEXT("return MattekarUndeclaredColour;")); }, Discarded);
		TGuardValue<bool> Discard(Settings->GetQualityOverrides(Discarded).bDiscardQualityDuringCook, true);
		TestPasses(*FString::Printf(TEXT("A branch broken only at the discarded %s quality"), *LexToString(Discarded)), Unshipped);
	}
	TestTrue(TEXT("The active quality is unchanged"), GetCachedScalabilityCVars().MaterialQualityLevel == ActiveQuality);
	return true;
}

#endif
