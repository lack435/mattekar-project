#include "AcPreWorldScreen.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcPreWorldArt.h"
#include "AcPreWorldCreationAppearance.h"
#include "AcPreWorldScreenTestFixture.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiStepper.h"

#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/SizeBox.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// #2156: the Appearance page's pickers. With the art's appearance colours, each colour row gets its swatches (the
// colour at the current shade) and each shade row its stops (the palettes the client picks), mouse-only beside the
// steppers; the unnamed choices read "3 of 9" and a shade "Shade 6 of 13". Without the colours (a v1 manifest), or
// with colours that do not match the catalog, the rows stay text. Retail's Gear Knight and Olthoi have no nose,
// mouth or clothing rows.

namespace AcPreWorldScreenAppearanceTests
{
	using namespace AcPreWorldScreenTests;

	/** The swatch's painted colour, from its well. */
	static FLinearColor SwatchColor(const UAcUiButton& Swatch)
	{
		const USizeBox* Well = Cast<USizeBox>(Swatch.GetContent());
		const UBorder* Fill = Well != nullptr ? Cast<UBorder>(Well->GetContent()) : nullptr;
		return Fill != nullptr ? Fill->GetBrushColor() : FLinearColor::Transparent;
	}

	static int32 ShownChildren(const UAcPreWorldScreen& Screen, const TCHAR* Name)
	{
		const UHorizontalBox* Row = Find<UHorizontalBox>(Screen, Name);
		int32 Shown = 0;
		for (int32 Index = 0; Row != nullptr && Index < Row->GetChildrenCount(); ++Index)
		{
			Shown += Row->GetChildAt(Index)->GetVisibility() != ESlateVisibility::Collapsed ? 1 : 0;
		}
		return Row != nullptr ? Shown : -1;
	}

	static FString ChoiceText(const UAcPreWorldScreen& Screen, const TCHAR* Stepper)
	{
		const UAcUiStepper* Found = Find<UAcUiStepper>(Screen, Stepper);
		return Found != nullptr ? Found->GetChoiceText().ToString() : TEXT("?");
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldAppearancePickersTest,
	"Mattekar.UI.PreWorld.AppearancePickers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldAppearancePickersTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenAppearanceTests;
	using AcPreWorldCreationAppearance::ShadeStop;
	const FOldScreens Old;
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
	if (Screen == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel& Model = *Domain->GetModel();
	Screen->SetPreWorldDomain(Domain);
	OpenAppearance(Model);
	FAcPreWorldCreationStateState RememberedColor = Model.GetCreationState();
	RememberedColor.Echo.headgear_color_index = 1;
	++RememberedColor.StateGeneration;
	FAcUiModelTestAccess::SetPreWorldCreation(Model, Model.GetCreationCatalog(), MoveTemp(RememberedColor));
	Click(*Screen, PageButtons[3]);

	// Without the art's colours (a v1 manifest): text rows only, the choices by place, not index.
	TestNull(TEXT("no swatches without the colours"), Find<UWidget>(*Screen, TEXT("CreationHairColorSwatches")));
	TestEqual(TEXT("an unnamed choice reads its place"), ChoiceText(*Screen, TEXT("CreationEyes")), FString(TEXT("3 of 4")));
	TestEqual(TEXT("a named one its name"), ChoiceText(*Screen, TEXT("CreationShirtStyle")), FString(TEXT("Tunic")));
	TestEqual(TEXT("no headgear reads None"), ChoiceText(*Screen, TEXT("CreationHeadgearStyle")), FString(TEXT("None")));
	TestEqual(TEXT("absent headgear has no color despite a remembered palette"),
		ChoiceText(*Screen, TEXT("CreationHeadgearColor")), FString(TEXT("None")));
	TestEqual(TEXT("displaying None preserves the remembered palette"), Model.GetCreationState().Echo.headgear_color_index, 1);
	TestEqual(TEXT("a shade with no stops keeps its value"), ChoiceText(*Screen, TEXT("CreationHairShade")),
		FString(TEXT("0.50")));

	// With them: swatches under each colour row, stops under each shade row.
	FAcPreWorldScreenTestAccess::SetAppearance(*Screen, MakeAppearance());
	Click(*Screen, PageButtons[0]);
	Click(*Screen, PageButtons[3]);
	TestEqual(TEXT("three hair colour swatches"), ShownChildren(*Screen, TEXT("CreationHairColorSwatches")), 3);
	TestEqual(TEXT("two eye colour swatches"), ShownChildren(*Screen, TEXT("CreationEyeColorSwatches")), 2);
	TestEqual(TEXT("the shirt's two colours"), ShownChildren(*Screen, TEXT("CreationShirtColorSwatches")), 2);
	TestEqual(TEXT("thirty skin stops"), ShownChildren(*Screen, TEXT("CreationSkinShadeStops")), 30);
	TestEqual(TEXT("thirteen hair stops"), ShownChildren(*Screen, TEXT("CreationHairShadeStops")), 13);
	TestNull(TEXT("no headgear, so no headgear colours"), Find<UWidget>(*Screen, TEXT("CreationHeadgearColorSwatches")));
	TestTrue(TEXT("each picker sits under its row"),
		ChildNames(*Screen, TEXT("PreWorldCreationSteps")).Contains(TEXT("CreationHairColorRow,CreationHairColorSwatches,")));
	// Review 19: each colour row comes right before its shade row, a style before its colour.
	const FString Rows = ChildNames(*Screen, TEXT("PreWorldCreationSteps"));
	TestTrue(FString::Printf(TEXT("hair: style, colour, shade, together (%s)"), *Rows), Rows.Contains(TEXT(
		"CreationHairStyleRow,CreationHairColorRow,CreationHairColorSwatches,CreationHairShadeRow,CreationHairShadeStops")));
	TestTrue(TEXT("the shirt's shade right after its colour"), Rows.Contains(TEXT(
		"CreationShirtStyleRow,CreationShirtColorRow,CreationShirtColorSwatches,CreationShirtShadeRow")));
	TestTrue(TEXT("the headgear's three together"), Rows.Contains(TEXT(
		"CreationHeadgearStyleRow,CreationHeadgearColorRow,CreationHeadgearShadeRow")));
	TestTrue(TEXT("the eye colour beside the eyes"), Rows.Contains(TEXT("CreationEyesRow,CreationEyeColorRow,")));
	TestEqual(TEXT("no headgear has no shade"), ChoiceText(*Screen, TEXT("CreationHeadgearShade")), FString(TEXT("None")));
	const UAcUiButton* Hair1 = Find<UAcUiButton>(*Screen, TEXT("CreationHairColorSwatch1"));
	const UAcUiButton* Hair2 = Find<UAcUiButton>(*Screen, TEXT("CreationHairColorSwatch2"));
	TestTrue(TEXT("the chosen colour is lit"), Hair1 && Hair1->IsToggled() && Hair2 && !Hair2->IsToggled());
	TestTrue(TEXT("a swatch is the kit's Swatch, mouse-only"), Hair1 && Hair1->GetRole() == EAcUiButtonRole::Swatch &&
		!Hair1->IsShellFocusable());
	const FColor HairAtShade = MakeStops(13, 120)[ShadeStop(0.5f, 13)];
	TestEqual(TEXT("each swatch shows its colour at the current shade"),
		Hair2 ? SwatchColor(*Hair2) : FLinearColor::Transparent, FLinearColor(HairAtShade));
	const UAcUiButton* Shirt0 = Find<UAcUiButton>(*Screen, TEXT("CreationShirtColorSwatch0"));
	TestEqual(TEXT("a clothing swatch keeps the style's own colour order (not the sets')"),
		Shirt0 ? SwatchColor(*Shirt0) : FLinearColor::Transparent, FLinearColor(MakeStops(4, 220)[ShadeStop(0.9f, 4)]));
	const UAcUiButton* Skin7 = Find<UAcUiButton>(*Screen, TEXT("CreationSkinShadeStop7"));
	TestTrue(TEXT("the skin's stop is the one shade 0.25 picks of 30"), Skin7 && Skin7->IsToggled() &&
		ShadeStop(0.25f, 30) == 7);
	TestEqual(TEXT("a shade reads its stop"), ChoiceText(*Screen, TEXT("CreationHairShade")), FString(TEXT("Shade 7 of 13")));
	TestEqual(TEXT("an eye colour reads its place"), ChoiceText(*Screen, TEXT("CreationEyeColor")), FString(TEXT("1 of 2")));

	// A click picks: a swatch its value, a stop its palette; the shade arrows step by stop.
	Click(*Screen, TEXT("CreationHairColorSwatch2"));
	TestEqual(TEXT("a swatch picks its colour"), Domain->GetPresentedCreation().hair_color_index, 2);
	Click(*Screen, TEXT("CreationHairShadeStop12"));
	TestEqual(TEXT("a stop picks its palette"), ShadeStop(Domain->GetPresentedCreation().hair_shade, 13), 12);
	const UAcUiStepper* HairShade = Find<UAcUiStepper>(*Screen, TEXT("CreationHairShade"));
	TestTrue(TEXT("the last stop has nowhere further to go"), HairShade && HairShade->GetIncreaseButton() &&
		!HairShade->GetIncreaseButton()->GetIsEnabled());
	Screen->AdjustCreationField(EAcPreWorldCreationField::SkinShade, 0, 1);
	TestEqual(TEXT("a skin arrow steps one stop of thirty"), ShadeStop(Domain->GetPresentedCreation().skin_shade, 30), 8);
	Click(*Screen, TEXT("CreationEyeColorSwatch0"));
	TestEqual(TEXT("the colour already chosen sends nothing"), Domain->GetPresentedCreation().eye_color_index, 0);

	// Colours that do not match the catalog are refused: that row stays text.
	FAcPreWorldScreenTestAccess::SetAppearance(*Screen, MakeAppearance(2));
	Click(*Screen, PageButtons[0]);
	Click(*Screen, PageButtons[3]);
	TestFalse(TEXT("two hair colours against the catalog's three: no swatches"),
		ChildNames(*Screen, TEXT("PreWorldCreationSteps")).Contains(TEXT("CreationHairColorSwatches")));
	TestTrue(TEXT("the other rows keep theirs"),
		ChildNames(*Screen, TEXT("PreWorldCreationSteps")).Contains(TEXT("CreationSkinShadeStops")));

	// Retail's Gear Knight has no nose, mouth or clothing rows (a fresh creator: the clicks above are still in flight).
	UAcPreWorldDomain* GearDomain = FAcUiModelTestAccess::MakePreWorldDomain();
	Screen->SetPreWorldDomain(GearDomain);
	OpenAppearance(*GearDomain->GetModel(), 6u);
	FAcPreWorldScreenTestAccess::SetAppearance(*Screen, MakeAppearance(3, 6));
	Click(*Screen, PageButtons[0]);
	Click(*Screen, PageButtons[3]);
	const FString GearRows = ChildNames(*Screen, TEXT("PreWorldCreationSteps"));
	TestFalse(TEXT("no nose or mouth for the Gear Knight"),
		GearRows.Contains(TEXT("CreationNoseRow")) || GearRows.Contains(TEXT("CreationMouthRow")));
	TestFalse(TEXT("nor clothing"), GearRows.Contains(TEXT("CreationShirtStyleRow")) ||
		GearRows.Contains(TEXT("CreationShirtShadeRow")) || GearRows.Contains(TEXT("CreationHeadgearStyleRow")));
	TestTrue(TEXT("but eyes, hair and skin"), GearRows.Contains(TEXT("CreationEyesRow")) &&
		GearRows.Contains(TEXT("CreationHairColorRow")) && GearRows.Contains(TEXT("CreationSkinShadeRow")));

	// #2198: the face is framed per heritage, as retail moves its camera: the Gear Knight and the Olthoi from further.
	TestEqual(TEXT("the Gear Knight's helm is framed from further than a human face"), GearDomain->GetPreviewDistance(),
		210.0f);
	TestEqual(TEXT("a human's face from as close as the zoom goes"), Domain->GetPreviewDistance(), 120.0f);
	UAcPreWorldDomain* OlthoiDomain = FAcUiModelTestAccess::MakePreWorldDomain();
	Screen->SetPreWorldDomain(OlthoiDomain);
	OpenAppearance(*OlthoiDomain->GetModel(), 12u);
	Click(*Screen, PageButtons[0]);
	Click(*Screen, PageButtons[3]);
	TestEqual(TEXT("the Olthoi's face from further still"), OlthoiDomain->GetPreviewDistance(), 340.0f);
	Click(*Screen, PageButtons[0]);
	TestEqual(TEXT("and every other page frames the whole body"), OlthoiDomain->GetPreviewDistance(), 400.0f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
