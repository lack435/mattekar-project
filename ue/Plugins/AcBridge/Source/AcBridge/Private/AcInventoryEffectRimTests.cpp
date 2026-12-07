#include "AcInventoryHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

// The effect rim traces an item's effect round its base art. A slot's rim instance is reused for whatever
// item the slot shows next, so the rim must take the next item's base art and effect rather than keep the
// last item's; an item without an effect draws no rim.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcInventoryEffectRimTest,
	"Mattekar.UI.Inventory.EffectRim",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryEffectRimTest::RunTest(const FString&)
{
	UTexture2D* Base = UTexture2D::CreateTransient(4, 4);
	UTexture2D* Effect = UTexture2D::CreateTransient(4, 4);
	UTexture2D* NextBase = UTexture2D::CreateTransient(4, 4);
	UTexture2D* NextEffect = UTexture2D::CreateTransient(4, 4);
	if (!TestTrue(TEXT("test textures"), Base && Effect && NextBase && NextEffect))
	{
		return false;
	}
	UObject& Outer = *GetTransientPackage();
	TObjectPtr<UMaterialInstanceDynamic> Rim = nullptr;
	const FHashedMaterialParameterInfo BaseParameter{FName{TEXT("BaseArt")}};
	const FHashedMaterialParameterInfo EffectParameter{FName{TEXT("EffectColor")}};

	FAcUiItemArt Art;
	Art.Base = Base;
	Art.Effect = Effect;
	AcInventoryHelpers::ApplyEffectRim(Art, Outer, Rim);
	if (!TestNotNull(TEXT("the rim material is there"), Rim.Get()))
	{
		return false;
	}
	TestTrue(TEXT("the art draws its effect through the rim"), Art.EffectMaterial.Get() == Rim.Get());
	UTexture* Shown = nullptr;
	TestTrue(TEXT("the rim traces the item's base art"), Rim->GetTextureParameterValue(BaseParameter, Shown) && Shown == Base);
	Shown = nullptr;
	TestTrue(TEXT("the rim takes the item's effect"), Rim->GetTextureParameterValue(EffectParameter, Shown) && Shown == Effect);

	FAcUiItemArt NextArt;
	NextArt.Base = NextBase;
	NextArt.Effect = NextEffect;
	UMaterialInstanceDynamic* const Reused = Rim;
	AcInventoryHelpers::ApplyEffectRim(NextArt, Outer, Rim);
	TestTrue(TEXT("the slot reuses its rim"), Rim.Get() == Reused);
	Shown = nullptr;
	TestTrue(TEXT("a reused rim traces the next item's base art"),
		Rim->GetTextureParameterValue(BaseParameter, Shown) && Shown == NextBase);
	Shown = nullptr;
	TestTrue(TEXT("and takes its effect"), Rim->GetTextureParameterValue(EffectParameter, Shown) && Shown == NextEffect);

	FAcUiItemArt PlainArt;
	PlainArt.Base = Base;
	AcInventoryHelpers::ApplyEffectRim(PlainArt, Outer, Rim);
	TestNull(TEXT("an item without an effect draws no rim"), PlainArt.EffectMaterial.Get());
	return true;
}

#endif
